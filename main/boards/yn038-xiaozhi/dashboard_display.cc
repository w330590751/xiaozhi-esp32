#include "dashboard_display.h"

#include <esp_log.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {
constexpr const char* TAG = "DASH";

constexpr uint32_t kBgHex = 0x080C14;
constexpr uint32_t kCardHex = 0x121A28;
constexpr uint32_t kTopBarHex = 0x0E1624;
constexpr uint32_t kAirHex = 0x9CF5D8;
constexpr uint32_t kQaHex = 0xFFFFFF;
constexpr uint32_t kWeatherHex = 0x8FC8FF;
constexpr uint32_t kLinkHex = 0xFFE38A;
constexpr uint32_t kAccentCyan = 0x5CE1E6;
constexpr uint32_t kAccentGold = 0xFFD166;
constexpr uint32_t kAccentGreen = 0x2EE59D;
constexpr uint32_t kAccentRed = 0xFF6B6B;
constexpr uint32_t kMutedHex = 0x8B9BB4;

// Bottom 16-band spectrum geometry (128x32 dock at y=128..159)
constexpr int kSpecDockY = 128;
constexpr int kSpecDockH = 32;
constexpr int kSpecMaxBarH = 26;
constexpr int kSpecBarW = 5;
constexpr int kSpecStepX = 7;   // 16 * 7 - 2 = 110 px centered on 128 px
constexpr int kSpecStartX = 9;
constexpr int kSpecBaseY = 29;  // Bottom baseline inside dock

// 8-level color palette by bar intensity (detailed multi-grade LED feel)
uint32_t SpectrumLevelColor(float level_pct) {
    if (level_pct >= 88.0f) return 0xFF3B6B;  // Peak crimson-magenta
    if (level_pct >= 74.0f) return 0xFF6B4A;  // Hot coral-orange
    if (level_pct >= 60.0f) return 0xFFA93A;  // Warm amber
    if (level_pct >= 46.0f) return 0xFFD166;  // Bright gold
    if (level_pct >= 32.0f) return 0x7AE582;  // Fresh lime-green
    if (level_pct >= 20.0f) return 0x2EE59D;  // Emerald
    if (level_pct >= 10.0f) return 0x38BDF8;  // Sky cyan
    return 0x1E6091;                          // Deep idle blue
}

lv_obj_t* MakeLabel(lv_obj_t* parent, int x, int y, int width, uint32_t hex,
                    lv_text_align_t align = LV_TEXT_ALIGN_LEFT,
                    lv_label_long_mode_t mode = LV_LABEL_LONG_WRAP) {
    auto* label = lv_label_create(parent);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_width(label, width);
    lv_label_set_long_mode(label, mode);
    lv_obj_set_style_text_color(label, lv_color_hex(hex), 0);
    lv_obj_set_style_text_align(label, align, 0);
    lv_obj_set_style_text_line_space(label, 1, 0);
    lv_label_set_text(label, "");
    return label;
}

lv_obj_t* MakePageContainer(lv_obj_t* parent, int height = 142) {
    auto* c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_pos(c, 0, 18);
    lv_obj_set_size(c, 128, height);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
    return c;
}

void AnimSetSizeCenteredCb(void* obj, int32_t v) {
    auto* o = static_cast<lv_obj_t*>(obj);
    lv_obj_set_size(o, v, v);
    lv_obj_align(o, LV_ALIGN_TOP_MID, 0, 8 + (34 - v) / 2);
}

void FormatMmSs(int total_s, char* out, size_t out_sz) {
    if (total_s < 0) total_s = 0;
    const int hrs = total_s / 3600;
    const int mins = (total_s % 3600) / 60;
    const int secs = total_s % 60;
    if (hrs > 0) {
        snprintf(out, out_sz, "%d:%02d:%02d", hrs, mins, secs);
    } else {
        snprintf(out, out_sz, "%02d:%02d", mins, secs);
    }
}
}  // namespace

void DashboardDisplay::SetupUI() {
    SpiLcdDisplay::SetupUI();
    DisplayLockGuard lock(this);
    if (ui_ready_) {
        return;
    }

    auto* panel = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, 128, 160);
    lv_obj_set_pos(panel, 0, 0);
    lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(panel, lv_color_hex(kBgHex), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(panel, lv_color_white(), 0);

    // --- Top bar (y=0..17) ---
    auto* top_bar = lv_obj_create(panel);
    lv_obj_remove_style_all(top_bar);
    lv_obj_set_pos(top_bar, 0, 0);
    lv_obj_set_size(top_bar, 128, 17);
    lv_obj_set_style_bg_color(top_bar, lv_color_hex(kTopBarHex), 0);
    lv_obj_set_style_bg_opa(top_bar, LV_OPA_COVER, 0);

    top_title_label_ = MakeLabel(top_bar, 3, 1, 70, kAccentCyan, LV_TEXT_ALIGN_LEFT, LV_LABEL_LONG_CLIP);
    top_dots_label_ = MakeLabel(top_bar, 72, 1, 28, kMutedHex, LV_TEXT_ALIGN_CENTER, LV_LABEL_LONG_CLIP);
    link_label_ = MakeLabel(top_bar, 100, 1, 25, kLinkHex, LV_TEXT_ALIGN_RIGHT, LV_LABEL_LONG_CLIP);

    // --- Page 0: Home ---
    page_home_ = MakePageContainer(panel, 142);
    air_label_ = MakeLabel(page_home_, 3, 2, 122, kAirHex);
    lv_obj_set_height(air_label_, 36);
    qa_label_ = MakeLabel(page_home_, 3, 40, 122, kQaHex);
    lv_obj_set_height(qa_label_, 72);
    weather_label_ = MakeLabel(page_home_, 3, 114, 122, kWeatherHex);
    lv_obj_set_height(weather_label_, 26);

    // --- Page 1: Music & Lyrics (y=18..127; bottom y=128..159 is the 16-band spectrum dock) ---
    page_music_ = MakePageContainer(panel, 110);
    music_title_label_ = MakeLabel(page_music_, 4, 1, 120, kQaHex, LV_TEXT_ALIGN_LEFT,
                                   LV_LABEL_LONG_SCROLL_CIRCULAR);
    music_artist_label_ = MakeLabel(page_music_, 4, 18, 86, kAccentCyan, LV_TEXT_ALIGN_LEFT,
                                    LV_LABEL_LONG_CLIP);
    music_vol_label_ = MakeLabel(page_music_, 90, 18, 34, kAccentGold, LV_TEXT_ALIGN_RIGHT,
                                 LV_LABEL_LONG_CLIP);

    music_lrc_label_ = MakeLabel(page_music_, 4, 36, 120, kAccentGold, LV_TEXT_ALIGN_CENTER);
    lv_obj_set_height(music_lrc_label_, 34);
    music_next_lrc_label_ = MakeLabel(page_music_, 4, 71, 120, kMutedHex, LV_TEXT_ALIGN_CENTER);
    lv_obj_set_height(music_next_lrc_label_, 18);

    music_bar_ = lv_bar_create(page_music_);
    lv_obj_set_pos(music_bar_, 6, 92);
    lv_obj_set_size(music_bar_, 116, 4);
    lv_bar_set_range(music_bar_, 0, 100);
    lv_obj_set_style_bg_color(music_bar_, lv_color_hex(0x233044), LV_PART_MAIN);
    lv_obj_set_style_bg_color(music_bar_, lv_color_hex(kAccentGreen), LV_PART_INDICATOR);
    music_time_label_ = MakeLabel(page_music_, 4, 97, 120, kMutedHex, LV_TEXT_ALIGN_CENTER,
                                  LV_LABEL_LONG_CLIP);

    // --- Page 2: Timer & Alarms ---
    page_timer_ = MakePageContainer(panel, 142);
    timer_name_label_ = MakeLabel(page_timer_, 4, 4, 120, kAccentGold, LV_TEXT_ALIGN_CENTER,
                                  LV_LABEL_LONG_CLIP);
    timer_big_label_ = MakeLabel(page_timer_, 4, 24, 120, kQaHex, LV_TEXT_ALIGN_CENTER,
                                 LV_LABEL_LONG_CLIP);
    timer_bar_ = lv_bar_create(page_timer_);
    lv_obj_set_pos(timer_bar_, 10, 48);
    lv_obj_set_size(timer_bar_, 108, 6);
    lv_bar_set_range(timer_bar_, 0, 100);
    lv_obj_set_style_bg_color(timer_bar_, lv_color_hex(0x233044), LV_PART_MAIN);
    lv_obj_set_style_bg_color(timer_bar_, lv_color_hex(kAccentGold), LV_PART_INDICATOR);
    timer_alarms_label_ = MakeLabel(page_timer_, 4, 60, 120, kWeatherHex, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_height(timer_alarms_label_, 78);

    // --- Page 3: Conversation & Voice Interaction (y=18..127; bottom y=128..159 is 16-band spectrum) ---
    page_chat_ = MakePageContainer(panel, 110);
    chat_state_label_ = MakeLabel(page_chat_, 4, 1, 120, kAccentGreen, LV_TEXT_ALIGN_LEFT,
                                  LV_LABEL_LONG_CLIP);
    chat_q_label_ = MakeLabel(page_chat_, 4, 19, 120, kAirHex);
    lv_obj_set_height(chat_q_label_, 34);
    chat_a_label_ = MakeLabel(page_chat_, 4, 54, 120, kQaHex);
    lv_obj_set_height(chat_a_label_, 54);

    // --- Shared Bottom 16-Band Real-Time Acoustic Spectrum Dock (y=128..159) ---
    spectrum_dock_ = lv_obj_create(panel);
    lv_obj_remove_style_all(spectrum_dock_);
    lv_obj_set_pos(spectrum_dock_, 0, kSpecDockY);
    lv_obj_set_size(spectrum_dock_, 128, kSpecDockH);
    lv_obj_set_style_bg_color(spectrum_dock_, lv_color_hex(0x05080F), 0);
    lv_obj_set_style_bg_opa(spectrum_dock_, LV_OPA_COVER, 0);
    lv_obj_remove_flag(spectrum_dock_, LV_OBJ_FLAG_SCROLLABLE);

    // Subtle divider line on top of spectrum dock
    auto* sep = lv_obj_create(spectrum_dock_);
    lv_obj_remove_style_all(sep);
    lv_obj_set_pos(sep, 4, 0);
    lv_obj_set_size(sep, 120, 1);
    lv_obj_set_style_bg_color(sep, lv_color_hex(0x1E2D45), 0);
    lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);

    for (int i = 0; i < kSpectrumBands; ++i) {
        const int x = kSpecStartX + i * kSpecStepX;

        auto* bar = lv_obj_create(spectrum_dock_);
        lv_obj_remove_style_all(bar);
        lv_obj_set_pos(bar, x, kSpecBaseY - 2);
        lv_obj_set_size(bar, kSpecBarW, 2);
        lv_obj_set_style_radius(bar, 1, 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(0x1E6091), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        spec_bars_[i] = bar;

        auto* peak = lv_obj_create(spectrum_dock_);
        lv_obj_remove_style_all(peak);
        lv_obj_set_pos(peak, x, kSpecBaseY - 4);
        lv_obj_set_size(peak, kSpecBarW, 2);
        lv_obj_set_style_bg_color(peak, lv_color_hex(0xF8FAFC), 0);
        lv_obj_set_style_bg_opa(peak, LV_OPA_COVER, 0);
        spec_peaks_[i] = peak;
    }

    // --- Device Control Success Animation Overlay ---
    ctrl_overlay_ = lv_obj_create(panel);
    lv_obj_remove_style_all(ctrl_overlay_);
    lv_obj_set_size(ctrl_overlay_, 114, 100);
    lv_obj_align(ctrl_overlay_, LV_ALIGN_CENTER, 0, 6);
    lv_obj_set_style_bg_color(ctrl_overlay_, lv_color_hex(kCardHex), 0);
    lv_obj_set_style_bg_opa(ctrl_overlay_, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ctrl_overlay_, 10, 0);
    lv_obj_set_style_border_width(ctrl_overlay_, 2, 0);
    lv_obj_set_style_border_color(ctrl_overlay_, lv_color_hex(kAccentGreen), 0);
    lv_obj_add_flag(ctrl_overlay_, LV_OBJ_FLAG_HIDDEN);

    ctrl_badge_ = lv_obj_create(ctrl_overlay_);
    lv_obj_remove_style_all(ctrl_badge_);
    lv_obj_set_size(ctrl_badge_, 34, 34);
    lv_obj_align(ctrl_badge_, LV_ALIGN_TOP_MID, 0, 8);
    lv_obj_set_style_radius(ctrl_badge_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(ctrl_badge_, lv_color_hex(kAccentGreen), 0);
    lv_obj_set_style_bg_opa(ctrl_badge_, LV_OPA_COVER, 0);

    ctrl_icon_label_ = lv_label_create(ctrl_badge_);
    lv_obj_set_style_text_color(ctrl_icon_label_, lv_color_hex(0x08140F), 0);
    lv_label_set_text(ctrl_icon_label_, "✓");
    lv_obj_center(ctrl_icon_label_);

    ctrl_dev_label_ = MakeLabel(ctrl_overlay_, 4, 48, 106, kQaHex, LV_TEXT_ALIGN_CENTER,
                                LV_LABEL_LONG_CLIP);
    ctrl_act_label_ = MakeLabel(ctrl_overlay_, 4, 68, 106, kAccentGreen, LV_TEXT_ALIGN_CENTER,
                                LV_LABEL_LONG_CLIP);

    // 60ms (~16.7 fps) LVGL timer for smooth real-time 16-band spectrum & peak decay
    spec_timer_ = lv_timer_create(&DashboardDisplay::SpectrumTimerCb, 60, this);

    ui_ready_ = true;
    RenderTopBar();
    RenderAir();
    RenderQa();
    RenderMusic();
    RenderTimer();
    RenderVoiceState();
    lv_label_set_text(weather_label_, weather_text_.c_str());
    ApplyPageVisibility();
    ESP_LOGI(TAG, "interactive dashboard UI with 16-band real spectrum ready");
}

void DashboardDisplay::SpectrumTimerCb(lv_timer_t* timer) {
    auto* self = static_cast<DashboardDisplay*>(lv_timer_get_user_data(timer));
    if (self) {
        self->RenderSpectrumFrame();
    }
}

void DashboardDisplay::PushSpectrum(const uint8_t levels[kSpectrumBands]) {
    std::lock_guard<std::mutex> lock(spec_mutex_);
    for (int i = 0; i < kSpectrumBands; ++i) {
        spec_target_[i] = levels[i] > 100 ? 100 : levels[i];
    }
}

void DashboardDisplay::RenderSpectrumFrame() {
    if (!ui_ready_ || !spectrum_dock_) return;
    if (current_page_ != Page::kMusic && current_page_ != Page::kChat) {
        return;
    }

    std::array<uint8_t, kSpectrumBands> target{};
    {
        std::lock_guard<std::mutex> lock(spec_mutex_);
        target = spec_target_;
    }

    for (int i = 0; i < kSpectrumBands; ++i) {
        const float tgt = static_cast<float>(target[i]);
        // Fast attack upward, smooth gravity decay downward
        if (tgt >= spec_curr_[i]) {
            spec_curr_[i] = spec_curr_[i] * 0.25f + tgt * 0.75f;
        } else {
            spec_curr_[i] = std::max(0.0f, spec_curr_[i] - 5.5f);
            if (spec_curr_[i] < tgt) spec_curr_[i] = tgt;
        }

        // Peak-hold cap with brief hold (~240ms) then smooth fall
        if (spec_curr_[i] >= spec_peak_[i]) {
            spec_peak_[i] = spec_curr_[i];
            spec_peak_hold_[i] = 4;
        } else if (spec_peak_hold_[i] > 0) {
            --spec_peak_hold_[i];
        } else {
            spec_peak_[i] = std::max(spec_curr_[i], spec_peak_[i] - 3.2f);
        }

        // Quantize to 13 visible 2px steps (2..26px) for crisp hi-fi segmented bar feel
        int h = static_cast<int>(std::lround((spec_curr_[i] / 100.0f) * kSpecMaxBarH));
        h = std::clamp(h, 2, kSpecMaxBarH);
        const int bar_y = kSpecBaseY - h;

        int ph = static_cast<int>(std::lround((spec_peak_[i] / 100.0f) * kSpecMaxBarH));
        ph = std::clamp(ph, 2, kSpecMaxBarH);
        const int peak_y = std::max(2, kSpecBaseY - ph - 2);

        lv_obj_set_y(spec_bars_[i], bar_y);
        lv_obj_set_height(spec_bars_[i], h);
        lv_obj_set_style_bg_color(spec_bars_[i], lv_color_hex(SpectrumLevelColor(spec_curr_[i])), 0);

        lv_obj_set_y(spec_peaks_[i], peak_y);
        const uint32_t peak_col = (spec_peak_[i] >= 70.0f) ? 0xFFE38A : 0xCBD5E1;
        lv_obj_set_style_bg_color(spec_peaks_[i], lv_color_hex(peak_col), 0);
    }
}

void DashboardDisplay::ApplyPageVisibility() {
    if (!ui_ready_) return;
    auto set_vis = [](lv_obj_t* obj, bool show) {
        if (!obj) return;
        if (show) {
            lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
        }
    };
    set_vis(page_home_, current_page_ == Page::kHome);
    set_vis(page_music_, current_page_ == Page::kMusic);
    set_vis(page_timer_, current_page_ == Page::kTimer);
    set_vis(page_chat_, current_page_ == Page::kChat);
    set_vis(spectrum_dock_, current_page_ == Page::kMusic || current_page_ == Page::kChat);
    RenderTopBar();
}

void DashboardDisplay::RenderTopBar() {
    if (!ui_ready_) return;
    const char* title = "小爱屏";
    const char* dots = "1/4";
    switch (current_page_) {
        case Page::kHome:
            title = "小爱看板";
            dots = "1/4";
            break;
        case Page::kMusic:
            title = "音乐歌词";
            dots = "2/4";
            break;
        case Page::kTimer:
            title = "定时闹钟";
            dots = "3/4";
            break;
        case Page::kChat:
            title = "小爱对话";
            dots = "4/4";
            break;
        default:
            break;
    }
    const char* link = "--";
    if (!ble_status_.empty()) {
        link = ble_status_.c_str();
    } else if (ble_connected_ && online_) {
        link = "B+";
    } else if (ble_connected_) {
        link = "BT";
    } else if (online_) {
        link = "OK";
    }
    lv_label_set_text(top_title_label_, title);
    lv_label_set_text(top_dots_label_, dots);
    lv_label_set_text(link_label_, link);
}

void DashboardDisplay::SetPage(Page page, bool manual) {
    if (page >= Page::kCount) page = Page::kHome;
    current_page_ = page;
    idle_return_s_ = (page == Page::kHome) ? 0 : (manual ? 45 : 30);
    if (!ui_ready_) return;
    DisplayLockGuard lock(this);
    ApplyPageVisibility();
}

void DashboardDisplay::NextPage() {
    uint8_t next = (static_cast<uint8_t>(current_page_) + 1) % static_cast<uint8_t>(Page::kCount);
    SetPage(static_cast<Page>(next), true);
}

void DashboardDisplay::HideControlOverlay() {
    if (!ui_ready_ || !ctrl_overlay_) return;
    lv_anim_delete(ctrl_badge_, AnimSetSizeCenteredCb);
    lv_obj_add_flag(ctrl_overlay_, LV_OBJ_FLAG_HIDDEN);
}

void DashboardDisplay::Tick1s() {
    if (!ui_ready_) return;
    DisplayLockGuard lock(this);

    if (ctrl_hide_countdown_s_ > 0) {
        if (--ctrl_hide_countdown_s_ == 0) {
            HideControlOverlay();
        }
    }

    if (music_playing_ && music_dur_s_ > 0 && music_pos_s_ < music_dur_s_) {
        ++music_pos_s_;
        if (current_page_ == Page::kMusic) {
            RenderMusic();
        }
    }

    if (timer_rem_s_ > 0) {
        --timer_rem_s_;
        if (current_page_ == Page::kTimer) {
            RenderTimer();
        }
    }

    if (idle_return_s_ > 0) {
        const bool hold_music = (current_page_ == Page::kMusic && music_playing_);
        const bool hold_timer = (current_page_ == Page::kTimer && timer_rem_s_ > 0 && timer_rem_s_ <= 60);
        if (!hold_music && !hold_timer && --idle_return_s_ == 0) {
            current_page_ = Page::kHome;
            ApplyPageVisibility();
        }
    }
}

void DashboardDisplay::SetChatMessage(const char* role, const char* content) {
    if (role == nullptr || content == nullptr) return;
    if (strcmp(role, "user") == 0) {
        question_ = content;
        answer_.clear();
    } else if (strcmp(role, "assistant") == 0) {
        answer_ = content;
    } else {
        return;
    }
    RenderQa();
}

void DashboardDisplay::RenderAir() {
    if (!ui_ready_) return;
    char temp_buf[12] = "--C";
    if (air_valid_) snprintf(temp_buf, sizeof(temp_buf), "%.0fC", temp_);
    char hum_buf[16] = "--%";
    if (humidity_ >= 0) snprintf(hum_buf, sizeof(hum_buf), "%d%%", humidity_);
    char co2_buf[16] = "----";
    if (co2_ >= 0) snprintf(co2_buf, sizeof(co2_buf), "%d", co2_);
    char line[64];
    snprintf(line, sizeof(line), "%s %s\nCO2 %s", temp_buf, hum_buf, co2_buf);
    DisplayLockGuard lock(this);
    lv_label_set_text(air_label_, line);
}

void DashboardDisplay::RenderQa() {
    if (!ui_ready_) return;
    std::string text;
    if (!question_.empty()) {
        text = "Q " + question_ + "\n";
    }
    if (!answer_.empty()) {
        text += "A " + answer_;
    }
    if (text.empty()) {
        text = "等待小爱互动...";
    }
    DisplayLockGuard lock(this);
    lv_label_set_text(qa_label_, text.c_str());
    lv_label_set_text(chat_q_label_, question_.empty() ? "问: --" : ("问: " + question_).c_str());
    lv_label_set_text(chat_a_label_, answer_.empty() ? "答: 等待回复..." : ("答: " + answer_).c_str());
}

void DashboardDisplay::RenderMusic() {
    if (!ui_ready_) return;
    lv_label_set_text(music_title_label_,
                      music_title_.empty() ? "未在播放音乐" : music_title_.c_str());
    lv_label_set_text(music_artist_label_,
                      music_artist_.empty() ? (music_playing_ ? "小爱音乐" : "--") : music_artist_.c_str());
    char vol_buf[16] = "";
    if (music_vol_ >= 0) {
        snprintf(vol_buf, sizeof(vol_buf), "V%d", music_vol_);
    }
    lv_label_set_text(music_vol_label_, vol_buf);

    lv_label_set_text(music_lrc_label_,
                      music_lyric_.empty() ? (music_playing_ ? "♪ 正在播放..." : "空闲待机中")
                                           : music_lyric_.c_str());
    lv_label_set_text(music_next_lrc_label_, music_next_lyric_.c_str());

    int pct = 0;
    if (music_dur_s_ > 0) {
        pct = std::clamp((music_pos_s_ * 100) / music_dur_s_, 0, 100);
    }
    lv_bar_set_value(music_bar_, pct, LV_ANIM_OFF);

    char pbuf[16], dbuf[16], tbuf[40];
    FormatMmSs(music_pos_s_, pbuf, sizeof(pbuf));
    FormatMmSs(music_dur_s_, dbuf, sizeof(dbuf));
    if (music_dur_s_ > 0) {
        snprintf(tbuf, sizeof(tbuf), "%s / %s", pbuf, dbuf);
    } else {
        snprintf(tbuf, sizeof(tbuf), "%s", music_playing_ ? "播放中" : "已暂停");
    }
    lv_label_set_text(music_time_label_, tbuf);
}

void DashboardDisplay::RenderTimer() {
    if (!ui_ready_) return;
    if (timer_rem_s_ > 0) {
        lv_label_set_text(timer_name_label_,
                          timer_name_.empty() ? "倒计时" : timer_name_.c_str());
        char tbuf[24];
        FormatMmSs(timer_rem_s_, tbuf, sizeof(tbuf));
        lv_label_set_text(timer_big_label_, tbuf);
        int pct = 100;
        if (timer_total_s_ > 0) {
            pct = std::clamp((timer_rem_s_ * 100) / timer_total_s_, 0, 100);
        }
        lv_bar_set_value(timer_bar_, pct, LV_ANIM_OFF);
    } else {
        lv_label_set_text(timer_name_label_, "定时与闹钟");
        lv_label_set_text(timer_big_label_, "--:--");
        lv_bar_set_value(timer_bar_, 0, LV_ANIM_OFF);
    }
    lv_label_set_text(timer_alarms_label_,
                      timer_alarms_.empty() ? "暂无闹钟或提醒" : timer_alarms_.c_str());
}

void DashboardDisplay::RenderVoiceState() {
    if (!ui_ready_) return;
    const char* txt = "待机中";
    uint32_t col = kMutedHex;
    if (voice_state_ == "listen") {
        txt = "● 正在聆听...";
        col = kAccentGreen;
    } else if (voice_state_ == "think") {
        txt = "● 思考中...";
        col = kAccentGold;
    } else if (voice_state_ == "speak") {
        txt = "● 小爱回复中...";
        col = kAccentCyan;
    }
    lv_obj_set_style_text_color(chat_state_label_, lv_color_hex(col), 0);
    lv_label_set_text(chat_state_label_, txt);
}

void DashboardDisplay::UpdateAir(bool valid, float celsius, int humidity, int co2, float hcho,
                                 float tvoc) {
    air_valid_ = valid;
    temp_ = celsius;
    humidity_ = humidity;
    co2_ = co2;
    hcho_ = hcho;
    tvoc_ = tvoc;
    RenderAir();
}

void DashboardDisplay::SetWeather(const std::string& line) {
    weather_text_ = line;
    if (!ui_ready_) return;
    DisplayLockGuard lock(this);
    lv_label_set_text(weather_label_, weather_text_.c_str());
}

void DashboardDisplay::SetQa(const std::string& question, const std::string& answer) {
    question_ = question;
    answer_ = answer;
    RenderQa();
    if (!question_.empty() || !answer_.empty()) {
        SetPage(Page::kChat, false);
    }
}

void DashboardDisplay::SetOnline(bool online) {
    online_ = online;
    if (!ui_ready_) return;
    DisplayLockGuard lock(this);
    RenderTopBar();
}

void DashboardDisplay::SetBleConnected(bool connected) {
    ble_connected_ = connected;
    if (!connected) {
        ble_status_.clear();
    }
    if (!ui_ready_) return;
    DisplayLockGuard lock(this);
    RenderTopBar();
}

void DashboardDisplay::SetBleStatus(const std::string& status) {
    ble_status_ = status;
    if (!ui_ready_) return;
    DisplayLockGuard lock(this);
    RenderTopBar();
}

void DashboardDisplay::SetMusic(bool playing, const std::string& title, const std::string& artist,
                                int pos_s, int dur_s, int vol, const std::string& lyric,
                                const std::string& next_lyric) {
    music_playing_ = playing;
    if (!title.empty()) music_title_ = title;
    if (!artist.empty()) music_artist_ = artist;
    if (pos_s >= 0) music_pos_s_ = pos_s;
    if (dur_s >= 0) music_dur_s_ = dur_s;
    if (vol >= 0) music_vol_ = vol;
    if (!lyric.empty() || !playing) music_lyric_ = lyric;
    if (!next_lyric.empty() || !playing) music_next_lyric_ = next_lyric;

    if (!ui_ready_) return;
    {
        DisplayLockGuard lock(this);
        RenderMusic();
        if (playing && !music_title_.empty()) {
            std::string mini = "♪ " + music_title_;
            lv_label_set_text(weather_label_, mini.c_str());
        } else if (!playing) {
            lv_label_set_text(weather_label_, weather_text_.c_str());
        }
    }
    if (playing) {
        SetPage(Page::kMusic, false);
    }
}

void DashboardDisplay::SetLyric(const std::string& lyric, const std::string& next_lyric, int pos_s) {
    music_lyric_ = lyric;
    music_next_lyric_ = next_lyric;
    if (pos_s >= 0) music_pos_s_ = pos_s;
    if (!ui_ready_) return;
    DisplayLockGuard lock(this);
    RenderMusic();
}

void DashboardDisplay::SetTimer(const std::string& name, int rem_s, int total_s,
                                const std::string& alarms_text) {
    timer_name_ = name;
    timer_rem_s_ = rem_s;
    timer_total_s_ = (total_s > 0) ? total_s : std::max(rem_s, 1);
    timer_alarms_ = alarms_text;
    if (!ui_ready_) return;
    {
        DisplayLockGuard lock(this);
        RenderTimer();
    }
    if (rem_s > 0) {
        SetPage(Page::kTimer, false);
    }
}

void DashboardDisplay::ShowDeviceControl(bool ok, const std::string& device,
                                         const std::string& action) {
    if (!ui_ready_) return;
    DisplayLockGuard lock(this);
    const uint32_t col = ok ? kAccentGreen : kAccentRed;
    lv_obj_set_style_border_color(ctrl_overlay_, lv_color_hex(col), 0);
    lv_obj_set_style_bg_color(ctrl_badge_, lv_color_hex(col), 0);
    lv_obj_set_style_text_color(ctrl_act_label_, lv_color_hex(col), 0);
    lv_label_set_text(ctrl_icon_label_, ok ? "✓" : "!");
    lv_label_set_text(ctrl_dev_label_, device.empty() ? "智能设备" : device.c_str());
    lv_label_set_text(ctrl_act_label_, action.empty() ? (ok ? "控制成功" : "控制失败") : action.c_str());
    lv_obj_remove_flag(ctrl_overlay_, LV_OBJ_FLAG_HIDDEN);

    lv_anim_delete(ctrl_badge_, AnimSetSizeCenteredCb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, ctrl_badge_);
    lv_anim_set_exec_cb(&a, AnimSetSizeCenteredCb);
    lv_anim_set_values(&a, 14, 34);
    lv_anim_set_duration(&a, 320);
    lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
    lv_anim_start(&a);

    ctrl_hide_countdown_s_ = 4;
}

void DashboardDisplay::SetVoiceState(const std::string& state) {
    voice_state_ = state;
    if (!ui_ready_) return;
    {
        DisplayLockGuard lock(this);
        RenderVoiceState();
    }
    if (state == "listen" || state == "think" || state == "speak") {
        SetPage(Page::kChat, false);
    }
}
