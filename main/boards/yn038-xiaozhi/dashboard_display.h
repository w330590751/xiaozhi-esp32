#pragma once

#include "display/lcd_display.h"

#include <array>
#include <cstdint>
#include <mutex>
#include <string>

// 1.8" 128x160 ST7735S interactive XiaoAi companion display:
// Page 0: Home (air quality + latest Q&A + weather / now-playing)
// Page 1: Music (title, artist, lyrics, progress bar + bottom 16-band real spectrum)
// Page 2: Timer & Alarms (live countdown + upcoming alarms)
// Page 3: Conversation (voice state + Q&A + bottom 16-band real spectrum)
// Overlay: Animated popup card on smart-home device control success/failure.
class DashboardDisplay : public SpiLcdDisplay {
public:
    static constexpr int kSpectrumBands = 16;

    enum class Page : uint8_t {
        kHome = 0,
        kMusic = 1,
        kTimer = 2,
        kChat = 3,
        kCount = 4,
    };

    DashboardDisplay(esp_lcd_panel_io_handle_t io, esp_lcd_panel_handle_t panel)
        : SpiLcdDisplay(io, panel, 128, 160, 0, 0, true, true, false) {}

    void UpdateAir(bool valid, float celsius, int humidity, int co2, float hcho, float tvoc);
    void SetWeather(const std::string& line);
    void SetQa(const std::string& question, const std::string& answer);
    void SetOnline(bool online);
    void SetBleConnected(bool connected);
    void SetBleStatus(const std::string& status);

    // Rich XiaoAi interactive updates
    void SetMusic(bool playing, const std::string& title, const std::string& artist,
                  int pos_s, int dur_s, int vol, const std::string& lyric,
                  const std::string& next_lyric);
    void SetLyric(const std::string& lyric, const std::string& next_lyric, int pos_s);
    void SetTimer(const std::string& name, int rem_s, int total_s,
                  const std::string& alarms_text);
    void ShowDeviceControl(bool ok, const std::string& device, const std::string& action);
    void SetVoiceState(const std::string& state);

    // Real-time 16-band acoustic spectrum input (each band 0..100), safe to call from audio task
    void PushSpectrum(const uint8_t levels[kSpectrumBands]);

    // Interactive navigation & 1-second local tick
    void NextPage();
    void SetPage(Page page, bool manual = false);
    void Tick1s();

    void SetChatMessage(const char* role, const char* content) override;

protected:
    void SetupUI() override;

private:
    static void SpectrumTimerCb(lv_timer_t* timer);

    void RenderTopBar();
    void RenderAir();
    void RenderQa();
    void RenderMusic();
    void RenderTimer();
    void RenderVoiceState();
    void RenderSpectrumFrame();
    void ApplyPageVisibility();
    void HideControlOverlay();

    // Top bar
    lv_obj_t* top_title_label_ = nullptr;
    lv_obj_t* top_dots_label_ = nullptr;
    lv_obj_t* link_label_ = nullptr;

    // Page containers
    lv_obj_t* page_home_ = nullptr;
    lv_obj_t* page_music_ = nullptr;
    lv_obj_t* page_timer_ = nullptr;
    lv_obj_t* page_chat_ = nullptr;

    // Shared bottom 16-band real-time spectrum dock (y=126..158, shown on Music & Chat pages)
    lv_obj_t* spectrum_dock_ = nullptr;
    lv_obj_t* spec_bars_[kSpectrumBands] = {};
    lv_obj_t* spec_peaks_[kSpectrumBands] = {};
    lv_timer_t* spec_timer_ = nullptr;

    // Home widgets
    lv_obj_t* air_label_ = nullptr;
    lv_obj_t* qa_label_ = nullptr;
    lv_obj_t* weather_label_ = nullptr;

    // Music widgets
    lv_obj_t* music_title_label_ = nullptr;
    lv_obj_t* music_artist_label_ = nullptr;
    lv_obj_t* music_vol_label_ = nullptr;
    lv_obj_t* music_lrc_label_ = nullptr;
    lv_obj_t* music_next_lrc_label_ = nullptr;
    lv_obj_t* music_bar_ = nullptr;
    lv_obj_t* music_time_label_ = nullptr;

    // Timer widgets
    lv_obj_t* timer_name_label_ = nullptr;
    lv_obj_t* timer_big_label_ = nullptr;
    lv_obj_t* timer_bar_ = nullptr;
    lv_obj_t* timer_alarms_label_ = nullptr;

    // Chat widgets
    lv_obj_t* chat_state_label_ = nullptr;
    lv_obj_t* chat_q_label_ = nullptr;
    lv_obj_t* chat_a_label_ = nullptr;

    // Device control animation overlay
    lv_obj_t* ctrl_overlay_ = nullptr;
    lv_obj_t* ctrl_badge_ = nullptr;
    lv_obj_t* ctrl_icon_label_ = nullptr;
    lv_obj_t* ctrl_dev_label_ = nullptr;
    lv_obj_t* ctrl_act_label_ = nullptr;

    bool ui_ready_ = false;
    Page current_page_ = Page::kHome;
    int idle_return_s_ = 0;

    // Real-time spectrum state
    std::mutex spec_mutex_;
    std::array<uint8_t, kSpectrumBands> spec_target_{};
    std::array<float, kSpectrumBands> spec_curr_{};
    std::array<float, kSpectrumBands> spec_peak_{};
    std::array<uint8_t, kSpectrumBands> spec_peak_hold_{};

    // Air state
    bool air_valid_ = false;
    float temp_ = 0;
    int humidity_ = -1;
    int co2_ = -1;
    float hcho_ = -1;
    float tvoc_ = -1;

    // Link / Q&A / Weather state
    std::string question_;
    std::string answer_;
    std::string weather_text_ = "Weather --";
    std::string ble_status_;
    bool online_ = false;
    bool ble_connected_ = false;

    // Music state
    bool music_playing_ = false;
    std::string music_title_;
    std::string music_artist_;
    std::string music_lyric_;
    std::string music_next_lyric_;
    int music_pos_s_ = 0;
    int music_dur_s_ = 0;
    int music_vol_ = -1;

    // Timer state
    std::string timer_name_;
    int timer_rem_s_ = 0;
    int timer_total_s_ = 0;
    std::string timer_alarms_;

    // Voice & control overlay state
    std::string voice_state_ = "idle";
    int ctrl_hide_countdown_s_ = 0;
};
