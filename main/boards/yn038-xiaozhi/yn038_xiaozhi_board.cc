#include "application.h"
#include "button.h"
#include "codecs/no_audio_codec.h"
#include "config.h"
#include "ht1621_sniffer.h"
#include "mcp_server.h"
#include "wifi_board.h"

#include <lwip/ip6_addr.h>

#ifdef CONFIG_YN038_TFT_DISPLAY
#include "ble_screen_server.h"
#include "dashboard_display.h"
#include "display/lcd_display.h"
#include "st7735s_panel.h"
#include <driver/spi_common.h>
#include <esp_timer.h>
#endif

#include <esp_http_client.h>
#include <esp_netif.h>
#include <esp_log.h>

#include <cJSON.h>
#include <cmath>
#include <cstring>

#ifdef CONFIG_YN038_TFT_DISPLAY
namespace {
class SpectrumTapAudioCodec : public NoAudioCodecSimplex {
public:
    SpectrumTapAudioCodec(int input_sample_rate, int output_sample_rate,
                          gpio_num_t spk_bclk, gpio_num_t spk_ws, gpio_num_t spk_dout,
                          gpio_num_t mic_sck, gpio_num_t mic_ws, gpio_num_t mic_din,
                          DashboardDisplay** display_ptr)
        : NoAudioCodecSimplex(input_sample_rate, output_sample_rate,
                              spk_bclk, spk_ws, spk_dout,
                              mic_sck, mic_ws, mic_din),
          display_ptr_(display_ptr) {
        constexpr float kPi = 3.14159265358979323846f;
        for (int n = 0; n < kWinSize; ++n) {
            hann_[n] = 0.5f * (1.0f - std::cos((2.0f * kPi * n) / (kWinSize - 1)));
        }
        static constexpr float kBandHz[DashboardDisplay::kSpectrumBands] = {
            100.0f,  140.0f,  190.0f,  260.0f,
            350.0f,  470.0f,  630.0f,  840.0f,
            1120.0f, 1500.0f, 2000.0f, 2650.0f,
            3500.0f, 4500.0f, 5600.0f, 6800.0f,
        };
        const float sr = static_cast<float>(input_sample_rate > 0 ? input_sample_rate : 16000);
        for (int b = 0; b < DashboardDisplay::kSpectrumBands; ++b) {
            coeff_[b] = 2.0f * std::cos((2.0f * kPi * kBandHz[b]) / sr);
            // Gentle treble boost (+0 dB bass -> +9 dB treble) for balanced visual response
            boost_db_[b] = static_cast<float>(b) * 0.6f;
        }
    }

protected:
    int Read(int16_t* dest, int samples) override {
        const int n = NoAudioCodecSimplex::Read(dest, samples);
        if (n <= 0 || !display_ptr_ || !(*display_ptr_)) {
            return n;
        }
        // Throttle FFT to ~20 Hz (every ~800 samples at 16 kHz)
        sample_accum_ += n;
        if (sample_accum_ < 800 || n < kWinSize) {
            return n;
        }
        sample_accum_ = 0;

        float windowed[kWinSize];
        float mean = 0.0f;
        for (int i = 0; i < kWinSize; ++i) {
            mean += static_cast<float>(dest[i]);
        }
        mean /= static_cast<float>(kWinSize);
        for (int i = 0; i < kWinSize; ++i) {
            windowed[i] = ((static_cast<float>(dest[i]) - mean) / 32768.0f) * hann_[i];
        }

        uint8_t levels[DashboardDisplay::kSpectrumBands];
        for (int b = 0; b < DashboardDisplay::kSpectrumBands; ++b) {
            const float c = coeff_[b];
            float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f;
            for (int i = 0; i < kWinSize; ++i) {
                s0 = windowed[i] + c * s1 - s2;
                s2 = s1;
                s1 = s0;
            }
            const float power = s1 * s1 + s2 * s2 - c * s1 * s2;
            const float mag = std::sqrt(power > 0.0f ? power : 0.0f) / (kWinSize * 0.5f);
            const float db = 20.0f * std::log10(mag + 1e-6f) + boost_db_[b];
            // Map real acoustic range [-62 dB .. -12 dB] -> [0 .. 100]
            float norm = (db + 62.0f) * 2.0f;
            if (norm < 0.0f) norm = 0.0f;
            if (norm > 100.0f) norm = 100.0f;
            levels[b] = static_cast<uint8_t>(norm);
        }
        (*display_ptr_)->PushSpectrum(levels);
        return n;
    }

private:
    static constexpr int kWinSize = 256;
    DashboardDisplay** display_ptr_;
    float hann_[kWinSize] = {};
    float coeff_[DashboardDisplay::kSpectrumBands] = {};
    float boost_db_[DashboardDisplay::kSpectrumBands] = {};
    int sample_accum_ = 0;
};
}  // namespace
#endif

class Yn038XiaozhiBoard : public WifiBoard {
private:
#ifdef CONFIG_YN038_TFT_DISPLAY
    DashboardDisplay* display_ = nullptr;
    BleScreenServer ble_screen_server_;
    int64_t ble_bottom_until_us_ = 0;

    void InitializeDisplay() {
        spi_bus_config_t bus = {};
        bus.mosi_io_num = GPIO_NUM_11;
        bus.miso_io_num = GPIO_NUM_NC;
        bus.sclk_io_num = GPIO_NUM_12;
        bus.quadwp_io_num = GPIO_NUM_NC;
        bus.quadhd_io_num = GPIO_NUM_NC;
        bus.max_transfer_sz = 128 * 160 * sizeof(uint16_t);
        ESP_ERROR_CHECK(spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO));
        esp_lcd_panel_io_spi_config_t io_config = {};
        io_config.cs_gpio_num = GPIO_NUM_17;
        io_config.dc_gpio_num = GPIO_NUM_13;
        io_config.spi_mode = 0;
        io_config.pclk_hz = 10 * 1000 * 1000;
        io_config.trans_queue_depth = 10;
        io_config.lcd_cmd_bits = 8;
        io_config.lcd_param_bits = 8;
        esp_lcd_panel_io_handle_t io = nullptr;
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI3_HOST, &io_config, &io));
        esp_lcd_panel_dev_config_t config = {};
        config.reset_gpio_num = GPIO_NUM_14;
        config.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR;
        config.bits_per_pixel = 16;
        esp_lcd_panel_handle_t panel = nullptr;
        // The 1.8-inch 128x160 module uses ST7735S, which IDF does not ship.
        ESP_ERROR_CHECK(esp_lcd_new_panel_st7735s(io, &config, &panel));
        ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
        ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
        ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel, true, true));
        ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(panel, false));
        // Status board: air readings + assistant turn + weather.
        display_ = new DashboardDisplay(io, panel);
        ESP_LOGI("ENVLCD", "128x160 ST7735S initialized: CLK=12 MOSI=11 RST=14 DC=13 CS=17; external backlight");
    }
#endif
    Button boot_button_;
    Ht1621Sniffer ht1621_sniffer_;

    void InitializeButton() {
        boot_button_.OnClick([this]() {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting) {
                EnterWifiConfigMode();
                return;
            }
#ifdef CONFIG_YN038_TFT_DISPLAY
            if (display_) {
                display_->NextPage();
                return;
            }
#endif
            app.ToggleChatState();
        });
    }

    static bool IsWifiReady() {
        auto* netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        esp_netif_ip_info_t info = {};
        return netif && esp_netif_is_netif_up(netif) &&
               esp_netif_get_ip_info(netif, &info) == ESP_OK && info.ip.addr != 0;
    }

#ifdef CONFIG_YN038_TFT_DISPLAY
    // Refresh local air readings every 1s and pull weather/online status from Debian every 60s.
    void StartDashboard() {
        xTaskCreate(&Yn038XiaozhiBoard::DashboardTask, "dashboard", 7168, this, 2, nullptr);
    }

    static std::string HttpGetText(const char* url, int timeout_ms) {
        esp_http_client_config_t config = {};
        config.url = url;
        config.method = HTTP_METHOD_GET;
        config.timeout_ms = timeout_ms;
        config.disable_auto_redirect = true;
        esp_http_client_handle_t client = esp_http_client_init(&config);
        if (client == nullptr) return {};
        std::string body;
        if (esp_http_client_open(client, 0) == ESP_OK) {
            esp_http_client_fetch_headers(client);
            char buffer[256];
            int read = 0;
            while ((read = esp_http_client_read(client, buffer, sizeof(buffer))) > 0) {
                body.append(buffer, read);
                if (body.size() > 4096) break;
            }
            const int status = esp_http_client_get_status_code(client);
            if (status < 200 || status >= 300) body.clear();
        }
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return body;
    }

    bool RefreshWeather() {
        if (!IsWifiReady()) {
            display_->SetOnline(false);
            return false;
        }
        const std::string body = HttpGetText(DASHBOARD_URL, 4000);
        if (body.empty()) {
            display_->SetOnline(false);
            return false;
        }
        cJSON* root = cJSON_Parse(body.c_str());
        if (root == nullptr) {
            display_->SetOnline(false);
            return false;
        }
        display_->SetOnline(true);
        auto* weather = cJSON_GetObjectItem(root, "weather");
        if (cJSON_IsObject(weather)) {
            auto* text = cJSON_GetObjectItem(weather, "text");
            auto* temp = cJSON_GetObjectItem(weather, "temp");
            auto* high = cJSON_GetObjectItem(weather, "high");
            auto* low = cJSON_GetObjectItem(weather, "low");
            char line[64];
            if (cJSON_IsString(text) && cJSON_IsNumber(temp)) {
                if (cJSON_IsNumber(high) && cJSON_IsNumber(low)) {
                    snprintf(line, sizeof(line), "%s %dC %d/%dC", text->valuestring,
                             temp->valueint, high->valueint, low->valueint);
                } else {
                    snprintf(line, sizeof(line), "%s %dC", text->valuestring, temp->valueint);
                }
                if (esp_timer_get_time() >= ble_bottom_until_us_) {
                    display_->SetWeather(line);
                }
            }
        }
        cJSON_Delete(root);
        return true;
    }

    static void DashboardTask(void* arg) {
        auto* board = static_cast<Yn038XiaozhiBoard*>(arg);
        int weather_countdown_s = 5;
        for (;;) {
            board->RefreshAir();
            if (board->display_) {
                board->display_->Tick1s();
            }
            if (--weather_countdown_s <= 0) {
                const bool ok = board->RefreshWeather();
                weather_countdown_s = ok ? (DASHBOARD_REFRESH_MS / 1000) : 15;
            }
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }

    void StartBleScreen() {
        ble_screen_server_.Start(
            [this](const std::string& payload) { HandleBleMessage(payload); },
            [this](bool connected) {
                if (display_) {
                    display_->SetBleConnected(connected);
                }
            },
            [this]() -> std::string { return ht1621_sniffer_.GetReadingJson(); });
    }

    void HandleBleMessage(const std::string& payload) {
        if (!display_) return;
        cJSON* root = cJSON_Parse(payload.c_str());
        if (root == nullptr) return;

        auto get_str = [root](const char* key) -> std::string {
            auto* item = cJSON_GetObjectItem(root, key);
            return cJSON_IsString(item) ? item->valuestring : "";
        };
        auto get_int = [root](const char* key, int fallback) -> int {
            auto* item = cJSON_GetObjectItem(root, key);
            return cJSON_IsNumber(item) ? item->valueint : fallback;
        };

        const std::string type = get_str("t");
        if (type == "music") {
            const bool playing = get_int("st", 0) == 1;
            display_->SetMusic(playing, get_str("title"), get_str("artist"),
                               get_int("pos", -1), get_int("dur", -1), get_int("vol", -1),
                               get_str("lrc"), get_str("next"));
        } else if (type == "lrc") {
            display_->SetLyric(get_str("lrc"), get_str("next"), get_int("pos", -1));
        } else if (type == "timer") {
            display_->SetTimer(get_str("name"), get_int("rem", 0), get_int("tot", 0),
                               get_str("alarms"));
        } else if (type == "ctrl") {
            display_->ShowDeviceControl(get_int("ok", 1) != 0, get_str("dev"), get_str("act"));
        } else if (type == "state") {
            display_->SetVoiceState(get_str("st"));
        } else if (type == "page") {
            const int idx = get_int("p", 0);
            if (idx >= 0 && idx < static_cast<int>(DashboardDisplay::Page::kCount)) {
                display_->SetPage(static_cast<DashboardDisplay::Page>(idx), true);
            }
        } else {
            auto* q = cJSON_GetObjectItem(root, "q");
            auto* a = cJSON_GetObjectItem(root, "a");
            if (cJSON_IsString(q) || cJSON_IsString(a)) {
                display_->SetQa(get_str("q"), get_str("a"));
            }
        }

        auto* w = cJSON_GetObjectItem(root, "w");
        if (cJSON_IsString(w)) {
            if (w->valuestring[0] == '\0') {
                ble_bottom_until_us_ = 0;
            } else {
                ble_bottom_until_us_ = esp_timer_get_time() + 120LL * 1000 * 1000;
                display_->SetWeather(w->valuestring);
            }
        }

        auto* s = cJSON_GetObjectItem(root, "s");
        if (cJSON_IsString(s)) {
            display_->SetBleStatus(s->valuestring);
        }

        cJSON_Delete(root);
    }

    void RefreshAir() {
        const std::string body = ht1621_sniffer_.GetReadingJson();
        cJSON* root = cJSON_Parse(body.c_str());
        if (root == nullptr) return;
        auto* available = cJSON_GetObjectItem(root, "available");
        const bool valid = cJSON_IsTrue(available);
        auto num = [root](const char* key, double fallback) {
            auto* item = cJSON_GetObjectItem(root, key);
            return cJSON_IsNumber(item) ? item->valuedouble : fallback;
        };
        display_->UpdateAir(valid && cJSON_IsNumber(cJSON_GetObjectItem(root, "temperature_c")), static_cast<float>(num("temperature_c", 0)),
                            static_cast<int>(num("humidity_percent", -1)),
                            static_cast<int>(num("co2_ppm", -1)),
                            static_cast<float>(num("hcho_mg_m3", -1)),
                            static_cast<float>(num("tvoc_mg_m3", -1)));
        cJSON_Delete(root);
    }
#endif

    void StartEnvironmentPush() {
        xTaskCreate(&Yn038XiaozhiBoard::EnvironmentPushTask, "env_push", 6144, this, 2,
                    nullptr);
    }

    static void EnvironmentPushTask(void* arg) {
        auto* board = static_cast<Yn038XiaozhiBoard*>(arg);
        unsigned int attempts = 0;
        for (;;) {
            vTaskDelay(pdMS_TO_TICKS(ENVIRONMENT_PUSH_INTERVAL_MS));
            const bool report = (attempts++ % 12) == 0;
            if (!IsWifiReady()) {
                if (report) {
                    ESP_LOGW("ENVPUSH", "netif not ready");
                }
                continue;
            }
            board->PushEnvironmentOnce(report);
        }
    }

    void PushEnvironmentOnce(bool report) {
        const std::string body = ht1621_sniffer_.GetReadingJson();
        const bool available = body.find("\"available\":true") != std::string::npos;
        if (!available && !report) return;
        esp_http_client_config_t config = {};
        config.url = ENVIRONMENT_PUSH_URL;
        config.method = HTTP_METHOD_POST;
        config.timeout_ms = 4000;
        config.disable_auto_redirect = true;
        esp_http_client_handle_t client = esp_http_client_init(&config);
        if (client == nullptr) {
            return;
        }
        esp_http_client_set_header(client, "Content-Type", "application/json");
        esp_http_client_set_post_field(client, body.c_str(), static_cast<int>(body.size()));
        const esp_err_t err = esp_http_client_perform(client);
        const int status = esp_http_client_get_status_code(client);
        esp_http_client_cleanup(client);
        if (report || err != ESP_OK || status < 200 || status >= 300) {
            ESP_LOGI("ENVPUSH", "frame=%s status=%d result=%s",
                     available ? "yes" : "no", status, esp_err_to_name(err));
        }
    }

    void InitializeEnvironmentTool() {
        auto& mcp_server = McpServer::GetInstance();
        mcp_server.AddTool(
            "self.environment.get_reading",
            "读取本机连接的空气质量检测器。返回温度、湿度、CO2、甲醛(HCHO)、"
            "TVOC、数据新鲜度和HT1621原始帧。字段为null表示该位尚未完成可靠标定，"
            "不要猜测null字段。",
            PropertyList(),
            [this](const PropertyList&) -> ToolResult {
                return ht1621_sniffer_.GetReadingJson();
            });
    }

public:
    Yn038XiaozhiBoard()
        : boot_button_(BOOT_BUTTON_GPIO),
          ht1621_sniffer_(HT1621_SNIFFER_GPIO_CS,
                          HT1621_SNIFFER_GPIO_WR,
                          HT1621_SNIFFER_GPIO_DATA) {
#ifdef CONFIG_YN038_TFT_DISPLAY
        InitializeDisplay();
#endif
        InitializeButton();
#if HT1621_SNIFFER_ENABLED
        ht1621_sniffer_.Start();
#ifdef CONFIG_YN038_TFT_DISPLAY
        StartDashboard();
        StartBleScreen();
#endif
        InitializeEnvironmentTool();
#if ENVIRONMENT_PUSH_ENABLED
        StartEnvironmentPush();
#endif
#endif
    }

#ifdef CONFIG_YN038_TFT_DISPLAY
    Display* GetDisplay() override { return display_; }
#endif

    AudioCodec* GetAudioCodec() override {
#ifdef CONFIG_YN038_TFT_DISPLAY
        static SpectrumTapAudioCodec audio_codec(
            AUDIO_INPUT_SAMPLE_RATE,
            AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_SPK_GPIO_BCLK,
            AUDIO_I2S_SPK_GPIO_LRCK,
            AUDIO_I2S_SPK_GPIO_DOUT,
            AUDIO_I2S_MIC_GPIO_SCK,
            AUDIO_I2S_MIC_GPIO_WS,
            AUDIO_I2S_MIC_GPIO_DIN,
            &display_);
#else
        static NoAudioCodecSimplex audio_codec(
            AUDIO_INPUT_SAMPLE_RATE,
            AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_SPK_GPIO_BCLK,
            AUDIO_I2S_SPK_GPIO_LRCK,
            AUDIO_I2S_SPK_GPIO_DOUT,
            AUDIO_I2S_MIC_GPIO_SCK,
            AUDIO_I2S_MIC_GPIO_WS,
            AUDIO_I2S_MIC_GPIO_DIN);
#endif
        return &audio_codec;
    }
};

DECLARE_BOARD(Yn038XiaozhiBoard);
