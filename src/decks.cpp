#include "decks.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>

namespace aether {

namespace {
constexpr float kPi = 3.14159265358979323846f;

const char* DECK_NAMES[5] = {"中枢", "智能体", "算力", "甲板", "实验室"};

std::string state_zh(const std::string& st) {
    if (st == "working")  return "运行中";
    if (st == "thinking") return "思考中";
    if (st == "waiting")  return "等待确认";
    if (st == "error")    return "异常告警";
    if (st == "done")     return "已完成";
    if (st == "idle")     return "待机";
    return "待命";
}

SDL_Color state_color(const std::string& st, const Theme& th) {
    if (st == "working")  return th.ok;
    if (st == "thinking") return th.accent2;
    if (st == "waiting")  return th.warn;
    if (st == "error")    return th.danger;
    if (st == "done")     return th.accent;
    return th.text_dim;
}

std::string format_elapsed(int sec) {
    if (sec < 60) return std::to_string(sec) + "秒前";
    if (sec < 3600) return std::to_string(sec / 60) + "分钟前";
    return std::to_string(sec / 3600) + "小时前";
}

std::string current_hhmmss(bool with_sec = false) {
    std::time_t t = std::time(nullptr);
    std::tm lt{};
    localtime_r(&t, &lt);
    char buf[32];
    if (with_sec) std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", lt.tm_hour, lt.tm_min, lt.tm_sec);
    else          std::snprintf(buf, sizeof(buf), "%02d:%02d", lt.tm_hour, lt.tm_min);
    return buf;
}

std::string current_date_zh() {
    std::time_t t = std::time(nullptr);
    std::tm lt{};
    localtime_r(&t, &lt);
    static const char* WDAYS[7] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%04d年%02d月%02d日  %s",
                  lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, WDAYS[lt.tm_wday % 7]);
    return buf;
}

// 12 vertices of regular icosahedron + 30 edges
struct Vec3 { float x, y, z; };
const Vec3 ICO_VERTS[12] = {
    {-0.5257f,  0.8507f,  0.0f}, { 0.5257f,  0.8507f,  0.0f},
    {-0.5257f, -0.8507f,  0.0f}, { 0.5257f, -0.8507f,  0.0f},
    { 0.0f, -0.5257f,  0.8507f}, { 0.0f,  0.5257f,  0.8507f},
    { 0.0f, -0.5257f, -0.8507f}, { 0.0f,  0.5257f, -0.8507f},
    { 0.8507f,  0.0f, -0.5257f}, { 0.8507f,  0.0f,  0.5257f},
    {-0.8507f,  0.0f, -0.5257f}, {-0.8507f,  0.0f,  0.5257f}
};
const int ICO_EDGES[30][2] = {
    {0,1},{0,5},{0,7},{0,10},{0,11}, {1,5},{1,7},{1,8},{1,9},
    {2,3},{2,4},{2,6},{2,10},{2,11}, {3,4},{3,6},{3,8},{3,9},
    {4,5},{4,9},{4,11}, {5,9},{5,11}, {6,7},{6,8},{6,10},
    {7,8},{7,10}, {8,9}, {10,11}
};
} // namespace

AetherApp::AetherApp(Gfx& gfx, TrimuiHardware& hw, SynthAudio& audio, NetClient& net)
    : gfx_(gfx), hw_(hw), audio_(audio), net_(net) {
    gpu_hist_.assign(48, 12.0f);
    cpu_hist_.assign(48, 8.0f);
    uint32_t rng = 0x1337C0DEu;
    auto rnd = [&]() {
        rng = rng * 1664525u + 1013904223u;
        return static_cast<float>((rng >> 8) & 0xFFFF) / 65536.0f;
    };
    for (int i = 0; i < 64; ++i) {
        stars_.push_back({rnd(), rnd(), 0.3f + rnd() * 0.7f, 0.015f + rnd() * 0.035f});
    }
    hw_.poll_sensors(local_hw_);
    prev_fn_switch_ = local_hw_.fn_switch;
    if (local_hw_.fn_switch) {
        hw_.set_stealth(true);
        audio_.set_muted(true);
    }
}

void AetherApp::load_config(const std::string& path) {
    config_path_ = path;
    std::ifstream ifs(path);
    if (!ifs.is_open()) return;
    std::string line;
    while (std::getline(ifs, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        if (k == "theme") theme_idx_ = std::clamp(std::atoi(v.c_str()), 0, 3);
        else if (k == "led_mode") hw_.set_led_mode(static_cast<LedMode>(std::clamp(std::atoi(v.c_str()), 0, 4)));
        else if (k == "led_bright") hw_.set_led_brightness(std::atoi(v.c_str()));
        else if (k == "hue") hw_.set_custom_hue(static_cast<float>(std::atof(v.c_str())));
        else if (k == "haptics") hw_.set_haptics_enabled(std::atoi(v.c_str()) != 0);
        else if (k == "motor_mv") hw_.set_motor_voltage_mv(std::atoi(v.c_str()));
        else if (k == "volume") audio_.set_volume(std::atoi(v.c_str()));
        else if (k == "best_score") game_.set_best_score(std::atoi(v.c_str()));
    }
}

void AetherApp::save_config(const std::string& path) const {
    const std::string& target = path.empty() ? config_path_ : path;
    if (target.empty()) return;
    std::ofstream ofs(target);
    if (!ofs.is_open()) return;
    ofs << "theme=" << theme_idx_ << "\n";
    ofs << "led_mode=" << static_cast<int>(hw_.led_mode()) << "\n";
    ofs << "led_bright=" << hw_.led_brightness() << "\n";
    ofs << "hue=" << static_cast<int>(hw_.custom_hue()) << "\n";
    ofs << "haptics=" << (hw_.haptics_enabled() ? 1 : 0) << "\n";
    ofs << "motor_mv=" << hw_.motor_voltage_mv() << "\n";
    ofs << "volume=" << audio_.volume() << "\n";
    ofs << "best_score=" << game_.best_score() << "\n";
}

void AetherApp::push_toast(bool ok, const std::string& title, const std::string& detail, double now_s) {
    toast_.ok = ok;
    toast_.title = title;
    toast_.detail = detail;
    toast_.born_time = now_s;
    toast_.duration = 3.2;
    has_toast_ = true;
}

void AetherApp::add_cmd_history(const std::string& title, bool ok) {
    cmd_history_.push_front({current_hhmmss(true), title, ok});
    while (cmd_history_.size() > 6) cmd_history_.pop_back();
}

void AetherApp::switch_deck(int next, double now_s) {
    int clamped = (next % 5 + 5) % 5;
    if (clamped == deck_) return;
    int dir = (clamped > deck_) ? 1 : -1;
    if (deck_ == 4 && clamped == 0) dir = 1;
    if (deck_ == 0 && clamped == 4) dir = -1;
    deck_ = clamped;
    deck_anim_x_ = static_cast<float>(dir * 260);
    audio_.play(SfxType::DeckWhoosh);
    hw_.rumble(HapticPattern::Tick);
    (void)now_s;
}

void AetherApp::trigger_macro(int idx, double now_s) {
    if (idx < 0 || idx >= static_cast<int>(snap_.macros.size())) return;
    const auto& m = snap_.macros[idx];
    macro_press_[idx % 9] = 1.0f;
    SDL_Color ac = hex_to_color(m.accent_hex);
    hw_.flash_led(ac, 0.28f);

    if (m.id == "pomodoro_toggle") {
        pomo_running_ = !pomo_running_;
        if (pomo_remaining_ <= 1.0f) pomo_remaining_ = pomo_total_;
        audio_.play(SfxType::Confirm);
        hw_.rumble(HapticPattern::Double);
        push_toast(true, pomo_running_ ? "番茄专注钟已启动" : "番茄专注钟已暂停",
                   "25 分钟深度工作倒计时", now_s);
        add_cmd_history(pomo_running_ ? "启动番茄钟" : "暂停番茄钟", true);
        return;
    }
    if (m.id == "led_cycle") {
        int nm = (static_cast<int>(hw_.led_mode()) + 1) % 5;
        hw_.set_led_mode(static_cast<LedMode>(nm));
        audio_.play(SfxType::Pulse);
        hw_.rumble(HapticPattern::Confirm);
        push_toast(true, "22-LED 氛围灯已切换", TrimuiHardware::led_mode_name(hw_.led_mode()), now_s);
        add_cmd_history(std::string("灯效:") + TrimuiHardware::led_mode_name(hw_.led_mode()), true);
        return;
    }
    if (m.id == "haptic_test") {
        audio_.play(SfxType::Chime);
        hw_.rumble(HapticPattern::Nova);
        hw_.flash_led({255, 190, 64, 255}, 0.55f);
        push_toast(true, "触觉与22-LED硬件自检", "震动马达与多区RGB灯效响应正常", now_s);
        add_cmd_history("硬件触觉灯效自检", true);
        return;
    }
    if (m.id == "clear_alerts") {
        has_toast_ = false;
        audio_.play(SfxType::Cancel);
        hw_.rumble(HapticPattern::Tick);
        push_toast(true, "已静音并清空预警", "全部待命状态已确认", now_s);
        add_cmd_history("清空预警状态", true);
        return;
    }

    // Host wireless actions
    audio_.play(SfxType::Confirm);
    hw_.rumble(HapticPattern::Confirm);
    if (!snap_.connected) {
        push_toast(false, "主机未连接", "请先在 PC 端启动 run_host.sh", now_s);
        add_cmd_history(m.title + " (离线)", false);
        return;
    }
    net_.send_action(m.id);
    add_cmd_history(m.title, true);
}

void AetherApp::open_fullscreen_chat(const AgentInfo& ag, double now_s) {
    chat_open_ = true;
    chat_cid_ = ag.full_id;
    chat_title_ = ag.name;
    chat_state_ = ag.state;
    chat_steps_ = ag.steps;
    chat_scroll_y_ = 0.0f;
    chat_target_y_ = 0.0f;
    chat_total_h_ = 0;
    chat_blocks_.clear();
    chat_msgs_.clear();
    chat_last_fetch_ = now_s;

    if (!ag.full_id.empty()) {
        // Instantly seed with cached preview messages if already loaded so opening feels 0ms instant!
        if (preview_loaded_cid_ == ag.full_id && !preview_msgs_.empty()) {
            chat_msgs_ = preview_msgs_;
            rebuild_full_chat_layout(true);
        }
        chat_loading_ = true;
        if (snap_.connected) {
            net_.send_conv_fetch(ag.full_id, 36, true);
        }
    } else {
        // Fallback for non-Antigravity agents (Codex/process): display their logs cleanly
        chat_loading_ = false;
        for (const auto& l : ag.logs) {
            chat_msgs_.push_back({"ai", "", l});
        }
        rebuild_full_chat_layout(true);
    }
}

void AetherApp::rebuild_preview_layout() {
    preview_blocks_.clear();
    int max_w = 534 - 114;
    size_t start_i = (preview_msgs_.size() > 5) ? (preview_msgs_.size() - 5) : 0;
    int y = 0;
    for (size_t i = start_i; i < preview_msgs_.size(); ++i) {
        ChatBlock b;
        b.is_user = (preview_msgs_[i].role == "user");
        b.time = preview_msgs_[i].time;
        b.lines = gfx_.wrap_text_lines(preview_msgs_[i].text, 13, FontRole::Body, max_w, 2);
        if (b.lines.empty()) b.lines.push_back(preview_msgs_[i].text);
        b.y_top = y;
        b.height = 12 + static_cast<int>(b.lines.size()) * 21;
        y += b.height + 7;
        preview_blocks_.push_back(std::move(b));
    }
}

void AetherApp::rebuild_full_chat_layout(bool jump_to_bottom) {
    constexpr int VIEW_H = 636;
    constexpr int CARD_W = 948; // inside x:24..972, leaving clean right scrollbar margin
    constexpr int TEXT_W = CARD_W - 44;
    constexpr int LINE_H = 27;

    bool was_near_bottom = jump_to_bottom || (chat_total_h_ <= VIEW_H) ||
                           (chat_target_y_ >= static_cast<float>(chat_total_h_ - VIEW_H - 90));

    chat_blocks_.clear();
    int y = 14;
    for (const auto& cm : chat_msgs_) {
        ChatBlock b;
        b.is_user = (cm.role == "user");
        b.time = cm.time;
        b.lines = gfx_.wrap_text_lines(cm.text, 16, FontRole::Body, TEXT_W, 38);
        if (b.lines.empty()) b.lines.push_back(cm.text);
        b.y_top = y;
        b.height = 42 + static_cast<int>(b.lines.size()) * LINE_H + 12;
        y += b.height + 14;
        chat_blocks_.push_back(std::move(b));
    }
    chat_total_h_ = y + 10;

    float max_scroll = std::max(0.0f, static_cast<float>(chat_total_h_ - VIEW_H));
    if (was_near_bottom) {
        chat_target_y_ = max_scroll;
        if (jump_to_bottom) chat_scroll_y_ = max_scroll;
    } else {
        chat_target_y_ = std::clamp(chat_target_y_, 0.0f, max_scroll);
        chat_scroll_y_ = std::clamp(chat_scroll_y_, 0.0f, max_scroll);
    }
}

void AetherApp::on_voice_hold_begin(double now_s) {
    // If user holds [↓] right inside an open Result/Running reply HUD, continue the SAME active conversation!
    bool follow_up = (voice_phase_ == VoiceHudPhase::Result || voice_phase_ == VoiceHudPhase::Running) &&
                     !voice_locked_id_.empty();
    std::string prev_id = voice_locked_id_;
    std::string prev_title = voice_locked_title_;

    overlay_open_ = false;
    ++voice_seq_;
    int cur_seq = voice_seq_;
    voice_phase_ = VoiceHudPhase::Listening;
    voice_phase_time_ = now_s;
    voice_ok_ = true;
    voice_has_local_hint_ = false;
    voice_reply_scroll_ = 0;
    voice_reply_total_lines_ = 0;
    voice_locked_mode_ = false;
    voice_locked_id_.clear();
    voice_locked_title_.clear();
    voice_text_.clear();
    voice_route_.clear();
    voice_reply_.clear();

    if (follow_up) {
        voice_locked_mode_ = true;
        voice_locked_id_ = prev_id;
        voice_locked_title_ = prev_title;
    } else if (chat_open_ && !chat_cid_.empty()) {
        // Inside Full-Screen Conversation Reader: lock directly to the currently open conversation!
        voice_locked_mode_ = true;
        voice_locked_id_ = chat_cid_;
        voice_locked_title_ = chat_title_;
    } else if (deck_ == 1 && !snap_.agents.empty() && agent_sel_ < static_cast<int>(snap_.agents.size())) {
        const auto& ag = snap_.agents[agent_sel_];
        if (!ag.full_id.empty()) {
            voice_locked_mode_ = true;
            voice_locked_id_ = ag.full_id;
            voice_locked_title_ = ag.name;
            for (size_t i = 0; i < snap_.agy_targets.size(); ++i) {
                if (snap_.agy_targets[i].id == ag.full_id) {
                    voice_target_idx_ = static_cast<int>(i);
                    break;
                }
            }
        }
    } else {
        // Default picker cursor to index 0 ("＋ 新建反重力对话") so user actively chooses New or Existing!
        voice_target_idx_ = 0;
        voice_target_scroll_ = 0;
    }

    audio_.play(SfxType::MicOpen);
    hw_.rumble(HapticPattern::Tick);
    hw_.flash_led(THEMES[theme_idx_].accent, 0.16f);

    if (snap_.connected) {
        net_.send_voice_start(cur_seq, 16000);
    }
    voice_.start_mic([this, cur_seq](const int16_t* pcm, size_t count) {
        if (count == 0) return;
        std::string b64 = base64_encode(reinterpret_cast<const uint8_t*>(pcm), count * sizeof(int16_t));
        net_.send_voice_chunk(cur_seq, b64);
    });
}

void AetherApp::on_voice_hold_end(double now_s) {
    if (voice_phase_ != VoiceHudPhase::Listening) return;
    voice_.stop();
    audio_.play(SfxType::MicSend);
    hw_.rumble(HapticPattern::Confirm);

    if (!snap_.connected) {
        voice_phase_ = VoiceHudPhase::Result;
        voice_phase_time_ = now_s;
        voice_ok_ = false;
        voice_route_ = "主机离线";
        voice_reply_ = "请先在 PC 端启动 run_host.sh（端口 17888），连接后按住方向下键 [↓] 即可实时转写并确认下发至反重力对话。";
        return;
    }

    voice_phase_ = VoiceHudPhase::Finalizing;
    voice_phase_time_ = now_s;
    net_.send_voice_end(voice_seq_);
}

void AetherApp::on_button(ButtonEvent ev, double now_s) {
    if (ev == ButtonEvent::Menu) {
        voice_.stop();
        save_config("");
        quit_ = true;
        return;
    }

    // Voice HUD modal controls (Listening / Finalizing / Confirm / Result)
    if (voice_phase_ != VoiceHudPhase::Idle) {
        if (voice_phase_ == VoiceHudPhase::Listening) {
            if (ev == ButtonEvent::B) {
                voice_.stop();
                net_.send_voice_cancel(voice_seq_);
                voice_phase_ = VoiceHudPhase::Idle;
                audio_.play(SfxType::Cancel);
            }
            return;
        }
        if (voice_phase_ == VoiceHudPhase::Confirm) {
            int tn = static_cast<int>(snap_.agy_targets.size());
            bool prev_btn = (ev == ButtonEvent::Left || ev == ButtonEvent::Up || ev == ButtonEvent::L1 || ev == ButtonEvent::L2);
            bool next_btn = (ev == ButtonEvent::Right || ev == ButtonEvent::Down || ev == ButtonEvent::R1 || ev == ButtonEvent::R2);
            if (prev_btn || next_btn) {
                if (tn > 0) {
                    voice_locked_mode_ = false; // Switching unlocks into full list picker cleanly
                    voice_target_idx_ = prev_btn ? ((voice_target_idx_ + tn - 1) % tn) : ((voice_target_idx_ + 1) % tn);
                    constexpr int VIS = 5;
                    if (voice_target_idx_ < voice_target_scroll_) voice_target_scroll_ = voice_target_idx_;
                    if (voice_target_idx_ >= voice_target_scroll_ + VIS) voice_target_scroll_ = voice_target_idx_ - VIS + 1;
                }
                audio_.play(SfxType::NavTick);
                hw_.rumble(HapticPattern::Tick);
                return;
            }
            if (ev == ButtonEvent::A) {
                // Confirm & dispatch directly into locked or actively chosen Antigravity conversation!
                std::string tid = "__new__";
                std::string ttitle = "新建反重力对话";
                if (voice_locked_mode_ && !voice_locked_id_.empty()) {
                    tid = voice_locked_id_;
                    ttitle = voice_locked_title_;
                } else if (tn > 0) {
                    int idx = std::clamp(voice_target_idx_, 0, tn - 1);
                    tid = snap_.agy_targets[idx].id;
                    ttitle = snap_.agy_targets[idx].title;
                }
                voice_locked_id_ = (tid == "__new__") ? "" : tid;
                voice_locked_title_ = ttitle;
                voice_phase_ = VoiceHudPhase::Running;
                voice_phase_time_ = now_s;
                voice_route_ = "Antigravity · 执行中";
                voice_reply_ = "> 已确认指令，正在提交至「" + ttitle + "」并等待实时回复...\n（本窗口将保持开启直到显示完整回复，不会自动关闭）";
                voice_reply_scroll_ = 0;
                audio_.play(SfxType::Confirm);
                hw_.rumble(HapticPattern::Double);
                net_.send_voice_confirm(voice_seq_, voice_text_, tid, ttitle, "agy");
                return;
            }
            if (ev == ButtonEvent::X && voice_has_local_hint_) {
                voice_phase_ = VoiceHudPhase::Running;
                voice_phase_time_ = now_s;
                voice_reply_scroll_ = 0;
                audio_.play(SfxType::Pulse);
                hw_.rumble(HapticPattern::Confirm);
                net_.send_voice_confirm(voice_seq_, voice_text_, "", "", "local");
                return;
            }
            if (ev == ButtonEvent::B || ev == ButtonEvent::Start) {
                voice_phase_ = VoiceHudPhase::Idle;
                audio_.play(SfxType::Cancel);
                hw_.rumble(HapticPattern::Tick);
                return;
            }
            return;
        }
        // Running or Result: STAY OPEN persistently! Only [B] closes; Up/Down/L2/R2 scroll long AI replies!
        if (voice_phase_ == VoiceHudPhase::Running || voice_phase_ == VoiceHudPhase::Result) {
            if (ev == ButtonEvent::Up || ev == ButtonEvent::L2) {
                if (voice_reply_scroll_ > 0) { --voice_reply_scroll_; audio_.play(SfxType::NavTick); }
                return;
            }
            if (ev == ButtonEvent::Down || ev == ButtonEvent::R2) {
                int max_sc = std::max(0, voice_reply_total_lines_ - 9);
                if (voice_reply_scroll_ < max_sc) { ++voice_reply_scroll_; audio_.play(SfxType::NavTick); }
                return;
            }
            if (ev == ButtonEvent::B) {
                voice_phase_ = VoiceHudPhase::Idle;
                audio_.play(SfxType::Cancel);
                hw_.rumble(HapticPattern::Tick);
                return;
            }
            return;
        }
        // Finalizing ASR: only B cancels
        if (ev == ButtonEvent::B) {
            voice_phase_ = VoiceHudPhase::Idle;
            audio_.play(SfxType::Cancel);
            hw_.rumble(HapticPattern::Tick);
            return;
        }
        return;
    }

    if (ev == ButtonEvent::Start) {
        overlay_open_ = !overlay_open_;
        audio_.play(overlay_open_ ? SfxType::Confirm : SfxType::Cancel);
        hw_.rumble(HapticPattern::Tick);
        return;
    }

    if (ev == ButtonEvent::Select) {
        theme_idx_ = (theme_idx_ + 1) % 4;
        audio_.play(SfxType::Pulse);
        hw_.rumble(HapticPattern::Tick);
        hw_.flash_led(THEMES[theme_idx_].accent, 0.25f);
        push_toast(true, std::string("切换视觉主题: ") + THEMES[theme_idx_].name, "全局色调已即时应用", now_s);
        return;
    }

    // START Quick Control Overlay
    if (overlay_open_) {
        constexpr int ITEMS = 8;
        if (ev == ButtonEvent::B) {
            overlay_open_ = false;
            audio_.play(SfxType::Cancel);
            return;
        }
        if (ev == ButtonEvent::Up) {
            overlay_sel_ = (overlay_sel_ + ITEMS - 1) % ITEMS;
            audio_.play(SfxType::NavTick);
            hw_.rumble(HapticPattern::Tick);
            return;
        }
        if (ev == ButtonEvent::Down) {
            overlay_sel_ = (overlay_sel_ + 1) % ITEMS;
            audio_.play(SfxType::NavTick);
            hw_.rumble(HapticPattern::Tick);
            return;
        }
        int delta = (ev == ButtonEvent::Right || ev == ButtonEvent::A) ? 1 : (ev == ButtonEvent::Left ? -1 : 0);
        if (delta != 0) {
            audio_.play(SfxType::Confirm);
            hw_.rumble(HapticPattern::Tick);
            switch (overlay_sel_) {
                case 0: theme_idx_ = (theme_idx_ + 4 + delta) % 4; break;
                case 1: hw_.set_led_mode(static_cast<LedMode>((static_cast<int>(hw_.led_mode()) + 5 + delta) % 5)); break;
                case 2: hw_.set_led_brightness(hw_.led_brightness() + delta * 6); break;
                case 3: hw_.set_haptics_enabled(!hw_.haptics_enabled()); break;
                case 4: audio_.set_volume(audio_.volume() + delta * 10); break;
                case 5:
                    if (ev == ButtonEvent::Left) { pomo_running_ = false; pomo_remaining_ = pomo_total_; }
                    else pomo_running_ = !pomo_running_;
                    break;
                case 6:
                    net_.force_reconnect();
                    push_toast(true, "重新探测无线主机", "正在重新握手 17888 端口", now_s);
                    overlay_open_ = false;
                    break;
                case 7:
                    if (ev == ButtonEvent::A) { save_config(""); quit_ = true; }
                    break;
            }
        }
        return;
    }

    // Full-Screen Conversation Reader Controls (smooth paging, refresh, exit)
    if (chat_open_) {
        constexpr int VIEW_H = 636;
        float max_scroll = std::max(0.0f, static_cast<float>(chat_total_h_ - VIEW_H));
        if (ev == ButtonEvent::B) {
            chat_open_ = false;
            audio_.play(SfxType::Cancel);
            hw_.rumble(HapticPattern::Tick);
            return;
        }
        if (ev == ButtonEvent::L2 || ev == ButtonEvent::L1 || ev == ButtonEvent::Left) {
            chat_target_y_ = std::max(0.0f, chat_target_y_ - 420.0f);
            audio_.play(SfxType::NavTick);
            return;
        }
        if (ev == ButtonEvent::R2 || ev == ButtonEvent::R1 || ev == ButtonEvent::Right) {
            chat_target_y_ = std::min(max_scroll, chat_target_y_ + 420.0f);
            audio_.play(SfxType::NavTick);
            return;
        }
        if (ev == ButtonEvent::Up) {
            chat_target_y_ = std::max(0.0f, chat_target_y_ - 135.0f);
            return;
        }
        if (ev == ButtonEvent::Down) {
            chat_target_y_ = std::min(max_scroll, chat_target_y_ + 135.0f);
            return;
        }
        if (ev == ButtonEvent::X) {
            chat_target_y_ = max_scroll;
            if (!chat_cid_.empty() && snap_.connected) {
                net_.send_conv_fetch(chat_cid_, 36, true);
                chat_last_fetch_ = now_s;
            }
            audio_.play(SfxType::Confirm);
            hw_.rumble(HapticPattern::Tick);
            push_toast(true, "已刷新最新对话", "已滚动至最新消息底部", now_s);
            return;
        }
        if (ev == ButtonEvent::Y) {
            chat_target_y_ = (chat_target_y_ > max_scroll * 0.5f) ? 0.0f : max_scroll;
            audio_.play(SfxType::Pulse);
            hw_.rumble(HapticPattern::Tick);
            return;
        }
        return;
    }

    // Global L1/R1 deck switching
    if (ev == ButtonEvent::L1) { switch_deck(deck_ - 1, now_s); return; }
    if (ev == ButtonEvent::R1) { switch_deck(deck_ + 1, now_s); return; }

    // Global L2/R2 quick controls (on Deck 1, L2/R2 scroll the agent list; elsewhere adjust 22-LED brightness)
    if (deck_ == 1 && !snap_.agents.empty()) {
        int n = static_cast<int>(snap_.agents.size());
        if (ev == ButtonEvent::L2) {
            agent_sel_ = (agent_sel_ + n - 1) % n;
            audio_.play(SfxType::NavTick); hw_.rumble(HapticPattern::Tick);
            return;
        }
        if (ev == ButtonEvent::R2) {
            agent_sel_ = (agent_sel_ + 1) % n;
            audio_.play(SfxType::NavTick); hw_.rumble(HapticPattern::Tick);
            return;
        }
    } else if (!(deck_ == 4 && lab_sub_ == 0)) {
        if (ev == ButtonEvent::L2) {
            hw_.set_led_brightness(hw_.led_brightness() - 6);
            audio_.play(SfxType::NavTick);
            push_toast(true, "22-LED 硬件亮度", std::to_string(hw_.led_brightness()) + " / 60", now_s);
            return;
        }
        if (ev == ButtonEvent::R2) {
            hw_.set_led_brightness(hw_.led_brightness() + 6);
            audio_.play(SfxType::NavTick);
            push_toast(true, "22-LED 硬件亮度", std::to_string(hw_.led_brightness()) + " / 60", now_s);
            return;
        }
    }

    // Per-deck controls
    if (deck_ == 0) {
        // Command Hub
        if (ev == ButtonEvent::Left)  core_vel_y_ -= 2.4f;
        if (ev == ButtonEvent::Right) core_vel_y_ += 2.4f;
        if (ev == ButtonEvent::Up)    core_vel_x_ -= 2.2f;
        if (ev == ButtonEvent::Down)  core_vel_x_ += 2.2f;
        if (ev == ButtonEvent::A) {
            core_waves_.push_back({18.0f, 225.0f, 0.70f, 0.70f, THEMES[theme_idx_].accent});
            core_vel_y_ += 2.8f;
            audio_.play(SfxType::Pulse);
            hw_.rumble(HapticPattern::Confirm);
            hw_.flash_led(THEMES[theme_idx_].accent, 0.25f);
        } else if (ev == ButtonEvent::X) {
            viz_mode_ = (viz_mode_ + 1) % 4;
            static const char* VN[4] = {"星核矩阵", "神经声纹", "星际雷达", "脉冲穹顶"};
            audio_.play(SfxType::DeckWhoosh);
            hw_.rumble(HapticPattern::Tick);
            push_toast(true, std::string("切换视效: ") + VN[viz_mode_], "方向键/摇杆可实时互动旋转", now_s);
        } else if (ev == ButtonEvent::Y) {
            if (snap_.connected) {
                net_.send_action("refresh");
                audio_.play(SfxType::Confirm);
                hw_.rumble(HapticPattern::Confirm);
            } else {
                net_.force_reconnect();
                push_toast(false, "正在重连主机", snap_.host_addr + ":17888", now_s);
            }
        }
    } else if (deck_ == 1) {
        // Agents Radar (supports Left Stick Up/Down, D-Pad Up/Left/Right, and L2/R2 scrolling!)
        int n = static_cast<int>(snap_.agents.size());
        if (n > 0) {
            if (ev == ButtonEvent::Up || ev == ButtonEvent::Left) {
                agent_sel_ = (agent_sel_ + n - 1) % n;
                audio_.play(SfxType::NavTick); hw_.rumble(HapticPattern::Tick);
            } else if (ev == ButtonEvent::Down || ev == ButtonEvent::Right) {
                agent_sel_ = (agent_sel_ + 1) % n;
                audio_.play(SfxType::NavTick); hw_.rumble(HapticPattern::Tick);
            } else if (ev == ButtonEvent::A) {
                // Click / Press [A] to open Full-Screen Conversation Reader (on-demand loaded!)
                const auto& ag = snap_.agents[agent_sel_];
                audio_.play(SfxType::Confirm);
                hw_.rumble(HapticPattern::Confirm);
                open_fullscreen_chat(ag, now_s);
            } else if (ev == ButtonEvent::Y) {
                const auto& ag = snap_.agents[agent_sel_];
                audio_.play(SfxType::Pulse); hw_.rumble(HapticPattern::Tick);
                if (snap_.connected) net_.send_action("ping_agent", ag.name);
                else push_toast(false, "离线模式", "连接主机后可向桌面发送关注脉冲", now_s);
            }
        }
        if (ev == ButtonEvent::X) {
            if (snap_.connected) net_.send_action("refresh");
            else net_.force_reconnect();
            audio_.play(SfxType::Confirm); hw_.rumble(HapticPattern::Tick);
        }
    } else if (deck_ == 2) {
        // Cluster Matrix
        int n = std::max(1, static_cast<int>(snap_.nodes.size()));
        if (ev == ButtonEvent::Left || ev == ButtonEvent::Up) {
            node_sel_ = (node_sel_ + n - 1) % n;
            audio_.play(SfxType::NavTick); hw_.rumble(HapticPattern::Tick);
        } else if (ev == ButtonEvent::Right || ev == ButtonEvent::Down) {
            node_sel_ = (node_sel_ + 1) % n;
            audio_.play(SfxType::NavTick); hw_.rumble(HapticPattern::Tick);
        } else if (ev == ButtonEvent::A) {
            audio_.play(SfxType::Confirm); hw_.rumble(HapticPattern::Confirm);
            if (snap_.connected) net_.send_action("dgx_probe");
            else push_toast(false, "主机未连接", "无法探测远程算力节点", now_s);
        } else if (ev == ButtonEvent::X) {
            std::string g = hw_.cycle_governor();
            local_hw_.governor = g;
            audio_.play(SfxType::Pulse); hw_.rumble(HapticPattern::Double);
            push_toast(true, "掌机调频模式已切换", "A133P Governor → " + g, now_s);
        }
    } else if (deck_ == 3) {
        // Stream Deck 3x3
        int r = macro_sel_ / 3, c = macro_sel_ % 3;
        if (ev == ButtonEvent::Left)  { c = (c + 2) % 3; audio_.play(SfxType::NavTick); hw_.rumble(HapticPattern::Tick); }
        if (ev == ButtonEvent::Right) { c = (c + 1) % 3; audio_.play(SfxType::NavTick); hw_.rumble(HapticPattern::Tick); }
        if (ev == ButtonEvent::Up)    { r = (r + 2) % 3; audio_.play(SfxType::NavTick); hw_.rumble(HapticPattern::Tick); }
        if (ev == ButtonEvent::Down)  { r = (r + 1) % 3; audio_.play(SfxType::NavTick); hw_.rumble(HapticPattern::Tick); }
        macro_sel_ = r * 3 + c;
        if (ev == ButtonEvent::A) {
            trigger_macro(macro_sel_, now_s);
        } else if (ev == ButtonEvent::X) {
            trigger_macro(5, now_s); // Quick LED cycle
        } else if (ev == ButtonEvent::Y) {
            trigger_macro(4, now_s); // Quick Pomodoro toggle
        }
    } else if (deck_ == 4) {
        // Lab & Playground
        if (ev == ButtonEvent::X) {
            lab_sub_ = (lab_sub_ + 1) % 3;
            audio_.play(SfxType::DeckWhoosh);
            hw_.rumble(HapticPattern::Tick);
            return;
        }
        if (lab_sub_ == 0) {
            // Game discrete events handled inside update() via held + edge flags, except B dash / Y nova / A restart
            if (ev == ButtonEvent::A && game_.is_game_over()) {
                game_.reset();
                audio_.play(SfxType::Confirm);
                hw_.rumble(HapticPattern::Confirm);
            } else if (ev == ButtonEvent::B) {
                game_.update(0.0f, 0.0f, 0.0f, 0, false, false, true, hw_, audio_);
            } else if (ev == ButtonEvent::Y) {
                game_.update(0.0f, 0.0f, 0.0f, 0, false, true, false, hw_, audio_);
            }
        } else if (lab_sub_ == 1) {
            // Hardware Studio
            constexpr int ROWS = 5;
            if (ev == ButtonEvent::Up)   { studio_sel_ = (studio_sel_ + ROWS - 1) % ROWS; audio_.play(SfxType::NavTick); hw_.rumble(HapticPattern::Tick); }
            if (ev == ButtonEvent::Down) { studio_sel_ = (studio_sel_ + 1) % ROWS; audio_.play(SfxType::NavTick); hw_.rumble(HapticPattern::Tick); }
            int d = (ev == ButtonEvent::Right) ? 1 : (ev == ButtonEvent::Left ? -1 : 0);
            if (d != 0) {
                audio_.play(SfxType::NavTick);
                if (studio_sel_ == 0) hw_.set_led_mode(static_cast<LedMode>((static_cast<int>(hw_.led_mode()) + 5 + d) % 5));
                else if (studio_sel_ == 1) hw_.set_custom_hue(std::fmod(hw_.custom_hue() + 360.0f + d * 15.0f, 360.0f));
                else if (studio_sel_ == 2) hw_.set_led_brightness(hw_.led_brightness() + d * 5);
                else if (studio_sel_ == 3) hw_.set_motor_voltage_mv(hw_.motor_voltage_mv() + d * 150);
                else if (studio_sel_ == 4) studio_pat_idx_ = (studio_pat_idx_ + 4 + d) % 4;
            }
            if (ev == ButtonEvent::A) {
                static const HapticPattern PATS[4] = {HapticPattern::Tick, HapticPattern::Double, HapticPattern::Alert, HapticPattern::Nova};
                static const char* PNAMES[4] = {"微触清脆点击", "双击确认反馈", "告警三连脉冲", "超频波浪震动秀"};
                hw_.rumble(PATS[studio_pat_idx_]);
                hw_.flash_led(hsv_to_rgb(hw_.custom_hue(), 0.95f, 1.0f), 0.35f);
                audio_.play(studio_pat_idx_ == 3 ? SfxType::Nova : SfxType::Pulse);
                push_toast(true, "硬件脉冲已触发", PNAMES[studio_pat_idx_], now_s);
            }
        } else if (lab_sub_ == 2) {
            // Zen Desk Clock
            if (ev == ButtonEvent::A) {
                pomo_running_ = !pomo_running_;
                if (pomo_remaining_ <= 1.0f) pomo_remaining_ = pomo_total_;
                audio_.play(SfxType::Confirm);
                hw_.rumble(HapticPattern::Double);
            } else if (ev == ButtonEvent::Y) {
                pomo_running_ = false;
                pomo_remaining_ = pomo_total_;
                audio_.play(SfxType::Cancel);
                hw_.rumble(HapticPattern::Tick);
                push_toast(true, "番茄钟已重置", "25:00 准备就绪", now_s);
            }
        }
    }
}

void AetherApp::handle_remote_ctrl(const RemoteCtrlCmd& c, double now_s) {
    if (c.cmd == "DECK") {
        overlay_open_ = false;
        switch_deck(std::atoi(c.arg.c_str()), now_s);
    } else if (c.cmd == "SUB") {
        lab_sub_ = std::clamp(std::atoi(c.arg.c_str()), 0, 2);
    } else if (c.cmd == "THEME") {
        theme_idx_ = std::clamp(std::atoi(c.arg.c_str()), 0, 3);
    } else if (c.cmd == "OVERLAY") {
        overlay_open_ = (std::atoi(c.arg.c_str()) != 0);
    } else if (c.cmd == "VIZ") {
        viz_mode_ = std::clamp(std::atoi(c.arg.c_str()), 0, 3);
    } else if (c.cmd == "MACRO") {
        int idx = std::clamp(std::atoi(c.arg.c_str()), 0, 8);
        macro_sel_ = idx;
        trigger_macro(idx, now_s);
    } else if (c.cmd == "BTN") {
        if (c.arg == "A") on_button(ButtonEvent::A, now_s);
        else if (c.arg == "B") on_button(ButtonEvent::B, now_s);
        else if (c.arg == "X") on_button(ButtonEvent::X, now_s);
        else if (c.arg == "Y") on_button(ButtonEvent::Y, now_s);
        else if (c.arg == "UP") on_button(ButtonEvent::Up, now_s);
        else if (c.arg == "DOWN") on_button(ButtonEvent::Down, now_s);
        else if (c.arg == "LEFT") on_button(ButtonEvent::Left, now_s);
        else if (c.arg == "RIGHT") on_button(ButtonEvent::Right, now_s);
        else if (c.arg == "START") on_button(ButtonEvent::Start, now_s);
        else if (c.arg == "SELECT") on_button(ButtonEvent::Select, now_s);
    } else if (c.cmd == "VOICE_SIM") {
        // Real end-to-end audio simulation from a 16kHz WAV file on device (respects Deck 1 lock vs Hub picker!)
        overlay_open_ = false;
        ++voice_seq_;
        int cur_seq = voice_seq_;
        voice_phase_ = VoiceHudPhase::Listening;
        voice_phase_time_ = now_s;
        voice_ok_ = true;
        voice_has_local_hint_ = false;
        voice_locked_mode_ = false;
        voice_locked_id_.clear();
        voice_locked_title_.clear();
        voice_text_.clear();
        voice_route_.clear();
        voice_reply_.clear();
        if (deck_ == 1 && !snap_.agents.empty() && agent_sel_ < static_cast<int>(snap_.agents.size())) {
            const auto& ag = snap_.agents[agent_sel_];
            if (!ag.full_id.empty()) {
                voice_locked_mode_ = true;
                voice_locked_id_ = ag.full_id;
                voice_locked_title_ = ag.name;
            }
        } else {
            voice_target_idx_ = 0;
            voice_target_scroll_ = 0;
        }
        if (snap_.connected) net_.send_voice_start(cur_seq, 16000);
        voice_.start_wav_sim(c.arg, [this, cur_seq](const int16_t* pcm, size_t count) {
            if (count == 0) return;
            std::string b64 = base64_encode(reinterpret_cast<const uint8_t*>(pcm), count * sizeof(int16_t));
            net_.send_voice_chunk(cur_seq, b64);
        });
    } else if (c.cmd == "VOICE_END") {
        on_voice_hold_end(now_s);
    } else if (c.cmd == "VOICE_CLOSE") {
        voice_.stop();
        voice_phase_ = VoiceHudPhase::Idle;
    } else if (c.cmd == "CHAT_OPEN") {
        if (!snap_.agents.empty()) {
            int idx = std::clamp(agent_sel_, 0, static_cast<int>(snap_.agents.size()) - 1);
            open_fullscreen_chat(snap_.agents[idx], now_s);
        }
    } else if (c.cmd == "CHAT_CLOSE") {
        chat_open_ = false;
    } else if (c.cmd == "QUIT") {
        voice_.stop();
        save_config("");
        quit_ = true;
    }
}

void AetherApp::update(float dt, double now_s, const HeldState& held) {
    // Process remote QA commands
    RemoteCtrlCmd rc;
    while (net_.pop_ctrl_cmd(rc)) {
        handle_remote_ctrl(rc, now_s);
    }

    // Fetch latest network telemetry
    snap_ = net_.snapshot();
    if (snap_.macros.empty()) snap_.macros = default_macros();
    if (agent_sel_ >= static_cast<int>(snap_.agents.size())) agent_sel_ = std::max(0, static_cast<int>(snap_.agents.size()) - 1);
    if (node_sel_ >= static_cast<int>(snap_.nodes.size())) node_sel_ = std::max(0, static_cast<int>(snap_.nodes.size()) - 1);

    // Pop any incoming host toast
    ToastMessage tm;
    if (net_.pop_toast(tm)) {
        tm.born_time = now_s;
        toast_ = std::move(tm);
        has_toast_ = true;
        audio_.play(toast_.ok ? SfxType::Chime : SfxType::Alert);
        hw_.rumble(toast_.ok ? HapticPattern::Double : HapticPattern::Alert);
    }

    // Detect fleet transition to waiting/done/error
    if (snap_.fleet_state != prev_fleet_state_) {
        if (snap_.fleet_state == "waiting") {
            audio_.play(SfxType::Alert);
            hw_.rumble(HapticPattern::Alert);
            push_toast(true, "AI 智能体等待确认", "请查看智能体雷达页面", now_s);
        }
        prev_fleet_state_ = snap_.fleet_state;
    }

    // Poll local handheld sensors every 1.2s + Fn switch every frame
    bool fn_now = hw_.poll_fn_switch();
    local_hw_.fn_switch = fn_now;
    if (fn_now != prev_fn_switch_) {
        prev_fn_switch_ = fn_now;
        hw_.set_stealth(fn_now);
        audio_.set_muted(fn_now);
        push_toast(true, fn_now ? "物理 Fn 隐身静默已开启" : "物理 Fn 隐身静默已关闭",
                   fn_now ? "22-LED 熄灭 · 音效与震动静音" : "氛围灯与音效已恢复", now_s);
    }
    if (now_s - last_sensor_poll_ >= 1.2) {
        last_sensor_poll_ = now_s;
        hw_.poll_sensors(local_hw_);
    }

    // Record sparkline history every 0.8s
    if (now_s - last_history_sample_ >= 0.8) {
        last_history_sample_ = now_s;
        float g = snap_.connected ? static_cast<float>(snap_.host.gpu_util) : (18.0f + 8.0f * std::sin(now_s * 0.6));
        float c = snap_.connected ? static_cast<float>(snap_.host.cpu_pct) : (12.0f + 5.0f * std::cos(now_s * 0.45));
        gpu_hist_.push_back(g);
        cpu_hist_.push_back(c);
        if (gpu_hist_.size() > 48) gpu_hist_.erase(gpu_hist_.begin());
        if (cpu_hist_.size() > 48) cpu_hist_.erase(cpu_hist_.begin());
    }

    // Pomodoro countdown
    if (pomo_running_) {
        pomo_remaining_ -= dt;
        if (pomo_remaining_ <= 0.0f) {
            pomo_remaining_ = 0.0f;
            pomo_running_ = false;
            audio_.play(SfxType::Chime);
            hw_.rumble(HapticPattern::Nova);
            hw_.flash_led({74, 222, 128, 255}, 0.8f);
            push_toast(true, "番茄专注时间达成！", "起身活动一下吧 · 按 A 可重新开启", now_s);
        }
    }

    // Spring animations
    float decay = std::exp(-14.0f * dt);
    deck_anim_x_ *= decay;
    if (std::fabs(deck_anim_x_) < 0.5f) deck_anim_x_ = 0.0f;

    float target_pill = static_cast<float>(deck_);
    tab_pill_x_ += (target_pill - tab_pill_x_) * std::min(1.0f, dt * 16.0f);

    for (int i = 0; i < 9; ++i) {
        if (macro_press_[i] > 0.0f) macro_press_[i] = std::max(0.0f, macro_press_[i] - dt * 5.0f);
    }

    // Starfield drift
    for (auto& s : stars_) {
        s.x -= s.speed * dt;
        if (s.x < 0.0f) s.x += 1.0f;
    }

    // 3D Neural Core physics (continuous stick/dpad interaction on Deck 0)
    if (deck_ == 0 && !overlay_open_) {
        float ix = held.stick_x + (held.right ? 1.0f : 0.0f) - (held.left ? 1.0f : 0.0f);
        float iy = held.stick_y + (held.down ? 1.0f : 0.0f) - (held.up ? 1.0f : 0.0f);
        core_vel_y_ += ix * 5.0f * dt;
        core_vel_x_ += iy * 4.5f * dt;
    }
    float base_spin = 0.35f + (snap_.activity / 100.0f) * 0.9f;
    core_vel_y_ += (base_spin - core_vel_y_) * std::min(1.0f, dt * 1.8f);
    core_vel_x_ *= std::exp(-2.6f * dt);
    core_rot_y_ += core_vel_y_ * dt;
    core_rot_x_ += core_vel_x_ * dt;

    for (auto& w : core_waves_) {
        w.life -= dt;
        float u = 1.0f - (w.life / w.max_life);
        w.r = 18.0f + (w.max_r - 18.0f) * u;
    }
    core_waves_.erase(std::remove_if(core_waves_.begin(), core_waves_.end(),
                                     [](const CoreWave& w) { return w.life <= 0.0f; }),
                      core_waves_.end());

    // Pop on-demand conversation detail replies (zero redundant layout unless content changed!)
    ConvDetailEvent cde;
    while (net_.pop_conv_detail(cde)) {
        if (!cde.full) {
            if (cde.cid == preview_req_cid_) {
                bool changed = (preview_loaded_cid_ != cde.cid) || (preview_msgs_.size() != cde.messages.size()) ||
                               (!cde.messages.empty() && !preview_msgs_.empty() && preview_msgs_.back().text != cde.messages.back().text);
                preview_loaded_cid_ = cde.cid;
                if (changed) {
                    preview_msgs_ = std::move(cde.messages);
                    rebuild_preview_layout();
                }
            }
        } else if (chat_open_ && cde.cid == chat_cid_) {
            chat_loading_ = false;
            bool was_empty = chat_msgs_.empty();
            bool changed = was_empty || (chat_msgs_.size() != cde.messages.size()) ||
                           (!cde.messages.empty() && !chat_msgs_.empty() && chat_msgs_.back().text != cde.messages.back().text);
            if (changed) {
                chat_msgs_ = std::move(cde.messages);
                rebuild_full_chat_layout(was_empty);
            }
        }
    }

    // Strict On-Demand Fetching:
    //  1) Only fetch 6-turn preview when actively viewing Deck 1 (debounced 120ms so rapid scrolling is 0-lag!)
    if (!chat_open_ && deck_ == 1 && snap_.connected && !snap_.agents.empty()) {
        const auto& ag = snap_.agents[agent_sel_];
        if (!ag.full_id.empty()) {
            if (ag.full_id != preview_req_cid_) {
                preview_req_cid_ = ag.full_id;
                preview_select_time_ = now_s;
                preview_last_fetch_ = 0.0;
                if (preview_loaded_cid_ != ag.full_id) {
                    preview_msgs_.clear();
                    preview_blocks_.clear();
                }
            }
            bool need_init = (preview_loaded_cid_ != ag.full_id) && ((now_s - preview_select_time_) >= 0.12);
            double refresh_iv = (ag.state == "working") ? 2.5 : 10.0;
            bool need_refresh = (preview_loaded_cid_ == ag.full_id) && ((now_s - preview_last_fetch_) >= refresh_iv);
            if ((need_init || need_refresh) && (now_s - preview_last_fetch_) >= 0.4) {
                preview_last_fetch_ = now_s;
                net_.send_conv_fetch(ag.full_id, 6, false);
            }
        }
    }
    //  2) Full-Screen Conversation Reader: smooth 60fps analog scrolling ALWAYS works (even offline / non-AGY!)
    if (chat_open_) {
        if (snap_.connected && !chat_cid_.empty()) {
            for (const auto& ag : snap_.agents) {
                if (ag.full_id == chat_cid_) {
                    chat_state_ = ag.state;
                    chat_steps_ = ag.steps;
                    break;
                }
            }
            double poll_iv = (chat_state_ == "working") ? 2.2 : 9.0;
            if ((now_s - chat_last_fetch_) >= poll_iv) {
                chat_last_fetch_ = now_s;
                net_.send_conv_fetch(chat_cid_, 36, true);
            }
        }
        // Silky 60fps proportional analog stick scrolling (works with Left OR Right stick, smooth response curve!)
        if (!overlay_open_ && voice_phase_ == VoiceHudPhase::Idle) {
            constexpr int VIEW_H = 636;
            float max_scroll = std::max(0.0f, static_cast<float>(chat_total_h_ - VIEW_H));
            float sy = held.stick_y;
            if (std::fabs(sy) > 0.12f) {
                float mag = (std::fabs(sy) - 0.12f) / 0.88f;
                float speed = (sy >= 0.0f ? 1.0f : -1.0f) * std::pow(mag, 1.35f) * 1050.0f;
                chat_target_y_ = std::clamp(chat_target_y_ + speed * dt, 0.0f, max_scroll);
            }
            chat_scroll_y_ += (chat_target_y_ - chat_scroll_y_) * std::min(1.0f, dt * 18.0f);
            if (std::fabs(chat_target_y_ - chat_scroll_y_) < 0.35f) chat_scroll_y_ = chat_target_y_;
        }
    }

    // Pop incoming streaming voice ASR & dispatch events
    if (!snap_.agy_targets.empty() && voice_target_idx_ >= static_cast<int>(snap_.agy_targets.size())) {
        voice_target_idx_ = 0;
    }
    VoiceNetEvent ve;
    while (net_.pop_voice_event(ve)) {
        if (ve.seq != 0 && ve.seq != voice_seq_) continue;
        if (ve.kind == VoiceNetEvent::Partial) {
            if (!ve.text.empty()) voice_text_ = ve.text;
        } else if (ve.kind == VoiceNetEvent::Status) {
            if (!ve.text.empty()) voice_text_ = ve.text;
            if (ve.phase == "confirm") {
                voice_phase_ = VoiceHudPhase::Confirm;
                voice_phase_time_ = now_s;
                voice_has_local_hint_ = (ve.route == "local_hint");
                audio_.play(SfxType::Pulse);
                hw_.rumble(HapticPattern::Tick);
            } else if (ve.phase == "running") {
                voice_phase_ = VoiceHudPhase::Running;
                if (!ve.route.empty()) voice_route_ = ve.route;
                if (!ve.reply.empty()) voice_reply_ = ve.reply;
            } else if (ve.phase == "thinking") {
                voice_phase_ = VoiceHudPhase::Finalizing;
                voice_phase_time_ = now_s;
            }
        } else if (ve.kind == VoiceNetEvent::Result) {
            voice_phase_ = VoiceHudPhase::Result;
            voice_phase_time_ = now_s;
            voice_ok_ = ve.ok;
            if (!ve.text.empty()) voice_text_ = ve.text;
            voice_route_ = ve.route.empty() ? "Antigravity" : ve.route;
            voice_reply_ = ve.reply;
            voice_reply_scroll_ = 0;
            if (!ve.target_id.empty()) {
                voice_locked_id_ = ve.target_id;
                if (!ve.target_title.empty()) voice_locked_title_ = ve.target_title;
            }

            audio_.play(ve.ok ? SfxType::Chime : SfxType::Alert);
            hw_.rumble(ve.ok ? HapticPattern::Double : HapticPattern::Alert);
            hw_.flash_led(ve.ok ? THEMES[theme_idx_].ok : THEMES[theme_idx_].danger, 0.35f);
            add_cmd_history("语音:" + utf8_trunc(voice_text_, 14), ve.ok);

            // Apply optional handheld UI/hardware action if user chose local shortcut
            if (ve.set_deck >= 0 && ve.set_deck <= 4) switch_deck(ve.set_deck, now_s);
            if (ve.set_sub >= 0 && ve.set_sub <= 2) lab_sub_ = ve.set_sub;
            if (ve.set_theme >= 0 && ve.set_theme <= 3) theme_idx_ = ve.set_theme;
            if (ve.set_led >= 0 && ve.set_led <= 4) hw_.set_led_mode(static_cast<LedMode>(ve.set_led));
        }
    }

    // Update 60fps voiceprint visuals & smooth HUD spring (NEVER auto-closes Result/Running!)
    voice_.step_visuals(dt, voice_vis_);
    float hud_target = (voice_phase_ != VoiceHudPhase::Idle) ? 1.0f : 0.0f;
    voice_hud_anim_ += (hud_target - voice_hud_anim_) * std::min(1.0f, dt * 16.0f);

    // Mini-game continuous update when active on Deck 4 Sub 0 (auto-pauses cleanly while Voice HUD is active!)
    if (deck_ == 4 && lab_sub_ == 0 && !overlay_open_ && voice_phase_ == VoiceHudPhase::Idle) {
        int rot = (held.right || held.r2 ? 1 : 0) - (held.left ? 1 : 0);
        float sx = held.stick_x;
        float sy = held.stick_y;
        // Also allow 8-way D-pad direct aiming when up/down pressed!
        if (std::fabs(sx) < 0.25f && std::fabs(sy) < 0.25f && (held.up || held.down)) {
            sx = (held.right ? 1.0f : 0.0f) - (held.left ? 1.0f : 0.0f);
            sy = (held.down ? 1.0f : 0.0f) - (held.up ? 1.0f : 0.0f);
            rot = 0;
        }
        game_.update(dt, sx, sy, rot, held.a, false, false, hw_, audio_);
    }

    // Update physical 22-LED RGB controller (audio-reactive voiceprint mode while talking/running!)
    if (voice_phase_ == VoiceHudPhase::Listening || voice_phase_ == VoiceHudPhase::Finalizing || voice_phase_ == VoiceHudPhase::Running) {
        hw_.update_leds_voice(now_s, voice_vis_.bands, voice_vis_.level, voice_phase_ != VoiceHudPhase::Listening);
    } else {
        hw_.update_leds(now_s, snap_.fleet_state, snap_.activity, THEMES[theme_idx_].accent);
    }

    // Update QA status string
    net_.set_status_summary(status_summary());
}

std::string AetherApp::status_summary() const {
    char buf[256];
    std::snprintf(buf, sizeof(buf),
                  "DECK=%d SUB=%d THEME=%s CONN=%d HOST=%s GPU=%d%% AGENTS=%zu NODES=%zu BAT=%d%% LED=%d",
                  deck_, lab_sub_, THEMES[theme_idx_].id, snap_.connected ? 1 : 0,
                  snap_.host.ip.c_str(), snap_.host.gpu_util,
                  snap_.agents.size(), snap_.nodes.size(),
                  local_hw_.battery_pct, static_cast<int>(hw_.led_mode()));
    return buf;
}

void AetherApp::render(double now_s) {
    const Theme& th = THEMES[theme_idx_];
    gfx_.draw_backdrop(th, now_s);

    // Subtle background starfield
    for (const auto& s : stars_) {
        uint8_t a = static_cast<uint8_t>((th.light ? 55 : 95) * s.z);
        gfx_.fill_circle(s.x * SCREEN_W, 60.0f + s.y * (SCREEN_H - 115.0f), 1.0f + s.z * 1.1f,
                         {th.text_dim.r, th.text_dim.g, th.text_dim.b, a});
    }

    if (chat_open_) {
        // Full-Screen Conversation Reader: skips occluded deck background for maximum 60fps efficiency!
        render_fullscreen_chat(th, now_s);
        if (overlay_open_) render_overlay(th, now_s);
        if (voice_hud_anim_ > 0.02f) render_voice_hud(th, now_s);
        if (has_toast_) render_toast(th, now_s);
        return;
    }

    int ox = static_cast<int>(std::round(deck_anim_x_));
    switch (deck_) {
        case 0: render_deck_hub(th, ox, now_s); break;
        case 1: render_deck_agents(th, ox, now_s); break;
        case 2: render_deck_cluster(th, ox, now_s); break;
        case 3: render_deck_macros(th, ox, now_s); break;
        case 4: render_deck_lab(th, ox, now_s); break;
    }

    render_header(th, now_s);
    render_footer(th);
    if (overlay_open_) render_overlay(th, now_s);
    if (voice_hud_anim_ > 0.02f) render_voice_hud(th, now_s);
    if (has_toast_) render_toast(th, now_s);
}

void AetherApp::render_header(const Theme& th, double now_s) {
    // Sleek frosted top bar
    SDL_Color bar_bg = th.light ? SDL_Color{248, 250, 254, 240} : SDL_Color{9, 14, 26, 232};
    SDL_SetRenderDrawColor(gfx_.renderer(), bar_bg.r, bar_bg.g, bar_bg.b, bar_bg.a);
    SDL_Rect top{0, 0, SCREEN_W, 56};
    SDL_RenderFillRect(gfx_.renderer(), &top);
    SDL_SetRenderDrawColor(gfx_.renderer(), th.border.r, th.border.g, th.border.b, 140);
    SDL_RenderDrawLine(gfx_.renderer(), 0, 56, SCREEN_W, 56);

    // Left brand + live connection status
    gfx_.fill_circle(28.0f, 28.0f, 9.0f, th.accent);
    gfx_.fill_circle(28.0f, 28.0f, 4.0f, bar_bg);
    gfx_.draw_text("AETHER", 46, 12, 18, FontRole::Display, th.text);
    SDL_Color conn_c = snap_.connected ? th.ok : th.warn;
    float blink = 0.55f + 0.45f * std::sin(now_s * 4.0);
    gfx_.fill_circle(49.0f, 42.0f, 3.5f, {conn_c.r, conn_c.g, conn_c.b, static_cast<uint8_t>(blink * 255)});
    gfx_.draw_text(snap_.connected ? ("直连 " + snap_.host.ip) : "独立模式", 58, 34, 12, FontRole::Body, th.text_dim);

    // Center animated 5-deck pill switcher
    constexpr int TAB_W = 86;
    constexpr int TAB_GAP = 6;
    constexpr int BAR_W = 5 * TAB_W + 4 * TAB_GAP + 10;
    constexpr int BAR_X = (SCREEN_W - BAR_W) / 2 + 12;
    SDL_Color rail_bg = th.light ? SDL_Color{226, 234, 246, 245} : SDL_Color{17, 26, 44, 245};
    gfx_.fill_rounded_rect(BAR_X, 9, BAR_W, 38, 19, rail_bg);

    int pill_x = BAR_X + 5 + static_cast<int>(std::round(tab_pill_x_ * (TAB_W + TAB_GAP)));
    gfx_.fill_rounded_rect(pill_x, 13, TAB_W, 30, 15, th.accent);

    for (int i = 0; i < 5; ++i) {
        int tx = BAR_X + 5 + i * (TAB_W + TAB_GAP) + TAB_W / 2;
        SDL_Color tc = (i == deck_)
            ? (th.light ? SDL_Color{255, 255, 255, 255} : SDL_Color{7, 12, 22, 255})
            : th.text_dim;
        gfx_.draw_text(DECK_NAMES[i], tx, 18, 15, FontRole::Display, tc, Align::Center);
    }

    // Right status: Stealth / Pomodoro / Battery / Clock
    int rx = SCREEN_W - 18;
    std::string clk = current_hhmmss(false);
    gfx_.draw_text(clk, rx, 16, 19, FontRole::Display, th.text, Align::Right);
    rx -= 68;

    // Battery pill
    char bbuf[16];
    std::snprintf(bbuf, sizeof(bbuf), "%d%%", local_hw_.battery_pct);
    SDL_Color bat_c = (local_hw_.battery_pct < 20) ? th.danger : ((local_hw_.battery_status == "Charging") ? th.ok : th.text_dim);
    gfx_.draw_text(bbuf, rx, 19, 14, FontRole::Display, bat_c, Align::Right);
    // Mini battery icon
    int bx = rx - 62;
    gfx_.stroke_rounded_rect(bx, 20, 24, 14, 3, bat_c, 1);
    int fill_w = std::max(2, (local_hw_.battery_pct * 18) / 100);
    gfx_.fill_rounded_rect(bx + 3, 23, fill_w, 8, 2, bat_c);
    rx -= 76;

    if (pomo_running_) {
        int m = static_cast<int>(pomo_remaining_) / 60;
        int s = static_cast<int>(pomo_remaining_) % 60;
        char pbuf[24];
        std::snprintf(pbuf, sizeof(pbuf), "%02d:%02d", m, s);
        int pw = 0;
        gfx_.draw_pill_badge(rx - 68, 15, pbuf, 12, {th.danger.r, th.danger.g, th.danger.b, 42}, th.danger, &pw);
        rx -= (pw + 8);
    }
    if (hw_.stealth()) {
        gfx_.draw_pill_badge(rx - 64, 15, "FN静默", 12, {th.warn.r, th.warn.g, th.warn.b, 42}, th.warn);
    }
}

void AetherApp::render_footer(const Theme& th) {
    SDL_Color bar_bg = th.light ? SDL_Color{244, 247, 252, 242} : SDL_Color{8, 13, 24, 236};
    SDL_SetRenderDrawColor(gfx_.renderer(), bar_bg.r, bar_bg.g, bar_bg.b, bar_bg.a);
    SDL_Rect bot{0, 720, SCREEN_W, 48};
    SDL_RenderFillRect(gfx_.renderer(), &bot);
    SDL_SetRenderDrawColor(gfx_.renderer(), th.border.r, th.border.g, th.border.b, 140);
    SDL_RenderDrawLine(gfx_.renderer(), 0, 720, SCREEN_W, 720);

    int x = 22;
    int y = 732;
    int adv = 0;
    gfx_.draw_key_hint(x, y, "L1/R1", "切甲板", th, &adv); x += adv;
    if (deck_ == 0) {
        gfx_.draw_key_hint(x, y, "摇杆", "旋转星核", th, &adv); x += adv;
        gfx_.draw_key_hint(x, y, "A", "脉冲共振", th, &adv); x += adv;
        gfx_.draw_key_hint(x, y, "X", "切换视效", th, &adv); x += adv;
        gfx_.draw_key_hint(x, y, "Y", "刷新集群", th, &adv); x += adv;
    } else if (deck_ == 1) {
        gfx_.draw_key_hint(x, y, "摇杆", "选对话", th, &adv); x += adv;
        gfx_.draw_key_hint(x, y, "A", "全屏阅读", th, &adv); x += adv;
        gfx_.draw_key_hint(x, y, "Y", "桌面提醒", th, &adv); x += adv;
        gfx_.draw_key_hint(x, y, "X", "刷新", th, &adv); x += adv;
    } else if (deck_ == 2) {
        gfx_.draw_key_hint(x, y, "方向", "切换节点", th, &adv); x += adv;
        gfx_.draw_key_hint(x, y, "A", "探测算力", th, &adv); x += adv;
        gfx_.draw_key_hint(x, y, "X", "掌机调频", th, &adv); x += adv;
    } else if (deck_ == 3) {
        gfx_.draw_key_hint(x, y, "方向", "选宏按键", th, &adv); x += adv;
        gfx_.draw_key_hint(x, y, "A", "执行指令", th, &adv); x += adv;
        gfx_.draw_key_hint(x, y, "X", "换灯效", th, &adv); x += adv;
        gfx_.draw_key_hint(x, y, "Y", "番茄钟", th, &adv); x += adv;
    } else {
        gfx_.draw_key_hint(x, y, "X", "切实验室模式", th, &adv); x += adv;
        if (lab_sub_ == 0) {
            gfx_.draw_key_hint(x, y, "A", "激光", th, &adv); x += adv;
            gfx_.draw_key_hint(x, y, "B", "180°闪避", th, &adv); x += adv;
            gfx_.draw_key_hint(x, y, "Y", "EMP核爆", th, &adv); x += adv;
        } else if (lab_sub_ == 1) {
            gfx_.draw_key_hint(x, y, "方向", "实时调参", th, &adv); x += adv;
            gfx_.draw_key_hint(x, y, "A", "触发震动灯秀", th, &adv); x += adv;
        } else {
            gfx_.draw_key_hint(x, y, "A", "番茄钟启停", th, &adv); x += adv;
            gfx_.draw_key_hint(x, y, "Y", "重置25m", th, &adv); x += adv;
        }
    }

    // Right fixed shortcuts (with prominent Push-To-Talk D-Pad Down voice badge!)
    int rx = SCREEN_W - 22;
    int w_start = 94, w_sel = 80, w_ptt = 128;
    gfx_.draw_key_hint(rx - w_start, y, "START", "菜单", th);
    gfx_.draw_key_hint(rx - w_start - w_sel - 6, y, "SEL", "主题", th);
    gfx_.draw_key_hint(rx - w_start - w_sel - w_ptt - 12, y, "按住↓", "语音任务", th);
}

void AetherApp::render_neural_core(const Theme& th, int x, int y, int w, int h, double now_s) {
    gfx_.draw_card(x, y, w, h, 18, th, false);

    float cx = x + w * 0.5f;
    float cy = y + h * 0.48f;
    SDL_Color st_col = state_color(snap_.fleet_state, th);

    // Corner HUD tactical brackets
    SDL_SetRenderDrawColor(gfx_.renderer(), th.accent.r, th.accent.g, th.accent.b, 150);
    int b = 18;
    int x0 = x + 16, y0 = y + 16, x1 = x + w - 16, y1 = y + h - 16;
    SDL_RenderDrawLine(gfx_.renderer(), x0, y0, x0 + b, y0); SDL_RenderDrawLine(gfx_.renderer(), x0, y0, x0, y0 + b);
    SDL_RenderDrawLine(gfx_.renderer(), x1, y0, x1 - b, y0); SDL_RenderDrawLine(gfx_.renderer(), x1, y0, x1, y0 + b);
    SDL_RenderDrawLine(gfx_.renderer(), x0, y1, x0 + b, y1); SDL_RenderDrawLine(gfx_.renderer(), x0, y1, x0, y1 - b);
    SDL_RenderDrawLine(gfx_.renderer(), x1, y1, x1 - b, y1); SDL_RenderDrawLine(gfx_.renderer(), x1, y1, x1, y1 - b);

    // Top overlay pills inside core viewport
    static const char* VIZ_LABELS[4] = {"星核矩阵 · 3D CORE", "神经声纹 · WAVE", "星际雷达 · RADAR", "脉冲穹顶 · RINGS"};
    gfx_.draw_text(VIZ_LABELS[viz_mode_], x + 28, y + 24, 15, FontRole::Display, th.accent);

    int pw = 0;
    std::string st_txt = "舰队状态 · " + state_zh(snap_.fleet_state);
    gfx_.draw_pill_badge(x + w - 182, y + 20, st_txt, 13, {st_col.r, st_col.g, st_col.b, 38}, st_col, &pw);

    // Expanding interactive shockwaves
    for (const auto& cw : core_waves_) {
        float a = std::clamp(cw.life / cw.max_life, 0.0f, 1.0f);
        SDL_Color rc = cw.col;
        rc.a = static_cast<uint8_t>(a * 210);
        gfx_.stroke_circle(cx, cy, cw.r, 3.0f, rc);
    }

    if (viz_mode_ == 0) {
        // 3D Geodesic Icosahedron Neural Core + Tilted Orbital Rings
        if (!th.light) {
            gfx_.draw_glow(cx, cy, 170.0f, st_col, 48);
            gfx_.draw_glow(cx, cy, 96.0f, th.accent, 60);
        }

        // Outer reference rings
        gfx_.stroke_circle(cx, cy, 178.0f, 1.4f, {th.border.r, th.border.g, th.border.b, 85});
        gfx_.draw_arc(cx, cy, 194.0f, 2.5f, static_cast<float>(now_s * 24.0), 110.0f, th.accent);
        gfx_.draw_arc(cx, cy, 194.0f, 2.5f, static_cast<float>(now_s * 24.0 + 180.0), 80.0f, th.accent2);

        float cos_y = std::cos(core_rot_y_), sin_y = std::sin(core_rot_y_);
        float cos_x = std::cos(core_rot_x_), sin_x = std::sin(core_rot_x_);
        float scale = 128.0f + std::sin(now_s * 2.2) * 5.0f;

        struct Proj { float sx, sy, z; };
        Proj proj[12];
        for (int i = 0; i < 12; ++i) {
            float vx = ICO_VERTS[i].x, vy = ICO_VERTS[i].y, vz = ICO_VERTS[i].z;
            float rx = vx * cos_y + vz * sin_y;
            float rz = -vx * sin_y + vz * cos_y;
            float ry = vy * cos_x - rz * sin_x;
            float fz = vy * sin_x + rz * cos_x;
            float persp = 3.2f / (3.2f - fz);
            proj[i] = {cx + rx * scale * persp, cy + ry * scale * persp, fz};
        }

        // Draw edges with depth-modulated brightness
        for (int e = 0; e < 30; ++e) {
            const auto& a = proj[ICO_EDGES[e][0]];
            const auto& b2 = proj[ICO_EDGES[e][1]];
            float depth = std::clamp((a.z + b2.z) * 0.5f * 0.5f + 0.55f, 0.18f, 1.0f);
            SDL_Color ec = lerp_color(th.accent2, th.accent, depth);
            ec.a = static_cast<uint8_t>(depth * (th.light ? 220 : 235));
            gfx_.draw_thick_line(a.sx, a.sy, b2.sx, b2.sy, 1.3f + depth * 1.4f, ec);
        }

        // Glowing vertices
        for (int i = 0; i < 12; ++i) {
            float depth = std::clamp(proj[i].z * 0.5f + 0.55f, 0.25f, 1.0f);
            float vr = 2.5f + depth * 3.8f;
            SDL_Color vc = (i % 3 == 0) ? st_col : th.text;
            vc.a = static_cast<uint8_t>(depth * 255);
            gfx_.fill_circle(proj[i].sx, proj[i].sy, vr, vc);
        }

        // Inner breathing energy kernel
        float kr = 24.0f + (snap_.activity / 100.0f) * 14.0f + std::sin(now_s * 4.2) * 3.0f;
        gfx_.fill_circle(cx, cy, kr, {st_col.r, st_col.g, st_col.b, 55});
        gfx_.stroke_circle(cx, cy, kr, 2.2f, st_col);
        gfx_.fill_circle(cx, cy, 6.0f, th.text);
    } else if (viz_mode_ == 1) {
        // Harmonic Neural Spectrum Bars
        if (!th.light) gfx_.draw_glow(cx, cy, 180.0f, th.accent, 42);
        constexpr int BARS = 32;
        int total_w = 420;
        int start_x = static_cast<int>(cx) - total_w / 2;
        float energy = 0.35f + (snap_.activity / 100.0f) * 0.65f;
        for (int i = 0; i < BARS; ++i) {
            float u = static_cast<float>(i) / static_cast<float>(BARS - 1);
            float bell = std::sin(u * kPi);
            float wave = 0.5f + 0.5f * std::sin(now_s * 5.2 + i * 0.45 + core_rot_y_ * 2.0);
            float wave2 = 0.5f + 0.5f * std::cos(now_s * 3.1 - i * 0.3 + core_rot_x_ * 2.0);
            int bh = std::max(14, static_cast<int>((wave * 0.65f + wave2 * 0.35f) * bell * 230.0f * energy));
            SDL_Color bc = lerp_color(th.accent2, th.accent, u);
            int bx = start_x + i * (total_w / BARS);
            gfx_.fill_rounded_rect(bx, static_cast<int>(cy) - bh / 2, 8, bh, 4, bc);
        }
    } else if (viz_mode_ == 2) {
        // Tactical Starfield Radar Sweep
        gfx_.stroke_circle(cx, cy, 60.0f, 1.5f, {th.border.r, th.border.g, th.border.b, 120});
        gfx_.stroke_circle(cx, cy, 120.0f, 1.5f, {th.border.r, th.border.g, th.border.b, 110});
        gfx_.stroke_circle(cx, cy, 180.0f, 2.0f, {th.accent.r, th.accent.g, th.accent.b, 160});
        gfx_.draw_thick_line(cx - 185, cy, cx + 185, cy, 1.0f, {th.border.r, th.border.g, th.border.b, 90});
        gfx_.draw_thick_line(cx, cy - 185, cx, cy + 185, 1.0f, {th.border.r, th.border.g, th.border.b, 90});

        float sweep = static_cast<float>(std::fmod(now_s * 1.45 + core_rot_y_, kPi * 2.0));
        for (int t = 0; t < 16; ++t) {
            float a = sweep - t * 0.045f;
            SDL_Color sc = th.accent;
            sc.a = static_cast<uint8_t>((16 - t) * 11);
            gfx_.draw_thick_line(cx, cy, cx + std::cos(a) * 180.0f, cy + std::sin(a) * 180.0f, 2.2f, sc);
        }
        // Plot real agents & nodes as radar blips!
        int cnt = std::max(1, static_cast<int>(snap_.agents.size()));
        for (int i = 0; i < cnt; ++i) {
            float a = i * (2.0f * kPi / cnt) + 0.4f;
            float r = 75.0f + (i % 3) * 38.0f;
            SDL_Color bc = (i < static_cast<int>(snap_.agents.size())) ? state_color(snap_.agents[i].state, th) : th.accent;
            if (!th.light) gfx_.draw_glow(cx + std::cos(a) * r, cy + std::sin(a) * r, 24.0f, bc, 80);
            gfx_.fill_circle(cx + std::cos(a) * r, cy + std::sin(a) * r, 6.0f, bc);
        }
    } else {
        // Concentric Pulse Dome
        for (int i = 0; i < 6; ++i) {
            float phase = std::fmod(static_cast<float>(now_s * 0.65) + i / 6.0f, 1.0f);
            float r = 24.0f + phase * 175.0f;
            SDL_Color rc = lerp_color(th.accent, th.accent2, phase);
            rc.a = static_cast<uint8_t>((1.0f - phase) * 220);
            gfx_.draw_arc(cx, cy, r, 3.5f, static_cast<float>(core_rot_y_ * 55.0 + i * 40.0), 260.0f, rc);
        }
        gfx_.fill_circle(cx, cy, 26.0f, st_col);
        gfx_.fill_circle(cx, cy, 12.0f, th.panel);
    }

    // Center-bottom Neural Activity Readout + Mini Cluster Strip
    char act_buf[32];
    std::snprintf(act_buf, sizeof(act_buf), "神经算力活跃度 %d%%", snap_.activity);
    gfx_.draw_text(act_buf, static_cast<int>(cx), y + h - 102, 16, FontRole::Display, th.text, Align::Center);

    // Bottom 3 mini telemetry chips inside hero card
    int chip_w = (w - 56) / 3;
    int chip_y = y + h - 68;
    SDL_Color chip_bg = th.light ? SDL_Color{236, 241, 249, 245} : SDL_Color{10, 17, 30, 220};

    // Chip 1: PC GPU
    gfx_.fill_rounded_rect(x + 18, chip_y, chip_w, 48, 10, chip_bg);
    std::string gpu_lbl = (snap_.connected && !snap_.host.gpu_name.empty())
        ? utf8_trunc(snap_.host.gpu_name, 16)
        : "主机 GPU";
    gfx_.draw_text(gpu_lbl, x + 28, chip_y + 6, 11, FontRole::Body, th.text_muted, Align::Left, chip_w - 16);
    char c1[48];
    if (snap_.connected) std::snprintf(c1, sizeof(c1), "%d%% · %d°C · %.0fW", snap_.host.gpu_util, snap_.host.gpu_temp, snap_.host.gpu_power_w);
    else std::snprintf(c1, sizeof(c1), "等待局域网握手");
    gfx_.draw_text(c1, x + 28, chip_y + 23, 13, FontRole::Display, snap_.connected ? th.accent : th.warn, Align::Left, chip_w - 16);

    // Chip 2: Primary Compute Node (prefers DGX/Spark, otherwise first online Tailscale node)
    int c2x = x + 28 + chip_w;
    gfx_.fill_rounded_rect(c2x, chip_y, chip_w, 48, 10, chip_bg);
    const NodeInfo* primary_nd = nullptr;
    for (const auto& nd : snap_.nodes) {
        if (nd.name.find("spark") != std::string::npos || nd.role.find("Spark") != std::string::npos) {
            primary_nd = &nd;
            break;
        }
    }
    if (!primary_nd && !snap_.nodes.empty()) primary_nd = &snap_.nodes[0];
    std::string nd_lbl = primary_nd ? utf8_trunc(primary_nd->name, 14) : "算力节点";
    gfx_.draw_text(nd_lbl, c2x + 10, chip_y + 6, 11, FontRole::Body, th.text_muted, Align::Left, chip_w - 16);
    std::string sp_txt = "未发现节点";
    SDL_Color sp_col = th.text_dim;
    if (primary_nd) {
        if (primary_nd->online) {
            char sb[48];
            std::snprintf(sb, sizeof(sb), "在线 %.1fms", primary_nd->rtt_ms > 0 ? primary_nd->rtt_ms : 1.0f);
            sp_txt = sb;
            sp_col = th.ok;
        } else {
            sp_txt = "离线";
        }
    }
    gfx_.draw_text(sp_txt, c2x + 10, chip_y + 23, 13, FontRole::Display, sp_col, Align::Left, chip_w - 16);

    // Chip 3: Brick Local
    int c3x = x + 38 + chip_w * 2;
    gfx_.fill_rounded_rect(c3x, chip_y, chip_w, 48, 10, chip_bg);
    gfx_.draw_text("BRICK 掌机本机", c3x + 10, chip_y + 6, 11, FontRole::Body, th.text_muted);
    char c3[48];
    std::snprintf(c3, sizeof(c3), "%.0f°C · %dMHz", local_hw_.temp_cpu, local_hw_.cpu_mhz);
    gfx_.draw_text(c3, c3x + 10, chip_y + 23, 13, FontRole::Display, th.accent2, Align::Left, chip_w - 16);
}

void AetherApp::render_deck_hub(const Theme& th, int ox, double now_s) {
    // Left Hero 3D Neural Core
    render_neural_core(th, 22 + ox, 70, 548, 636, now_s);

    // Right Column (x: 586..1002, w=416)
    int rx = 586 + ox;
    int rw = 416;

    // Card A: Dual Telemetry Gauges + Sparkline
    gfx_.draw_card(rx, 70, rw, 198, 16, th, false);
    gfx_.draw_text("主机实时算力遥测", rx + 18, 82, 15, FontRole::Display, th.text);
    gfx_.draw_text(snap_.connected ? snap_.host.gpu_name : "等待主机连接",
                   rx + rw - 18, 84, 12, FontRole::Body, th.accent, Align::Right, 190);

    char gbuf[16], cbuf[16];
    std::snprintf(gbuf, sizeof(gbuf), "%d%%", snap_.host.gpu_util);
    std::snprintf(cbuf, sizeof(cbuf), "%d%%", snap_.host.cpu_pct);
    gfx_.draw_gauge(rx + 68, 168, 42.0f, snap_.host.gpu_util / 100.0f, th.accent, th, gbuf, "GPU");
    gfx_.draw_gauge(rx + 168, 168, 42.0f, snap_.host.cpu_pct / 100.0f, th.accent2, th, cbuf, "CPU");
    gfx_.draw_sparkline(rx + 228, 118, 170, 92, gpu_hist_, th.accent, cpu_hist_, th.accent2, th);

    char membuf[96];
    std::snprintf(membuf, sizeof(membuf), "显存 %d/%d MB   ·   内存 %.1f/%.0f GB   ·   %d°C",
                  snap_.host.vram_used_mb, snap_.host.vram_total_mb,
                  snap_.host.ram_used_gb, snap_.host.ram_total_gb, snap_.host.gpu_temp);
    gfx_.draw_text(membuf, rx + 18, 240, 12, FontRole::Body, th.text_dim, Align::Left, rw - 36);

    // Card B: Active AI Agents Queue
    gfx_.draw_card(rx, 282, rw, 250, 16, th, false);
    gfx_.draw_text("活跃智能体编队", rx + 18, 294, 15, FontRole::Display, th.text);
    char acnt[32];
    std::snprintf(acnt, sizeof(acnt), "%zu 个会话", snap_.agents.size());
    gfx_.draw_text(acnt, rx + rw - 18, 296, 12, FontRole::Body, th.text_dim, Align::Right);

    if (snap_.agents.empty()) {
        gfx_.draw_text("暂无在线 AI 会话", rx + rw / 2, 385, 16, FontRole::Body, th.text_muted, Align::Center);
        gfx_.draw_text("启动 PC 端守护进程即可实时追踪", rx + rw / 2, 412, 13, FontRole::Body, th.text_muted, Align::Center);
    } else {
        int show = std::min(4, static_cast<int>(snap_.agents.size()));
        for (int i = 0; i < show; ++i) {
            const auto& ag = snap_.agents[i];
            int iy = 328 + i * 48;
            SDL_Color row_bg = th.light ? SDL_Color{240, 245, 252, 230} : SDL_Color{10, 16, 30, 195};
            gfx_.fill_rounded_rect(rx + 14, iy, rw - 28, 42, 10, row_bg);
            SDL_Color sc = state_color(ag.state, th);
            gfx_.fill_circle(rx + 28.0f, iy + 21.0f, 5.0f, sc);
            gfx_.draw_text(ag.name, rx + 42, iy + 6, 14, FontRole::Body, th.text, Align::Left, 242);
            gfx_.draw_text(ag.source + " · " + ag.detail, rx + 42, iy + 24, 11, FontRole::Body, th.text_muted, Align::Left, 242);
            gfx_.draw_pill_badge(rx + rw - 92, iy + 9, state_zh(ag.state), 11, {sc.r, sc.g, sc.b, 36}, sc);
        }
    }

    // Card C: Hardware & Quick Status Chips (2x2)
    gfx_.draw_card(rx, 546, rw, 160, 16, th, false);
    gfx_.draw_text("硬件与环境联动", rx + 18, 558, 15, FontRole::Display, th.text);
    int cw = (rw - 40) / 2;
    SDL_Color sub_bg = th.light ? SDL_Color{238, 243, 251, 240} : SDL_Color{11, 18, 32, 210};

    // 1. LED Mode
    gfx_.fill_rounded_rect(rx + 14, 588, cw, 48, 10, sub_bg);
    gfx_.draw_text("22-LED 氛围灯", rx + 24, 594, 11, FontRole::Body, th.text_muted);
    gfx_.draw_text(TrimuiHardware::led_mode_name(hw_.led_mode()), rx + 24, 611, 13, FontRole::Display, th.accent, Align::Left, cw - 16);

    // 2. Pomodoro
    gfx_.fill_rounded_rect(rx + 26 + cw, 588, cw, 48, 10, sub_bg);
    gfx_.draw_text("番茄专注钟", rx + 36 + cw, 594, 11, FontRole::Body, th.text_muted);
    char pm[32];
    std::snprintf(pm, sizeof(pm), "%s %02d:%02d", pomo_running_ ? "运行" : "待机",
                  static_cast<int>(pomo_remaining_) / 60, static_cast<int>(pomo_remaining_) % 60);
    gfx_.draw_text(pm, rx + 36 + cw, 611, 13, FontRole::Display, pomo_running_ ? th.danger : th.text_dim);

    // 3. Host Audio
    gfx_.fill_rounded_rect(rx + 14, 646, cw, 48, 10, sub_bg);
    gfx_.draw_text("主机音频状态", rx + 24, 652, 11, FontRole::Body, th.text_muted);
    gfx_.draw_text(snap_.host.muted ? "已静音 (MUTED)" : "正常输出", rx + 24, 669, 13, FontRole::Display,
                   snap_.host.muted ? th.warn : th.ok);

    // 4. Haptics & Theme
    gfx_.fill_rounded_rect(rx + 26 + cw, 646, cw, 48, 10, sub_bg);
    gfx_.draw_text("当前视觉主题", rx + 36 + cw, 652, 11, FontRole::Body, th.text_muted);
    gfx_.draw_text(th.name, rx + 36 + cw, 669, 13, FontRole::Display, th.accent2);
}

void AetherApp::render_deck_agents(const Theme& th, int ox, double now_s) {
    int lx = 22 + ox, lw = 430;
    int rx = 468 + ox, rw = 534;

    // Left: Scrollable Agent Roster List (supports 20+ recent conversations!)
    gfx_.draw_card(lx, 70, lw, 636, 16, th, false);
    gfx_.draw_text("AI 智能体雷达列表", lx + 20, 84, 17, FontRole::Display, th.text);
    char cnt_buf[32];
    int total_ag = static_cast<int>(snap_.agents.size());
    std::snprintf(cnt_buf, sizeof(cnt_buf), "%d / %d", total_ag > 0 ? (agent_sel_ + 1) : 0, total_ag);
    gfx_.draw_text(cnt_buf, lx + lw - 20, 87, 13, FontRole::Display, th.accent, Align::Right);

    if (snap_.agents.empty()) {
        gfx_.draw_text("正在监听 Antigravity / Codex / vLLM...", lx + lw / 2, 340, 15, FontRole::Body, th.text_dim, Align::Center);
    } else {
        constexpr int VIS_ROWS = 7;
        if (agent_sel_ < agent_scroll_) agent_scroll_ = agent_sel_;
        if (agent_sel_ >= agent_scroll_ + VIS_ROWS) agent_scroll_ = agent_sel_ - VIS_ROWS + 1;
        int max_scroll = std::max(0, total_ag - VIS_ROWS);
        if (agent_scroll_ > max_scroll) agent_scroll_ = max_scroll;

        int show = std::min(VIS_ROWS, total_ag - agent_scroll_);
        for (int vi = 0; vi < show; ++vi) {
            int i = agent_scroll_ + vi;
            const auto& ag = snap_.agents[i];
            int iy = 122 + vi * 80;
            bool sel = (i == agent_sel_);
            SDL_Color sc = state_color(ag.state, th);
            SDL_Color bg = sel ? th.panel_hi : (th.light ? SDL_Color{240, 245, 252, 230} : SDL_Color{11, 18, 32, 200});
            gfx_.fill_rounded_rect(lx + 14, iy, lw - 34, 70, 12, bg);
            if (sel) {
                gfx_.stroke_rounded_rect(lx + 14, iy, lw - 34, 70, 12, th.accent, 2);
                gfx_.fill_rounded_rect(lx + 16, iy + 14, 4, 42, 2, th.accent);
            }
            float pulse = (ag.state == "working") ? (0.5f + 0.5f * std::sin(now_s * 6.0)) : 1.0f;
            gfx_.fill_circle(lx + 34.0f, iy + 26.0f, 5.5f, {sc.r, sc.g, sc.b, static_cast<uint8_t>(pulse * 255)});
            std::string title = (ag.id == pinned_agent_id_ ? "★ " : "") + ag.name;
            gfx_.draw_text(title, lx + 48, iy + 12, 15, FontRole::Body, th.text, Align::Left, 264);
            gfx_.draw_text(ag.source + " · " + ag.model + " · " + format_elapsed(ag.elapsed_s),
                           lx + 48, iy + 40, 12, FontRole::Body, th.text_muted, Align::Left, 264);
            gfx_.draw_pill_badge(lx + lw - 100, iy + 14, state_zh(ag.state), 11, {sc.r, sc.g, sc.b, 38}, sc);
        }

        // Sleek vertical scrollbar thumb when > 7 conversations
        if (total_ag > VIS_ROWS) {
            int track_x = lx + lw - 12, track_y = 124, track_h = 554;
            gfx_.fill_rounded_rect(track_x, track_y, 5, track_h, 2, {th.border.r, th.border.g, th.border.b, 75});
            int thumb_h = std::max(36, (track_h * VIS_ROWS) / total_ag);
            int thumb_y = track_y + ((track_h - thumb_h) * agent_scroll_) / std::max(1, max_scroll);
            gfx_.fill_rounded_rect(track_x, thumb_y, 5, thumb_h, 2, th.accent);
        }
    }

    // Right: Detailed Telemetry & Live Log Console
    gfx_.draw_card(rx, 70, rw, 636, 16, th, false);
    if (snap_.agents.empty()) {
        gfx_.draw_text("暂无选中的智能体", rx + rw / 2, 360, 18, FontRole::Display, th.text_muted, Align::Center);
        return;
    }
    const auto& ag = snap_.agents[agent_sel_];
    SDL_Color sc = state_color(ag.state, th);

    gfx_.draw_pill_badge(rx + 22, 88, ag.source, 12, {th.accent.r, th.accent.g, th.accent.b, 40}, th.accent);
    gfx_.draw_pill_badge(rx + 122, 88, state_zh(ag.state), 12, {sc.r, sc.g, sc.b, 40}, sc);
    if (!ag.full_id.empty()) {
        gfx_.draw_pill_badge(rx + 216, 88, "按住[↓]语音直发此对话", 12, {th.ok.r, th.ok.g, th.ok.b, 38}, th.ok);
    }

    gfx_.draw_text(ag.name, rx + 22, 124, 21, FontRole::Display, th.text, Align::Left, rw - 44);
    gfx_.draw_text("模型引擎: " + ag.model + "   ·   会话ID: " + ag.id, rx + 22, 158, 13, FontRole::Body, th.text_dim, Align::Left, rw - 44);

    // 3 metric mini-boxes
    int mbw = (rw - 64) / 3;
    SDL_Color mbg = th.light ? SDL_Color{238, 243, 251, 240} : SDL_Color{10, 16, 30, 220};
    gfx_.fill_rounded_rect(rx + 22, 190, mbw, 64, 12, mbg);
    gfx_.draw_text("累计步数", rx + 34, 198, 12, FontRole::Body, th.text_muted);
    gfx_.draw_text(std::to_string(ag.steps), rx + 34, 218, 22, FontRole::Display, th.accent);

    gfx_.fill_rounded_rect(rx + 32 + mbw, 190, mbw, 64, 12, mbg);
    gfx_.draw_text("最近活跃", rx + 44 + mbw, 198, 12, FontRole::Body, th.text_muted);
    gfx_.draw_text(format_elapsed(ag.elapsed_s), rx + 44 + mbw, 220, 18, FontRole::Display, th.text);

    gfx_.fill_rounded_rect(rx + 42 + mbw * 2, 190, mbw, 64, 12, mbg);
    gfx_.draw_text("执行状态", rx + 54 + mbw * 2, 198, 12, FontRole::Body, th.text_muted);
    gfx_.draw_text(state_zh(ag.state), rx + 54 + mbw * 2, 220, 18, FontRole::Display, sc);

    // Live Recent Dialogue History (on-demand loaded & pre-laid-out for locked 60fps!)
    gfx_.draw_text(!ag.full_id.empty() ? "最近对话预览（按 [A] 全屏展开完整对话）" : "实时执行轨迹与产物日志",
                   rx + 22, 272, 14, FontRole::Display, th.text_dim);
    SDL_Color term_bg = th.light ? SDL_Color{242, 246, 252, 255} : SDL_Color{7, 11, 22, 245};
    gfx_.fill_rounded_rect(rx + 20, 300, rw - 40, 314, 12, term_bg);
    gfx_.stroke_rounded_rect(rx + 20, 300, rw - 40, 314, 12, th.border, 1);

    if (!ag.full_id.empty() && preview_loaded_cid_ == ag.full_id && !preview_blocks_.empty()) {
        int my = 312;
        int max_y = 604;
        for (const auto& b : preview_blocks_) {
            if (my + b.height > max_y) break;
            SDL_Color badge_c = b.is_user ? th.accent : th.ok;
            SDL_Color row_bg = b.is_user
                ? (th.light ? SDL_Color{228, 240, 255, 220} : SDL_Color{16, 30, 52, 200})
                : (th.light ? SDL_Color{232, 248, 242, 220} : SDL_Color{12, 24, 34, 190});
            gfx_.fill_rounded_rect(rx + 30, my, rw - 60, b.height, 9, row_bg);
            gfx_.fill_rounded_rect(rx + 36, my + 7, 30, 20, 6, {badge_c.r, badge_c.g, badge_c.b, 48});
            gfx_.draw_text(b.is_user ? "我" : "AI", rx + 51, my + 9, 12, FontRole::Display, badge_c, Align::Center);
            for (size_t li = 0; li < b.lines.size(); ++li) {
                gfx_.draw_text(b.lines[li], rx + 74, my + 7 + static_cast<int>(li) * 21, 13, FontRole::Body,
                               b.is_user ? th.text : th.text_dim);
            }
            my += b.height + 7;
        }
    } else if (!ag.full_id.empty() && preview_loaded_cid_ != ag.full_id) {
        gfx_.draw_text("按需加载对话预览中...", rx + rw / 2, 440, 15, FontRole::Body, th.text_muted, Align::Center);
    } else if (ag.logs.empty()) {
        gfx_.draw_text("> 等待新事件写入...", rx + 36, 322, 14, FontRole::Body, th.text_muted);
    } else {
        int ly = 318;
        for (size_t i = 0; i < ag.logs.size() && i < 8; ++i) {
            gfx_.fill_circle(rx + 36.0f, ly + 10.0f, 3.0f, i == 0 ? th.accent : th.text_muted);
            gfx_.draw_text(ag.logs[i], rx + 48, ly, 14, FontRole::Body, i == 0 ? th.text : th.text_dim, Align::Left, rw - 82);
            ly += 34;
        }
    }

    // Action Bar
    gfx_.fill_rounded_rect(rx + 20, 630, rw - 40, 56, 12, mbg);
    gfx_.draw_text(!ag.full_id.empty()
                   ? "[A] 全屏查看完整对话   ·   [按住 ↓] 语音直发   ·   [X] 刷新"
                   : "[A] 全屏查看日志   ·   [Y] 桌面提醒   ·   [X] 刷新",
                   rx + rw / 2, 649, 14, FontRole::Display, th.accent, Align::Center);
}

void AetherApp::render_deck_cluster(const Theme& th, int ox, double now_s) {
    (void)now_s;
    // Top Left: Host PC Card
    int lx = 22 + ox, cw = 482;
    int rx = 520 + ox;
    gfx_.draw_card(lx, 70, cw, 286, 16, th, false);
    gfx_.draw_text("主机工作站 · " + snap_.host.name, lx + 20, 84, 16, FontRole::Display, th.text, Align::Left, 330);
    gfx_.draw_pill_badge(lx + cw - 126, 82, snap_.connected ? "局域网直连" : "未连接", 11,
                         snap_.connected ? SDL_Color{th.ok.r, th.ok.g, th.ok.b, 38} : SDL_Color{th.warn.r, th.warn.g, th.warn.b, 38},
                         snap_.connected ? th.ok : th.warn);

    // GPU + VRAM bar
    char b1[96];
    std::snprintf(b1, sizeof(b1), "%s   %d%% · %d°C · %.1fW",
                  snap_.host.gpu_name.c_str(), snap_.host.gpu_util, snap_.host.gpu_temp, snap_.host.gpu_power_w);
    gfx_.draw_text(b1, lx + 20, 120, 14, FontRole::Display, th.accent, Align::Left, cw - 40);
    float vram_frac = (snap_.host.vram_total_mb > 0) ? (static_cast<float>(snap_.host.vram_used_mb) / snap_.host.vram_total_mb) : 0.0f;
    gfx_.draw_progress_bar(lx + 20, 146, cw - 40, 10, vram_frac, th.accent, th);
    std::snprintf(b1, sizeof(b1), "显存 VRAM: %d / %d MB (%.0f%%)", snap_.host.vram_used_mb, snap_.host.vram_total_mb, vram_frac * 100.0f);
    gfx_.draw_text(b1, lx + 20, 162, 12, FontRole::Body, th.text_dim);

    // CPU + RAM bar
    float ram_frac = (snap_.host.ram_total_gb > 0.1f) ? (snap_.host.ram_used_gb / snap_.host.ram_total_gb) : 0.0f;
    std::snprintf(b1, sizeof(b1), "CPU 负载 %d%%   ·   系统内存 %.1f / %.1f GB",
                  snap_.host.cpu_pct, snap_.host.ram_used_gb, snap_.host.ram_total_gb);
    gfx_.draw_text(b1, lx + 20, 192, 13, FontRole::Body, th.text);
    gfx_.draw_progress_bar(lx + 20, 214, cw - 40, 10, ram_frac, th.accent2, th);

    // Sparkline
    gfx_.draw_sparkline(lx + 20, 240, cw - 40, 98, gpu_hist_, th.accent, cpu_hist_, th.accent2, th);

    // Top Right: TRIMUI Brick Local Hardware Card
    gfx_.draw_card(rx, 70, cw, 286, 16, th, false);
    gfx_.draw_text("TRIMUI BRICK 本机硬件", rx + 20, 84, 16, FontRole::Display, th.text);
    gfx_.draw_pill_badge(rx + cw - 122, 82, "A133P 64-bit", 11, {th.accent2.r, th.accent2.g, th.accent2.b, 38}, th.accent2);

    char lbuf[96];
    std::snprintf(lbuf, sizeof(lbuf), "主频 %d MHz  ·  调频策略: %s", local_hw_.cpu_mhz, local_hw_.governor.c_str());
    gfx_.draw_text(lbuf, rx + 20, 120, 14, FontRole::Display, th.accent2);
    gfx_.draw_progress_bar(rx + 20, 146, cw - 40, 10, std::clamp(local_hw_.cpu_mhz / 2000.0f, 0.0f, 1.0f), th.accent2, th);

    // 4 Thermal sensors grid
    SDL_Color sbg = th.light ? SDL_Color{238, 243, 251, 240} : SDL_Color{11, 18, 32, 220};
    const char* TNAMES[4] = {"CPU 温度", "GPU 温度", "DDR 温度", "电池温度"};
    float TVALS[4] = {local_hw_.temp_cpu, local_hw_.temp_gpu, local_hw_.temp_ddr, local_hw_.temp_bat};
    int tw = (cw - 64) / 4;
    for (int i = 0; i < 4; ++i) {
        int tx = rx + 20 + i * (tw + 8);
        gfx_.fill_rounded_rect(tx, 174, tw, 72, 10, sbg);
        gfx_.draw_text(TNAMES[i], tx + tw / 2, 183, 11, FontRole::Body, th.text_muted, Align::Center);
        std::snprintf(lbuf, sizeof(lbuf), "%.1f°C", TVALS[i]);
        SDL_Color tc = (TVALS[i] > 65.0f) ? th.danger : ((TVALS[i] > 50.0f) ? th.warn : th.ok);
        gfx_.draw_text(lbuf, tx + tw / 2, 206, 17, FontRole::Display, tc, Align::Center);
    }

    // Bottom info rows on Brick card
    std::snprintf(lbuf, sizeof(lbuf), "电池 %d%% (%.2fV · %s)   ·   内置存储余量 %.2f GB",
                  local_hw_.battery_pct, local_hw_.battery_v,
                  local_hw_.battery_status == "Charging" ? "充电中" : "供电中",
                  local_hw_.udisk_free_mb / 1024.0f);
    gfx_.draw_text(lbuf, rx + 20, 266, 13, FontRole::Body, th.text);
    std::snprintf(lbuf, sizeof(lbuf), "局域网 Wi-Fi IP: %s   ·   [X] 切换 CPU 性能模式", local_hw_.wifi_ip.c_str());
    gfx_.draw_text(lbuf, rx + 20, 296, 13, FontRole::Body, th.text_dim);

    // Bottom Cluster Matrix Card (Full width)
    gfx_.draw_card(lx, 372, 980, 334, 16, th, false);
    gfx_.draw_text("算力节点与 Tailscale 组网矩阵", lx + 20, 386, 17, FontRole::Display, th.text);
    gfx_.draw_text("[方向键] 选节点  ·  [A] 实时测延迟与 vLLM 推理服务", lx + 960, 389, 13, FontRole::Body, th.text_dim, Align::Right);

    if (snap_.nodes.empty()) {
        gfx_.draw_text("正在等待主机推送集群节点列表...", lx + 490, 530, 16, FontRole::Body, th.text_muted, Align::Center);
    } else {
        int cols = 2;
        int nw = (980 - 60) / cols;
        int nh = 116;
        int show = std::min(4, static_cast<int>(snap_.nodes.size()));
        for (int i = 0; i < show; ++i) {
            const auto& nd = snap_.nodes[i];
            int r = i / cols, c = i % cols;
            int nx = lx + 20 + c * (nw + 20);
            int ny = 426 + r * (nh + 16);
            bool sel = (i == node_sel_);
            SDL_Color nbg = sel ? th.panel_hi : sbg;
            gfx_.fill_rounded_rect(nx, ny, nw, nh, 14, nbg);
            gfx_.stroke_rounded_rect(nx, ny, nw, nh, 14, sel ? th.accent : th.border, sel ? 2 : 1);

            SDL_Color oc = nd.online ? th.ok : th.text_muted;
            gfx_.fill_circle(nx + 24.0f, ny + 28.0f, 6.0f, oc);
            gfx_.draw_text(nd.name, nx + 40, ny + 16, 17, FontRole::Display, th.text, Align::Left, 270);

            char rtt_s[32];
            if (nd.online && nd.rtt_ms >= 0.0f) std::snprintf(rtt_s, sizeof(rtt_s), "%.1f ms", nd.rtt_ms);
            else if (nd.online) std::snprintf(rtt_s, sizeof(rtt_s), "在线");
            else std::snprintf(rtt_s, sizeof(rtt_s), "离线");
            gfx_.draw_pill_badge(nx + nw - 94, ny + 14, rtt_s, 12, {oc.r, oc.g, oc.b, 38}, oc);

            gfx_.draw_text(nd.role + "   ·   " + nd.ip, nx + 24, ny + 52, 13, FontRole::Body, th.text_dim, Align::Left, nw - 44);
            gfx_.draw_text(nd.extra, nx + 24, ny + 80, 14, FontRole::Display, nd.online ? th.accent : th.text_muted, Align::Left, nw - 44);
        }
    }
}

void AetherApp::render_deck_macros(const Theme& th, int ox, double now_s) {
    (void)now_s;
    int gx = 22 + ox;
    int tile_w = 224, tile_h = 200, gap = 14;

    for (int i = 0; i < 9 && i < static_cast<int>(snap_.macros.size()); ++i) {
        const auto& m = snap_.macros[i];
        int r = i / 3, c = i % 3;
        int press_px = static_cast<int>(macro_press_[i] * 5.0f);
        int tx = gx + c * (tile_w + gap) + press_px;
        int ty = 70 + r * (tile_h + gap) + press_px;
        int tw = tile_w - press_px * 2;
        int thh = tile_h - press_px * 2;
        bool sel = (i == macro_sel_);
        SDL_Color ac = hex_to_color(m.accent_hex);

        gfx_.draw_card(tx, ty, tw, thh, 16, th, sel, ac);
        // Top glowing accent strip
        gfx_.fill_rounded_rect(tx + 18, ty + 12, tw - 36, 4, 2, sel ? ac : SDL_Color{ac.r, ac.g, ac.b, 130});

        if (sel && !th.light) {
            gfx_.draw_glow(tx + tw * 0.5f, ty + 76.0f, 64.0f, ac, 42);
        }

        bool alt = (m.id == "toggle_mute" && snap_.host.muted);
        gfx_.draw_macro_icon(m.id, tx + tw * 0.5f, ty + 74.0f, 54.0f, ac, alt);

        gfx_.draw_text(m.title, tx + tw / 2, ty + 122, 17, FontRole::Display, th.text, Align::Center, tw - 20);
        gfx_.draw_text(m.sub, tx + tw / 2, ty + 150, 11, FontRole::Body, th.text_muted, Align::Center);

        // Dynamic live badge on stateful pads
        if (m.id == "pomodoro_toggle" && pomo_running_) {
            char pb[24];
            std::snprintf(pb, sizeof(pb), "%02d:%02d", static_cast<int>(pomo_remaining_) / 60, static_cast<int>(pomo_remaining_) % 60);
            gfx_.draw_pill_badge(tx + tw - 76, ty + 24, pb, 11, {th.danger.r, th.danger.g, th.danger.b, 48}, th.danger);
        } else if (m.id == "toggle_mute" && snap_.host.muted) {
            gfx_.draw_pill_badge(tx + tw - 72, ty + 24, "已静音", 11, {th.warn.r, th.warn.g, th.warn.b, 48}, th.warn);
        }
    }

    // Right Feedback & Command History Rail
    int rx = gx + 3 * tile_w + 2 * gap + 16;
    int rw = SCREEN_W - 22 - (rx - ox);
    gfx_.draw_card(rx, 70, rw, 636, 16, th, false);

    const auto& sel_m = snap_.macros[macro_sel_ % snap_.macros.size()];
    SDL_Color ac = hex_to_color(sel_m.accent_hex);
    gfx_.draw_text("指令甲板详情", rx + 18, 86, 15, FontRole::Display, th.text_dim);
    gfx_.fill_rounded_rect(rx + 18, 116, rw - 36, 134, 14,
                           th.light ? SDL_Color{238, 243, 251, 245} : SDL_Color{10, 17, 30, 225});
    gfx_.stroke_rounded_rect(rx + 18, 116, rw - 36, 134, 14, ac, 2);
    gfx_.draw_macro_icon(sel_m.id, rx + 52.0f, 156.0f, 36.0f, ac, sel_m.id == "toggle_mute" && snap_.host.muted);
    gfx_.draw_text(sel_m.title, rx + 84, 136, 18, FontRole::Display, th.text, Align::Left, rw - 114);
    gfx_.draw_text(sel_m.sub, rx + 84, 164, 12, FontRole::Body, ac);

    bool is_local = (sel_m.id == "pomodoro_toggle" || sel_m.id == "led_cycle" ||
                     sel_m.id == "haptic_test" || sel_m.id == "clear_alerts");
    gfx_.draw_pill_badge(rx + 30, 204, is_local ? "掌机本地硬件执行" : "无线下发至 PC 执行",
                         12, {ac.r, ac.g, ac.b, 38}, ac);

    // Command Execution Log
    gfx_.draw_text("最近执行记录", rx + 18, 272, 15, FontRole::Display, th.text);
    if (cmd_history_.empty()) {
        gfx_.draw_text("按下 [A] 键触发任意指令", rx + rw / 2, 340, 13, FontRole::Body, th.text_muted, Align::Center);
    } else {
        int hy = 306;
        for (const auto& item : cmd_history_) {
            gfx_.fill_circle(rx + 26.0f, hy + 10.0f, 4.0f, item.ok ? th.ok : th.danger);
            gfx_.draw_text(item.title, rx + 38, hy, 13, FontRole::Body, th.text, Align::Left, rw - 54);
            gfx_.draw_text(item.time_str, rx + 38, hy + 18, 11, FontRole::Body, th.text_muted);
            hy += 46;
        }
    }

    // Bottom Pomodoro mini gauge
    gfx_.fill_rounded_rect(rx + 18, 608, rw - 36, 80, 12,
                           th.light ? SDL_Color{238, 243, 251, 245} : SDL_Color{10, 17, 30, 225});
    gfx_.draw_text("番茄专注倒计时", rx + 30, 618, 12, FontRole::Body, th.text_muted);
    char pbuf[32];
    std::snprintf(pbuf, sizeof(pbuf), "%02d:%02d",
                  static_cast<int>(pomo_remaining_) / 60, static_cast<int>(pomo_remaining_) % 60);
    gfx_.draw_text(pbuf, rx + 30, 638, 26, FontRole::Display, pomo_running_ ? th.danger : th.text);
    gfx_.draw_progress_bar(rx + 126, 652, rw - 160, 10, 1.0f - (pomo_remaining_ / pomo_total_), th.danger, th);
}

void AetherApp::render_lab_hw_studio(const Theme& th, int x, int y, int w, int h, double now_s) {
    (void)now_s;
    gfx_.draw_card(x, y, w, h, 18, th, false);

    // Left Half: Live Interactive TRIMUI Brick 5-Zone Hardware Diagram
    int dcx = x + 235, dcy = y + h / 2 + 10;
    SDL_Color zones[5];
    hw_.get_zone_preview(zones);

    gfx_.draw_text("TRIMUI BRICK 22-LED 实时灯效映射", x + 26, y + 20, 16, FontRole::Display, th.accent);

    // Ambient glow behind handheld silhouette
    if (!th.light) {
        gfx_.draw_glow(dcx, dcy - 140, 90.0f, zones[0], 75);
        gfx_.draw_glow(dcx - 105, dcy - 60, 75.0f, zones[1], 65);
        gfx_.draw_glow(dcx + 105, dcy - 60, 75.0f, zones[1], 65);
        gfx_.draw_glow(dcx, dcy + 145, 90.0f, zones[4], 65);
    }

    // Handheld body outline
    int bw = 200, bh = 310;
    gfx_.fill_rounded_rect(dcx - bw / 2, dcy - bh / 2, bw, bh, 22,
                           th.light ? SDL_Color{224, 232, 244, 255} : SDL_Color{20, 28, 46, 255});
    gfx_.stroke_rounded_rect(dcx - bw / 2, dcy - bh / 2, bw, bh, 22, th.border, 2);

    // Screen inside silhouette
    gfx_.fill_rounded_rect(dcx - 80, dcy - 125, 160, 120, 8, th.bg_top);
    gfx_.stroke_rounded_rect(dcx - 80, dcy - 125, 160, 120, 8, th.accent, 1);
    gfx_.draw_text("AETHER", dcx, dcy - 76, 18, FontRole::Display, th.accent, Align::Center);

    // 5 Glowing Physical LED Zones!
    // Zone 0: Top M Lightbar
    gfx_.fill_rounded_rect(dcx - 66, dcy - bh / 2 - 8, 132, 10, 5, zones[0]);
    gfx_.draw_text("顶部灯带 M", dcx, dcy - bh / 2 - 28, 12, FontRole::Body, th.text_dim, Align::Center);

    // Zone 1: L/R Shoulder LEDs
    gfx_.fill_rounded_rect(dcx - bw / 2 - 9, dcy - 105, 10, 56, 5, zones[1]);
    gfx_.fill_rounded_rect(dcx + bw / 2 - 1, dcy - 105, 10, 56, 5, zones[1]);
    gfx_.draw_text("肩键 LR", dcx - bw / 2 - 18, dcy - 86, 12, FontRole::Body, th.text_dim, Align::Right);

    // Zone 2 & 3: F1 / F2 Front glowing buttons
    gfx_.fill_circle(dcx - 24.0f, dcy + 108.0f, 10.0f, zones[2]);
    gfx_.fill_circle(dcx + 24.0f, dcy + 108.0f, 10.0f, zones[3]);
    gfx_.draw_text("F1 / F2 灯珠", dcx, dcy + 124, 11, FontRole::Body, th.text_dim, Align::Center);

    // Zone 4: Rear LED strip
    gfx_.fill_rounded_rect(dcx - 58, dcy + bh / 2 + 12, 116, 10, 5, zones[4]);
    gfx_.draw_text("背部氛围灯条 REAR", dcx, dcy + bh / 2 + 28, 12, FontRole::Body, th.text_dim, Align::Center);

    // D-pad & ABXY decorative dots
    gfx_.fill_rounded_rect(dcx - 62, dcy + 26, 36, 12, 4, th.border);
    gfx_.fill_rounded_rect(dcx - 50, dcy + 14, 12, 36, 4, th.border);
    gfx_.fill_circle(dcx + 48.0f, dcy + 18.0f, 7.0f, th.border);
    gfx_.fill_circle(dcx + 48.0f, dcy + 46.0f, 7.0f, th.border);
    gfx_.fill_circle(dcx + 34.0f, dcy + 32.0f, 7.0f, th.border);
    gfx_.fill_circle(dcx + 62.0f, dcy + 32.0f, 7.0f, th.border);

    // Right Half: Interactive Sliders & Controls
    int px = x + 468, pw = w - 494;
    gfx_.draw_text("物理硬件控制台 (实时直写 SysFS)", px, y + 20, 16, FontRole::Display, th.text);

    static const char* PATS[4] = {"微触清脆点击", "双击确认反馈", "告警三连脉冲", "超频波浪震动秀"};
    const char* LABELS[5] = {"1. 22-LED 灯效模式", "2. 自定义色相 HUE", "3. 硬件亮度 MAX_SCALE", "4. 震动马达电压", "5. 触觉+灯效脉冲测试"};
    std::string VALS[5] = {
        TrimuiHardware::led_mode_name(hw_.led_mode()),
        std::to_string(static_cast<int>(hw_.custom_hue())) + "°",
        std::to_string(hw_.led_brightness()) + " / 60",
        std::to_string(hw_.motor_voltage_mv() / 1000) + "." + std::to_string((hw_.motor_voltage_mv() % 1000) / 100) + " V",
        PATS[studio_pat_idx_]
    };

    for (int i = 0; i < 5; ++i) {
        int ry = y + 66 + i * 94;
        bool sel = (i == studio_sel_);
        SDL_Color rbg = sel ? th.panel_hi : (th.light ? SDL_Color{238, 243, 251, 240} : SDL_Color{11, 18, 32, 210});
        gfx_.fill_rounded_rect(px, ry, pw, 80, 14, rbg);
        gfx_.stroke_rounded_rect(px, ry, pw, 80, 14, sel ? th.accent : th.border, sel ? 2 : 1);

        gfx_.draw_text(LABELS[i], px + 18, ry + 12, 14, FontRole::Body, sel ? th.accent : th.text_dim);
        gfx_.draw_text(VALS[i], px + pw - 18, ry + 12, 16, FontRole::Display, th.text, Align::Right);

        if (i == 1) {
            // Rainbow hue bar with live cursor
            int bx = px + 18, bw2 = pw - 36;
            for (int k = 0; k < 36; ++k) {
                SDL_Color hc = hsv_to_rgb(k * 10.0f, 0.92f, 0.95f);
                SDL_SetRenderDrawColor(gfx_.renderer(), hc.r, hc.g, hc.b, 255);
                SDL_Rect seg{bx + (k * bw2) / 36, ry + 48, bw2 / 36 + 2, 12};
                SDL_RenderFillRect(gfx_.renderer(), &seg);
            }
            int cx_dot = bx + static_cast<int>((hw_.custom_hue() / 360.0f) * bw2);
            gfx_.fill_circle(static_cast<float>(cx_dot), ry + 54.0f, 8.0f, th.text);
        } else if (i == 2) {
            gfx_.draw_progress_bar(px + 18, ry + 49, pw - 36, 12, hw_.led_brightness() / 60.0f, th.accent, th);
        } else if (i == 3) {
            gfx_.draw_progress_bar(px + 18, ry + 49, pw - 36, 12, (hw_.motor_voltage_mv() - 1800) / 1500.0f, th.warn, th);
        } else if (i == 4) {
            gfx_.draw_text("按 [左右] 选波形  ·  按 [A] 立即激发马达震动与全彩光浪",
                           px + 18, ry + 46, 13, FontRole::Body, th.accent);
        } else {
            gfx_.draw_text("按 [左右] 实时切换灯效模式（自动联动主机 AI 状态）",
                           px + 18, ry + 46, 13, FontRole::Body, th.text_muted);
        }
    }
}

void AetherApp::render_lab_zen_clock(const Theme& th, int x, int y, int w, int h, double now_s) {
    gfx_.draw_card(x, y, w, h, 18, th, false);
    float cx = x + w * 0.5f;
    float cy = y + h * 0.40f;

    if (!th.light) {
        gfx_.draw_glow(cx, cy, 240.0f, th.accent, 34);
        gfx_.draw_glow(cx + 120, cy - 30, 180.0f, th.accent2, 24);
    }

    // Subtle breathing halo behind giant clock (spacious radius so text never overlaps arc)
    float br = 204.0f + std::sin(now_s * 1.4) * 5.0f;
    gfx_.stroke_circle(cx, cy, br, 1.5f, {th.border.r, th.border.g, th.border.b, 85});
    float pomo_frac = 1.0f - (pomo_remaining_ / pomo_total_);
    if (pomo_running_ || pomo_frac > 0.01f) {
        gfx_.draw_arc(cx, cy, br, 6.0f, -90.0f, 360.0f * pomo_frac, th.danger);
    } else {
        gfx_.draw_arc(cx, cy, br, 3.0f, static_cast<float>(now_s * 12.0), 95.0f, th.accent);
        gfx_.draw_arc(cx, cy, br, 2.2f, static_cast<float>(now_s * 12.0 + 180.0), 65.0f, th.accent2);
    }

    // Giant crisp geometric clock
    std::string hhmm = current_hhmmss(false);
    std::time_t tt = std::time(nullptr);
    std::tm lt{};
    localtime_r(&tt, &lt);
    char sec_buf[16];
    std::snprintf(sec_buf, sizeof(sec_buf), ":%02d", lt.tm_sec);

    gfx_.draw_text(hhmm, static_cast<int>(cx) - 24, static_cast<int>(cy) - 72, 102, FontRole::Display, th.text, Align::Center);
    gfx_.draw_text(sec_buf, static_cast<int>(cx) + 124, static_cast<int>(cy) - 22, 32, FontRole::Display, th.accent, Align::Left);
    gfx_.draw_text(current_date_zh(), static_cast<int>(cx), static_cast<int>(cy) + 54, 19, FontRole::Body, th.text_dim, Align::Center);

    // Pomodoro badge (pixel-perfect centered)
    char pstr[128];
    std::snprintf(pstr, sizeof(pstr), "番茄专注钟  %02d:%02d  ·  %s",
                  static_cast<int>(pomo_remaining_) / 60, static_cast<int>(pomo_remaining_) % 60,
                  pomo_running_ ? "专注进行中 (按 A 暂停)" : "按 A 启动专注");
    int pill_w = gfx_.measure_text_w(pstr, 13, FontRole::Body) + 18;
    gfx_.draw_pill_badge(static_cast<int>(cx) - pill_w / 2, static_cast<int>(cy) + 96, pstr, 13,
                         pomo_running_ ? SDL_Color{th.danger.r, th.danger.g, th.danger.b, 42} : SDL_Color{th.accent.r, th.accent.g, th.accent.b, 32},
                         pomo_running_ ? th.danger : th.accent);

    // Bottom sleek ambient telemetry dock
    int dock_y = y + h - 84;
    SDL_Color dock_bg = th.light ? SDL_Color{238, 243, 251, 240} : SDL_Color{10, 17, 30, 220};
    gfx_.fill_rounded_rect(x + 28, dock_y, w - 56, 60, 14, dock_bg);
    gfx_.stroke_rounded_rect(x + 28, dock_y, w - 56, 60, 14, th.border, 1);

    std::string hero_ag = snap_.agents.empty() ? "暂无活跃会话" : snap_.agents[0].name;
    char d1[96];
    std::snprintf(d1, sizeof(d1), "AI 舰队: %s (%s)", state_zh(snap_.fleet_state).c_str(), utf8_trunc(hero_ag, 14).c_str());
    gfx_.draw_text(d1, x + 48, dock_y + 19, 14, FontRole::Body, th.text);

    char d2[96];
    std::string gshort = snap_.host.gpu_name.empty() ? "GPU" : utf8_trunc(snap_.host.gpu_name, 12);
    std::snprintf(d2, sizeof(d2), "%s %d%% · %d°C    |    Brick %d%% · %.0f°C",
                  gshort.c_str(), snap_.host.gpu_util, snap_.host.gpu_temp, local_hw_.battery_pct, local_hw_.temp_cpu);
    gfx_.draw_text(d2, x + w - 48, dock_y + 19, 14, FontRole::Display, th.accent, Align::Right);
}

void AetherApp::render_deck_lab(const Theme& th, int ox, double now_s) {
    // Sub-mode switcher header bar
    int sx = 22 + ox;
    static const char* SUBS[3] = {"1 · 脉冲护盾 NEURAL BREAKER (60fps 街机)", "2 · 22-LED RGB & 触觉工坊", "3 · 禅意 AI 桌搭时钟"};
    int sw = 318;
    for (int i = 0; i < 3; ++i) {
        int bx = sx + i * (sw + 13);
        bool sel = (i == lab_sub_);
        SDL_Color bg = sel ? th.accent : th.panel;
        gfx_.fill_rounded_rect(bx, 68, sw, 38, 12, bg);
        if (!sel) gfx_.stroke_rounded_rect(bx, 68, sw, 38, 12, th.border, 1);
        SDL_Color fg = sel ? (th.light ? SDL_Color{255,255,255,255} : SDL_Color{7,12,22,255}) : th.text_dim;
        gfx_.draw_text(SUBS[i], bx + sw / 2, 77, 14, FontRole::Display, fg, Align::Center);
    }

    int cy = 116, ch = 590;
    if (lab_sub_ == 0) {
        game_.render(gfx_, th, sx, cy, 980, ch, snap_, now_s);
    } else if (lab_sub_ == 1) {
        render_lab_hw_studio(th, sx, cy, 980, ch, now_s);
    } else {
        render_lab_zen_clock(th, sx, cy, 980, ch, now_s);
    }
}

void AetherApp::render_overlay(const Theme& th, double now_s) {
    (void)now_s;
    SDL_SetRenderDrawBlendMode(gfx_.renderer(), SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(gfx_.renderer(), 4, 8, 16, 178);
    SDL_Rect full{0, 0, SCREEN_W, SCREEN_H};
    SDL_RenderFillRect(gfx_.renderer(), &full);

    int mw = 540, mh = 510;
    int mx = (SCREEN_W - mw) / 2;
    int my = (SCREEN_H - mh) / 2;
    gfx_.draw_card(mx, my, mw, mh, 20, th, true, th.accent);

    gfx_.draw_text("AETHER 快捷控制中心", mx + 26, my + 20, 20, FontRole::Display, th.text);
    gfx_.draw_text("[方向] 调整  ·  [A] 确认  ·  [B/START] 返回", mx + mw - 26, my + 24, 12, FontRole::Body, th.text_dim, Align::Right);

    const char* NAMES[8] = {
        "视觉主题风格", "22-LED 氛围灯模式", "氛围灯硬件亮度", "触觉震动马达",
        "合成音效音量", "番茄专注钟 (25m)", "重新握手 PC 主机", "安全退出至掌机主界面"
    };
    char pbuf[32];
    std::snprintf(pbuf, sizeof(pbuf), "%s %02d:%02d", pomo_running_ ? "运行中" : "已暂停",
                  static_cast<int>(pomo_remaining_) / 60, static_cast<int>(pomo_remaining_) % 60);
    std::string VALS[8] = {
        th.name,
        TrimuiHardware::led_mode_name(hw_.led_mode()),
        std::to_string(hw_.led_brightness()) + " / 60",
        hw_.haptics_enabled() ? "已开启" : "已关闭",
        std::to_string(audio_.volume()) + "%",
        pbuf,
        snap_.connected ? ("已连 " + snap_.host.ip) : "点击重连",
        "恢复灯光并退出"
    };

    for (int i = 0; i < 8; ++i) {
        int ry = my + 66 + i * 52;
        bool sel = (i == overlay_sel_);
        SDL_Color bg = sel ? th.panel_hi : (th.light ? SDL_Color{238, 243, 251, 220} : SDL_Color{12, 19, 34, 210});
        gfx_.fill_rounded_rect(mx + 22, ry, mw - 44, 44, 10, bg);
        if (sel) gfx_.stroke_rounded_rect(mx + 22, ry, mw - 44, 44, 10, i == 7 ? th.danger : th.accent, 2);
        gfx_.draw_text(NAMES[i], mx + 38, ry + 12, 15, FontRole::Body, (i == 7 && sel) ? th.danger : th.text);
        gfx_.draw_text(VALS[i], mx + mw - 38, ry + 12, 15, FontRole::Display,
                       (i == 7) ? th.danger : (sel ? th.accent : th.text_dim), Align::Right);
    }
}

void AetherApp::render_fullscreen_chat(const Theme& th, double now_s) {
    // 1. Sleek Top Header Bar (y: 0..56)
    SDL_Color bar_bg = th.light ? SDL_Color{248, 250, 254, 245} : SDL_Color{9, 14, 26, 240};
    SDL_SetRenderDrawColor(gfx_.renderer(), bar_bg.r, bar_bg.g, bar_bg.b, bar_bg.a);
    SDL_Rect top{0, 0, SCREEN_W, 56};
    SDL_RenderFillRect(gfx_.renderer(), &top);
    SDL_SetRenderDrawColor(gfx_.renderer(), th.border.r, th.border.g, th.border.b, 140);
    SDL_RenderDrawLine(gfx_.renderer(), 0, 56, SCREEN_W, 56);

    int back_w = 0;
    gfx_.draw_pill_badge(18, 14, "[B] 返回", 13, {th.accent.r, th.accent.g, th.accent.b, 38}, th.accent, &back_w);

    SDL_Color sc = state_color(chat_state_, th);
    float pulse = (chat_state_ == "working") ? (0.55f + 0.45f * std::sin(now_s * 6.0)) : 1.0f;
    gfx_.fill_circle(18 + back_w + 18.0f, 28.0f, 5.5f, {sc.r, sc.g, sc.b, static_cast<uint8_t>(pulse * 255)});
    gfx_.draw_text(chat_title_, 18 + back_w + 32, 16, 19, FontRole::Display, th.text, Align::Left, 500);

    // Right metadata: message count + #id + clock
    char meta[64];
    if (!chat_cid_.empty()) {
        std::snprintf(meta, sizeof(meta), "#%s · %zu 条对话", chat_cid_.substr(0, 8).c_str(), chat_msgs_.size());
    } else {
        std::snprintf(meta, sizeof(meta), "%zu 条记录", chat_msgs_.size());
    }
    int meta_w = gfx_.measure_text_w(meta, 12, FontRole::Body) + 18;
    gfx_.draw_pill_badge(SCREEN_W - 86 - meta_w, 15, meta, 12, {sc.r, sc.g, sc.b, 36}, sc);
    gfx_.draw_text(current_hhmmss(false), SCREEN_W - 18, 16, 19, FontRole::Display, th.text, Align::Right);

    // 2. Full-Screen Viewport-Culled Chat Canvas (y: 66..712)
    constexpr int VP_X = 16, VP_Y = 66, VP_W = 992, VP_H = 636;
    SDL_Color canvas_bg = th.light ? SDL_Color{242, 246, 252, 235} : SDL_Color{8, 13, 24, 230};
    gfx_.fill_rounded_rect(VP_X, VP_Y, VP_W, VP_H, 16, canvas_bg);
    gfx_.stroke_rounded_rect(VP_X, VP_Y, VP_W, VP_H, 16, th.border, 1);

    if (chat_blocks_.empty()) {
        gfx_.draw_text(chat_loading_ ? "正在按需加载完整对话内容..." : "该对话暂无文字记录",
                       SCREEN_W / 2, VP_Y + VP_H / 2 - 14, 19, FontRole::Display, th.text_dim, Align::Center);
    } else {
        SDL_Rect clip{VP_X + 2, VP_Y + 2, VP_W - 4, VP_H - 4};
        SDL_RenderSetClipRect(gfx_.renderer(), &clip);

        int sy = static_cast<int>(std::round(chat_scroll_y_));
        constexpr int CARD_X = VP_X + 14;
        constexpr int CARD_W = 948;
        constexpr int LINE_H = 27;

        for (const auto& b : chat_blocks_) {
            // Strict Frustum Culling: skip any bubble completely outside the 636px viewport!
            if (b.y_top + b.height < sy - 4) continue;
            if (b.y_top > sy + VP_H + 4) break;

            int by = VP_Y + b.y_top - sy;
            SDL_Color accent = b.is_user ? th.accent : th.ok;
            SDL_Color bg = b.is_user
                ? (th.light ? SDL_Color{230, 241, 255, 245} : SDL_Color{17, 30, 52, 235})
                : (th.light ? SDL_Color{255, 255, 255, 248} : SDL_Color{13, 22, 36, 235});

            gfx_.fill_rounded_rect(CARD_X, by, CARD_W, b.height, 14, bg);
            gfx_.stroke_rounded_rect(CARD_X, by, CARD_W, b.height, 14,
                                     b.is_user ? SDL_Color{accent.r, accent.g, accent.b, 130} : th.border, 1);
            // Left accent bar
            gfx_.fill_rounded_rect(CARD_X + 4, by + 12, 4, b.height - 24, 2, accent);

            // Role pill + timestamp
            std::string role_lbl = b.is_user ? "我 · USER" : "ANTIGRAVITY AI";
            gfx_.draw_pill_badge(CARD_X + 18, by + 10, role_lbl, 11, {accent.r, accent.g, accent.b, 40}, accent);
            if (!b.time.empty()) {
                gfx_.draw_text(b.time, CARD_X + CARD_W - 18, by + 12, 12, FontRole::Body, th.text_muted, Align::Right);
            }

            // Per-line viewport culling inside very tall replies!
            int ty0 = by + 42;
            for (size_t li = 0; li < b.lines.size(); ++li) {
                int ly = ty0 + static_cast<int>(li) * LINE_H;
                if (ly + LINE_H < VP_Y) continue;
                if (ly > VP_Y + VP_H) break;
                gfx_.draw_text(b.lines[li], CARD_X + 20, ly, 16, FontRole::Body,
                               b.is_user ? th.text : (th.light ? th.text : SDL_Color{226, 235, 248, 255}));
            }
        }

        SDL_RenderSetClipRect(gfx_.renderer(), nullptr);

        // Sleek scrollbar indicator on right edge
        if (chat_total_h_ > VP_H) {
            int tx = VP_X + VP_W - 12, ty = VP_Y + 14, thh = VP_H - 28;
            gfx_.fill_rounded_rect(tx, ty, 5, thh, 2, {th.border.r, th.border.g, th.border.b, 80});
            float max_sc = std::max(1.0f, static_cast<float>(chat_total_h_ - VP_H));
            int thumb_h = std::max(38, (thh * VP_H) / chat_total_h_);
            int thumb_y = ty + static_cast<int>(((thh - thumb_h) * std::clamp(chat_scroll_y_, 0.0f, max_sc)) / max_sc);
            gfx_.fill_rounded_rect(tx, thumb_y, 5, thumb_h, 2, th.accent);
        }
    }

    // 3. Dedicated Full-Screen Chat Footer Bar (y: 720..768)
    SDL_SetRenderDrawColor(gfx_.renderer(), bar_bg.r, bar_bg.g, bar_bg.b, bar_bg.a);
    SDL_Rect bot{0, 720, SCREEN_W, 48};
    SDL_RenderFillRect(gfx_.renderer(), &bot);
    SDL_SetRenderDrawColor(gfx_.renderer(), th.border.r, th.border.g, th.border.b, 140);
    SDL_RenderDrawLine(gfx_.renderer(), 0, 720, SCREEN_W, 720);

    int x = 22, y = 732, adv = 0;
    gfx_.draw_key_hint(x, y, "左摇杆", "丝滑滚动", th, &adv); x += adv;
    gfx_.draw_key_hint(x, y, "L2/R2", "快速翻页", th, &adv); x += adv;
    gfx_.draw_key_hint(x, y, "X", "刷新/回底", th, &adv); x += adv;
    gfx_.draw_key_hint(x, y, "Y", "顶/底跳转", th, &adv); x += adv;
    gfx_.draw_key_hint(x, y, "B", "返回列表", th, &adv);

    int rx = SCREEN_W - 22;
    gfx_.draw_key_hint(rx - 154, y, "按住↓", "语音回复此对话", th);
}

void AetherApp::render_voice_hud(const Theme& th, double now_s) {
    float a = std::clamp(voice_hud_anim_, 0.0f, 1.0f);
    float ease = 1.0f - std::pow(1.0f - a, 3.0f);

    // Subtle frosted veil behind HUD
    SDL_SetRenderDrawBlendMode(gfx_.renderer(), SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(gfx_.renderer(), 4, 8, 16, static_cast<uint8_t>(172 * ease));
    SDL_Rect full{0, 0, SCREEN_W, SCREEN_H};
    SDL_RenderFillRect(gfx_.renderer(), &full);

    int mw = 892, mh = 566;
    int mx = (SCREEN_W - mw) / 2;
    int my = 100 + static_cast<int>((1.0f - ease) * 48.0f);

    SDL_Color border_col = th.accent;
    if (voice_phase_ == VoiceHudPhase::Listening) border_col = th.accent;
    else if (voice_phase_ == VoiceHudPhase::Finalizing || voice_phase_ == VoiceHudPhase::Running) border_col = th.accent2;
    else if (voice_phase_ == VoiceHudPhase::Confirm) border_col = th.warn;
    else border_col = voice_ok_ ? th.ok : th.danger;

    gfx_.draw_card(mx, my, mw, mh, 22, th, true, border_col);

    // Resolve currently selected Antigravity target conversation
    std::string tgt_title = "＋ 新建反重力对话";
    std::string tgt_id_short = "NEW";
    std::string tgt_state = "new";
    int tn = static_cast<int>(snap_.agy_targets.size());
    if (tn > 0) {
        const auto& t = snap_.agy_targets[std::clamp(voice_target_idx_, 0, tn - 1)];
        tgt_title = t.title;
        tgt_id_short = (t.id == "__new__") ? "NEW" : t.id.substr(0, 8);
        tgt_state = t.state;
    }

    // Top HUD status bar
    float pulse = 0.55f + 0.45f * std::sin(now_s * 7.5);
    if (voice_phase_ == VoiceHudPhase::Listening) {
        gfx_.fill_circle(mx + 34.0f, my + 34.0f, 9.0f, {251, 113, 133, static_cast<uint8_t>(pulse * 255)});
        gfx_.draw_text("正在聆听 · 松开 [↓] 进入确认", mx + 54, my + 21, 20, FontRole::Display, th.text);

        char tbuf[64];
        std::snprintf(tbuf, sizeof(tbuf), "%.1fs · %.0f dB", voice_vis_.duration_s, voice_vis_.db);
        gfx_.draw_pill_badge(mx + mw - 182, my + 19, tbuf, 13, {th.accent.r, th.accent.g, th.accent.b, 38}, th.accent);
        gfx_.draw_pill_badge(mx + mw - 360, my + 19, snap_.asr_engine, 12, {th.accent2.r, th.accent2.g, th.accent2.b, 36}, th.accent2);
    } else if (voice_phase_ == VoiceHudPhase::Finalizing) {
        gfx_.fill_circle(mx + 34.0f, my + 34.0f, 9.0f, {th.accent2.r, th.accent2.g, th.accent2.b, static_cast<uint8_t>(pulse * 255)});
        gfx_.draw_text("正在完成高精度转写 / 下发至反重力...", mx + 54, my + 21, 20, FontRole::Display, th.accent2);
        gfx_.draw_pill_badge(mx + mw - 184, my + 19, "Antigravity 通道", 13, {th.accent2.r, th.accent2.g, th.accent2.b, 42}, th.accent2);
    } else if (voice_phase_ == VoiceHudPhase::Confirm) {
        gfx_.fill_circle(mx + 34.0f, my + 34.0f, 9.0f, voice_locked_mode_ ? th.ok : th.warn);
        gfx_.draw_text(voice_locked_mode_ ? "目标对话已锁定 · 按 [A] 确认直接下发" : "请主动选择要下发的反重力对话（或新建对话）",
                       mx + 54, my + 21, 20, FontRole::Display, voice_locked_mode_ ? th.ok : th.warn);
        char idxbuf[32];
        if (voice_locked_mode_) std::snprintf(idxbuf, sizeof(idxbuf), "已锁定目标");
        else std::snprintf(idxbuf, sizeof(idxbuf), "选项 %d / %d", tn > 0 ? (voice_target_idx_ + 1) : 1, std::max(1, tn));
        gfx_.draw_pill_badge(mx + mw - 140, my + 19, idxbuf, 13,
                             voice_locked_mode_ ? SDL_Color{th.ok.r, th.ok.g, th.ok.b, 42} : SDL_Color{th.warn.r, th.warn.g, th.warn.b, 42},
                             voice_locked_mode_ ? th.ok : th.warn);
    } else if (voice_phase_ == VoiceHudPhase::Running) {
        gfx_.fill_circle(mx + 34.0f, my + 34.0f, 9.0f, {th.accent2.r, th.accent2.g, th.accent2.b, static_cast<uint8_t>(pulse * 255)});
        char rhead[96];
        std::snprintf(rhead, sizeof(rhead), "Antigravity 正在回复中 (%.0fs)...", std::max(0.0, now_s - voice_phase_time_));
        gfx_.draw_text(rhead, mx + 54, my + 21, 20, FontRole::Display, th.accent2);
        int rw = gfx_.measure_text_w(voice_route_, 13, FontRole::Body) + 22;
        gfx_.draw_pill_badge(mx + mw - 24 - rw, my + 19, voice_route_, 13,
                             {th.accent2.r, th.accent2.g, th.accent2.b, 42}, th.accent2);
    } else {
        gfx_.fill_circle(mx + 34.0f, my + 34.0f, 9.0f, voice_ok_ ? th.ok : th.danger);
        gfx_.draw_text(voice_ok_ ? "Antigravity 已回复（保持对话状态）" : "语音下发未完成", mx + 54, my + 21, 20, FontRole::Display,
                       voice_ok_ ? th.ok : th.danger);
        int rw = gfx_.measure_text_w(voice_route_, 13, FontRole::Body) + 22;
        gfx_.draw_pill_badge(mx + mw - 24 - rw, my + 19, voice_route_, 13,
                             {border_col.r, border_col.g, border_col.b, 40}, border_col);
    }

    SDL_Color stage_bg = th.light ? SDL_Color{238, 243, 251, 250} : SDL_Color{7, 12, 24, 245};

    // CONFIRM STAGE: Dual Mode!
    //   Mode A (voice_locked_mode_): Triggered from Deck 1 with a chosen conversation -> clean Locked Confirmation!
    //   Mode B (!voice_locked_mode_): Triggered from Main Hub / other decks -> full 5-row Scrollable Active Picker!
    if (voice_phase_ == VoiceHudPhase::Confirm) {
        if (voice_locked_mode_) {
            // Mode A: Locked Target Conversation Card + Big Transcript
            int cx = mx + 24, cy = my + 68, cw = mw - 48, ch = 122;
            gfx_.fill_rounded_rect(cx, cy, cw, ch, 16, stage_bg);
            gfx_.stroke_rounded_rect(cx, cy, cw, ch, 16, th.ok, 2);
            gfx_.draw_text("已从「智能体雷达」锁定目标反重力对话（按 [←/→] 可改选其他对话）", cx + 20, cy + 14, 13, FontRole::Display, th.ok);

            gfx_.fill_circle(cx + 32.0f, cy + 68.0f, 6.5f, th.ok);
            gfx_.draw_text(voice_locked_title_, cx + 48, cy + 52, 22, FontRole::Display, th.text, Align::Left, cw - 210);
            std::string lid = "#" + voice_locked_id_.substr(0, 8) + " · 直连";
            int bw = gfx_.measure_text_w(lid, 12, FontRole::Body) + 20;
            gfx_.draw_pill_badge(cx + cw - 20 - bw, cy + 55, lid, 12, {th.ok.r, th.ok.g, th.ok.b, 40}, th.ok);
            gfx_.draw_text("按 [A] 确认后将直接发送至该对话执行。", cx + 48, cy + 90, 12, FontRole::Body, th.text_dim);

            int tx = mx + 24, ty = my + 204, tw = mw - 48, thh = 234;
            gfx_.fill_rounded_rect(tx, ty, tw, thh, 16, stage_bg);
            gfx_.stroke_rounded_rect(tx, ty, tw, thh, 16, th.accent, 2);
            gfx_.draw_text("待确认下发的语音指令（" + snap_.asr_engine + "）", tx + 20, ty + 14, 13, FontRole::Display, th.accent);
            gfx_.draw_text_wrapped("「" + voice_text_ + "」", tx + 20, ty + 48, 24, FontRole::Display, th.text, tw - 40, 38, 4);
        } else {
            // Mode B: Main Hub Active Selection! Top = Compact Transcript, Center = Scrollable 5-row Target Picker!
            int tx = mx + 24, ty = my + 66, tw = mw - 48, thh = 104;
            gfx_.fill_rounded_rect(tx, ty, tw, thh, 14, stage_bg);
            gfx_.stroke_rounded_rect(tx, ty, tw, thh, 14, th.warn, 2);
            gfx_.draw_text("已识别语音指令（请先在下方选择要发送的对话或新建对话）", tx + 18, ty + 10, 12, FontRole::Display, th.warn);
            gfx_.draw_text_wrapped("「" + voice_text_ + "」", tx + 18, ty + 34, 20, FontRole::Display, th.text, tw - 36, 30, 2);

            // Scrollable 5-Row Antigravity Conversation Picker
            int lx = mx + 24, ly = my + 182, lw = mw - 48, lh = 262;
            gfx_.fill_rounded_rect(lx, ly, lw, lh, 16, stage_bg);
            gfx_.stroke_rounded_rect(lx, ly, lw, lh, 16, th.accent, 2);

            constexpr int VIS = 5;
            if (voice_target_idx_ < voice_target_scroll_) voice_target_scroll_ = voice_target_idx_;
            if (voice_target_idx_ >= voice_target_scroll_ + VIS) voice_target_scroll_ = voice_target_idx_ - VIS + 1;
            int max_sc = std::max(0, tn - VIS);
            if (voice_target_scroll_ > max_sc) voice_target_scroll_ = max_sc;

            int show = std::min(VIS, tn - voice_target_scroll_);
            for (int vi = 0; vi < show; ++vi) {
                int idx = voice_target_scroll_ + vi;
                const auto& t = snap_.agy_targets[idx];
                bool sel = (idx == voice_target_idx_);
                int ry = ly + 10 + vi * 49;
                SDL_Color rbg = sel ? th.panel_hi : (th.light ? SDL_Color{245, 248, 253, 210} : SDL_Color{12, 20, 36, 200});
                gfx_.fill_rounded_rect(lx + 12, ry, lw - 34, 43, 10, rbg);
                if (sel) {
                    gfx_.stroke_rounded_rect(lx + 12, ry, lw - 34, 43, 10, t.state == "new" ? th.accent2 : th.accent, 2);
                    gfx_.fill_rounded_rect(lx + 14, ry + 8, 4, 27, 2, t.state == "new" ? th.accent2 : th.accent);
                }
                SDL_Color dc = (t.state == "working") ? th.ok : ((t.state == "new") ? th.accent2 : th.text_dim);
                gfx_.fill_circle(lx + 32.0f, ry + 21.0f, 5.0f, dc);
                gfx_.draw_text(t.title, lx + 46, ry + 11, 16, sel ? FontRole::Display : FontRole::Body,
                               sel ? th.text : th.text_dim, Align::Left, lw - 210);
                std::string tag = (t.state == "new") ? "新建会话" : ("#" + t.id.substr(0, 8) + " · " + (t.state == "working" ? "运行中" : "就绪"));
                int tw2 = gfx_.measure_text_w(tag, 11, FontRole::Body) + 18;
                gfx_.draw_pill_badge(lx + lw - 32 - tw2, ry + 10, tag, 11, {dc.r, dc.g, dc.b, 38}, dc);
            }
            if (tn > VIS) {
                int track_x = lx + lw - 12, track_y = ly + 12, track_h = lh - 24;
                gfx_.fill_rounded_rect(track_x, track_y, 5, track_h, 2, {th.border.r, th.border.g, th.border.b, 80});
                int thumb_h = std::max(32, (track_h * VIS) / tn);
                int thumb_y = track_y + ((track_h - thumb_h) * voice_target_scroll_) / std::max(1, max_sc);
                gfx_.fill_rounded_rect(track_x, thumb_y, 5, thumb_h, 2, th.accent);
            }
        }

        // Tactile Action Buttons Bar
        int by = my + 458;
        int btn_h = 52;
        int btn1_w = voice_has_local_hint_ ? 344 : 454;
        gfx_.fill_rounded_rect(mx + 24, by, btn1_w, btn_h, 14, voice_locked_mode_ ? th.ok : th.accent);
        SDL_Color b1_fg = th.light ? SDL_Color{255,255,255,255} : SDL_Color{7,12,22,255};
        const char* ok_label = voice_locked_mode_ ? "[A] 确认直接下发至此对话" : "[A] 确认下发至选定对话";
        gfx_.draw_text(ok_label, mx + 24 + btn1_w / 2, by + 15, 17, FontRole::Display, b1_fg, Align::Center);

        int bx_next = mx + 24 + btn1_w + 14;
        if (voice_has_local_hint_) {
            int btnx_w = 224;
            gfx_.fill_rounded_rect(bx_next, by, btnx_w, btn_h, 14, th.panel_hi);
            gfx_.stroke_rounded_rect(bx_next, by, btnx_w, btn_h, 14, th.accent2, 2);
            gfx_.draw_text("[X] 掌机本地指令", bx_next + btnx_w / 2, by + 15, 15, FontRole::Display, th.accent2, Align::Center);
            bx_next += btnx_w + 14;
        }

        int rem_w = (mx + mw - 24) - bx_next;
        int half_w = (rem_w - 12) / 2;
        gfx_.fill_rounded_rect(bx_next, by, half_w, btn_h, 14, stage_bg);
        gfx_.stroke_rounded_rect(bx_next, by, half_w, btn_h, 14, th.border, 1);
        gfx_.draw_text("[按住 ↓] 重说", bx_next + half_w / 2, by + 16, 15, FontRole::Body, th.text, Align::Center);

        gfx_.fill_rounded_rect(bx_next + half_w + 12, by, half_w, btn_h, 14, stage_bg);
        gfx_.stroke_rounded_rect(bx_next + half_w + 12, by, half_w, btn_h, 14, th.border, 1);
        gfx_.draw_text("[B] 取消", bx_next + half_w + 12 + half_w / 2, by + 16, 15, FontRole::Body, th.text_dim, Align::Center);

        gfx_.draw_text("左摇杆上下 / [L1/R1] 切换目标对话  ·  [A] 确认发送  ·  [按住 ↓] 重说",
                       mx + mw / 2, my + mh - 34, 13, FontRole::Body, th.text_dim, Align::Center);
        return;
    }

    if (voice_phase_ == VoiceHudPhase::Running || voice_phase_ == VoiceHudPhase::Result) {
        // Persistent Live Dialogue & Scrollable Reply View (NEVER auto-closes; press [B] to exit, hold [↓] to follow up!)
        int qx = mx + 24, qy = my + 66, qw = mw - 48, qh = 98;
        gfx_.fill_rounded_rect(qx, qy, qw, qh, 14, stage_bg);
        gfx_.stroke_rounded_rect(qx, qy, qw, qh, 14, th.border, 1);
        std::string hdr_q = "你下发的语音指令" + (voice_locked_title_.empty() ? "" : ("  →  " + utf8_trunc(voice_locked_title_, 22)));
        gfx_.draw_text(hdr_q, qx + 18, qy + 10, 12, FontRole::Display, th.accent);
        std::string spoken = voice_text_.empty() ? "（未检测到有效语音）" : ("「" + voice_text_ + "」");
        gfx_.draw_text_wrapped(spoken, qx + 18, qy + 32, 18, FontRole::Display, th.text, qw - 36, 28, 2);

        int ax = mx + 24, ay = my + 176, aw = mw - 48, ah = 330;
        gfx_.fill_rounded_rect(ax, ay, aw, ah, 16, stage_bg);
        gfx_.stroke_rounded_rect(ax, ay, aw, ah, 16, border_col, 2);
        gfx_.draw_text(voice_phase_ == VoiceHudPhase::Running ? "实时执行进展与回复（自动流式刷新）" : "Antigravity 完整回复与执行结果",
                       ax + 18, ay + 12, 13, FontRole::Display, border_col);

        constexpr int VIS_LINES = 9;
        std::string rep = voice_reply_.empty() ? "> 正在等待 Antigravity 响应..." : voice_reply_;
        int total_lines = gfx_.draw_text_scrollable(rep, ax + 18, ay + 42, 17, FontRole::Body, th.text,
                                                    aw - 46, 30, VIS_LINES, voice_reply_scroll_);
        voice_reply_total_lines_ = total_lines;

        if (total_lines > VIS_LINES) {
            int track_x = ax + aw - 12, track_y = ay + 42, track_h = ah - 54;
            gfx_.fill_rounded_rect(track_x, track_y, 5, track_h, 2, {th.border.r, th.border.g, th.border.b, 80});
            int max_sc = std::max(1, total_lines - VIS_LINES);
            int thumb_h = std::max(34, (track_h * VIS_LINES) / total_lines);
            int thumb_y = track_y + ((track_h - thumb_h) * std::clamp(voice_reply_scroll_, 0, max_sc)) / max_sc;
            gfx_.fill_rounded_rect(track_x, thumb_y, 5, thumb_h, 2, border_col);
            char sc_buf[64];
            std::snprintf(sc_buf, sizeof(sc_buf), "左摇杆滚动 (%d/%d行)",
                          std::min(total_lines, voice_reply_scroll_ + VIS_LINES), total_lines);
            gfx_.draw_text(sc_buf, ax + aw - 22, ay + 12, 11, FontRole::Body, th.text_muted, Align::Right);
        }

        const char* fbar = (voice_phase_ == VoiceHudPhase::Running)
            ? "窗口保持常亮等待完整回复  ·  [左摇杆] 滚动  ·  [B] 隐藏浮层"
            : "[按住 ↓] 在此对话继续追问   ·   [左摇杆 / L2 / R2] 滚动阅读   ·   [B] 关闭窗口";
        gfx_.draw_text(fbar, mx + mw / 2, my + mh - 38, 14, FontRole::Display, th.text_dim, Align::Center);
        return;
    }

    // LISTENING / FINALIZING STAGE: 60fps 32-Band Voiceprint Visualizer + Live Streaming Subtitles!
    int vx = mx + 24, vy = my + 68, vw = mw - 48, vh = 192;
    gfx_.fill_rounded_rect(vx, vy, vw, vh, 16, stage_bg);
    gfx_.stroke_rounded_rect(vx, vy, vw, vh, 16, th.border, 1);

    float vcx = vx + vw * 0.5f;
    float vcy = vy + vh * 0.5f;

    SDL_SetRenderDrawColor(gfx_.renderer(), th.border.r, th.border.g, th.border.b, 70);
    SDL_RenderDrawLine(gfx_.renderer(), vx + 16, static_cast<int>(vcy), vx + vw - 16, static_cast<int>(vcy));

    if (!th.light) {
        float halo_r = 82.0f + voice_vis_.level * 165.0f;
        uint8_t halo_a = static_cast<uint8_t>(28 + voice_vis_.level * 68);
        gfx_.draw_glow(vcx, vcy, halo_r, border_col, halo_a);
    }

    if (voice_phase_ == VoiceHudPhase::Listening) {
        constexpr int HALF_BARS = 32;
        float slot_w = (vw - 44.0f) / static_cast<float>(HALF_BARS * 2);
        int bar_w = std::max(4, static_cast<int>(slot_w) - 3);
        float max_half_h = vh * 0.44f;

        for (int b = 0; b < HALF_BARS; ++b) {
            float val = voice_vis_.bands[b];
            float breath = 0.055f + 0.03f * std::sin(now_s * 5.2 + b * 0.45);
            float h_norm = std::clamp(std::max(val, breath), 0.04f, 1.0f);
            int half_px = std::max(4, static_cast<int>(h_norm * max_half_h));

            float u = static_cast<float>(b) / static_cast<float>(HALF_BARS - 1);
            SDL_Color bc = lerp_color(th.accent, th.accent2, u);
            if (val > 0.62f) bc = lerp_color(bc, th.danger, (val - 0.62f) * 2.2f);

            int x_r = static_cast<int>(vcx + b * slot_w + 2.0f);
            int x_l = static_cast<int>(vcx - (b + 1) * slot_w + 1.0f);

            gfx_.fill_rounded_rect(x_r, static_cast<int>(vcy) - half_px, bar_w, half_px * 2, bar_w / 2, bc);
            gfx_.fill_rounded_rect(x_l, static_cast<int>(vcy) - half_px, bar_w, half_px * 2, bar_w / 2, bc);

            int pk_px = std::max(half_px + 3, static_cast<int>(voice_vis_.peaks[b] * max_half_h) + 2);
            if (voice_vis_.peaks[b] > 0.08f) {
                SDL_Color pc = th.text;
                pc.a = 205;
                gfx_.fill_rounded_rect(x_r, static_cast<int>(vcy) - pk_px - 2, bar_w, 3, 1, pc);
                gfx_.fill_rounded_rect(x_l, static_cast<int>(vcy) - pk_px - 2, bar_w, 3, 1, pc);
                gfx_.fill_rounded_rect(x_r, static_cast<int>(vcy) + pk_px, bar_w, 3, 1, pc);
                gfx_.fill_rounded_rect(x_l, static_cast<int>(vcy) + pk_px, bar_w, 3, 1, pc);
            }
        }

        float amp_y = vh * 0.36f;
        for (int i = 0; i < 127; ++i) {
            float x0 = vx + 22.0f + (static_cast<float>(i) / 127.0f) * (vw - 44.0f);
            float x1 = vx + 22.0f + (static_cast<float>(i + 1) / 127.0f) * (vw - 44.0f);
            float y0 = vcy + voice_vis_.waveform[i] * amp_y;
            float y1 = vcy + voice_vis_.waveform[i + 1] * amp_y;
            gfx_.draw_thick_line(x0, y0, x1, y1, 2.2f, {th.text.r, th.text.g, th.text.b, 220});
        }
        gfx_.draw_text("LIVE 16kHz 32-BAND VOICEPRINT", vx + 16, vy + 10, 11, FontRole::Display, th.text_muted);
        std::string live_tgt = voice_locked_mode_
            ? ("已锁定目标: " + utf8_trunc(voice_locked_title_, 18))
            : "松开后主动选择目标对话 / 新建对话";
        gfx_.draw_text(live_tgt, vx + vw - 16, vy + 10, 12, FontRole::Body,
                       voice_locked_mode_ ? th.ok : th.warn, Align::Right);
    } else {
        // Finalizing harmonic neural synapse wave
        constexpr int PTS = 96;
        for (int layer = 0; layer < 2; ++layer) {
            SDL_Color lc = (layer == 0) ? th.accent : th.accent2;
            float freq = (layer == 0) ? 0.14f : 0.21f;
            float spd = (layer == 0) ? 6.5f : -4.8f;
            for (int i = 0; i < PTS - 1; ++i) {
                float u0 = static_cast<float>(i) / (PTS - 1);
                float u1 = static_cast<float>(i + 1) / (PTS - 1);
                float env0 = std::sin(u0 * kPi);
                float env1 = std::sin(u1 * kPi);
                float x0 = vx + 24.0f + u0 * (vw - 48.0f);
                float x1 = vx + 24.0f + u1 * (vw - 48.0f);
                float y0 = vcy + std::sin(i * freq + now_s * spd) * 46.0f * env0;
                float y1 = vcy + std::sin((i + 1) * freq + now_s * spd) * 46.0f * env1;
                gfx_.draw_thick_line(x0, y0, x1, y1, 3.0f, lc);
            }
        }
        gfx_.draw_text("ANTIGRAVITY SYNC · 正在精校字幕并同步对话", vx + vw / 2, vy + vh - 30, 13, FontRole::Display, th.accent2, Align::Center);
    }

    // Live Real-Time Streaming Transcript Box
    int tx = mx + 24, ty = my + 276, tw = mw - 48, thh = 228;
    gfx_.fill_rounded_rect(tx, ty, tw, thh, 16, stage_bg);
    gfx_.stroke_rounded_rect(tx, ty, tw, thh, 16, voice_phase_ == VoiceHudPhase::Listening ? th.accent : th.border,
                             voice_phase_ == VoiceHudPhase::Listening ? 2 : 1);

    gfx_.draw_text(voice_phase_ == VoiceHudPhase::Listening ? "实时语音转写字幕 (STREAMING)" : "语音识别结果",
                   tx + 18, ty + 14, 13, FontRole::Display, th.accent);

    if (voice_text_.empty()) {
        std::string placeholder = voice_locked_mode_
            ? ("请对着掌机说话，松开 [↓] 核对无误后按 [A] 将直接发送至对话「" + utf8_trunc(voice_locked_title_, 18) + "」。")
            : "请对着掌机说话，松开 [↓] 后可核对文字并主动选择目标 Antigravity 对话或新建对话。";
        gfx_.draw_text_wrapped(placeholder, tx + 18, ty + 52, 19, FontRole::Body, th.text_dim, tw - 36, 32, 4);
    } else {
        std::string display = voice_text_;
        if (voice_phase_ == VoiceHudPhase::Listening && (static_cast<int>(now_s * 3.0) % 2 == 0)) {
            display += " ▍";
        }
        gfx_.draw_text_wrapped(display, tx + 18, ty + 50, 24, FontRole::Display, th.text, tw - 36, 36, 4);
    }

    gfx_.draw_text("松开 [↓] 进入确认页（选择目标反重力对话并按 [A] 下发）  ·  [B] 取消",
                   mx + mw / 2, my + mh - 40, 13, FontRole::Body, th.text_dim, Align::Center);
}

void AetherApp::render_toast(const Theme& th, double now_s) {
    double age = now_s - toast_.born_time;
    if (age > toast_.duration) {
        has_toast_ = false;
        return;
    }
    float slide = 1.0f;
    if (age < 0.22) slide = static_cast<float>(age / 0.22);
    else if (age > toast_.duration - 0.30) slide = static_cast<float>((toast_.duration - age) / 0.30);
    slide = std::clamp(slide, 0.0f, 1.0f);
    // Ease out cubic
    float ease = 1.0f - std::pow(1.0f - slide, 3.0f);

    int tw = 360, thh = 66;
    int tx = SCREEN_W - 22 - tw + static_cast<int>((1.0f - ease) * 390.0f);
    int ty = 68;
    SDL_Color ac = toast_.ok ? th.ok : th.danger;
    gfx_.draw_card(tx, ty, tw, thh, 14, th, true, ac);
    gfx_.fill_rounded_rect(tx + 6, ty + 12, 5, thh - 24, 2, ac);
    gfx_.draw_text(toast_.title, tx + 22, ty + 11, 15, FontRole::Display, th.text, Align::Left, tw - 34);
    gfx_.draw_text(toast_.detail, tx + 22, ty + 36, 12, FontRole::Body, th.text_dim, Align::Left, tw - 34);
}

} // namespace aether
