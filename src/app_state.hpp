#pragma once

#include <SDL2/SDL.h>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
#include <deque>
#include <mutex>

namespace aether {

constexpr int SCREEN_W = 1024;
constexpr int SCREEN_H = 768;

struct Theme {
    const char* id;
    const char* name;
    bool light;
    SDL_Color bg_top;
    SDL_Color bg_bottom;
    SDL_Color panel;
    SDL_Color panel_hi;
    SDL_Color border;
    SDL_Color accent;
    SDL_Color accent2;
    SDL_Color warn;
    SDL_Color danger;
    SDL_Color ok;
    SDL_Color text;
    SDL_Color text_dim;
    SDL_Color text_muted;
};

inline const Theme THEMES[4] = {
    {
        "cyan", "深空青晖", false,
        {6, 10, 20, 255}, {12, 19, 34, 255},
        {15, 23, 40, 232}, {22, 34, 58, 245},
        {45, 76, 118, 165},
        {56, 242, 214, 255}, {96, 165, 250, 255},
        {251, 191, 36, 255}, {251, 113, 133, 255}, {74, 222, 128, 255},
        {241, 246, 255, 255}, {154, 176, 208, 255}, {94, 116, 148, 255}
    },
    {
        "ember", "熔核琥珀", false,
        {15, 10, 9, 255}, {28, 17, 14, 255},
        {30, 20, 18, 235}, {44, 29, 25, 245},
        {118, 68, 48, 165},
        {255, 164, 68, 255}, {255, 107, 107, 255},
        {253, 224, 71, 255}, {244, 63, 94, 255}, {74, 222, 128, 255},
        {255, 247, 237, 255}, {214, 175, 152, 255}, {140, 106, 90, 255}
    },
    {
        "nebula", "星云幻紫", false,
        {10, 8, 22, 255}, {20, 14, 38, 255},
        {22, 18, 44, 235}, {33, 27, 64, 245},
        {96, 72, 156, 170},
        {192, 132, 252, 255}, {56, 189, 248, 255},
        {251, 191, 36, 255}, {244, 114, 182, 255}, {52, 211, 153, 255},
        {245, 243, 255, 255}, {182, 168, 218, 255}, {118, 106, 156, 255}
    },
    {
        "porcelain", "瓷白极昼", true,
        {236, 241, 248, 255}, {222, 230, 242, 255},
        {255, 255, 255, 242}, {243, 247, 253, 252},
        {182, 198, 220, 210},
        {37, 99, 235, 255}, {14, 165, 233, 255},
        {217, 119, 6, 255}, {225, 29, 72, 255}, {5, 150, 105, 255},
        {15, 23, 42, 255}, {71, 85, 105, 255}, {120, 135, 156, 255}
    }
};

struct HostInfo {
    std::string name = "等待主机连接";
    std::string ip = "--";
    int cpu_pct = 0;
    float ram_used_gb = 0.0f;
    float ram_total_gb = 0.0f;
    bool muted = false;
    std::string gpu_name = "GPU 未连接";
    int gpu_util = 0;
    int gpu_temp = 0;
    int vram_used_mb = 0;
    int vram_total_mb = 0;
    float gpu_power_w = 0.0f;
};

struct ChatMsg {
    std::string role; // "user" or "ai"
    std::string time; // "HH:MM"
    std::string text;
};

struct ConvDetailEvent {
    std::string cid;
    bool full = false;
    std::vector<ChatMsg> messages;
};

struct AgentInfo {
    std::string id;
    std::string full_id; // Full UUID for Antigravity conversations
    std::string source;
    std::string name;
    std::string model;
    std::string state; // working, thinking, waiting, idle, done, error
    int elapsed_s = 0;
    int steps = 0;
    std::string detail;
    std::vector<std::string> logs;
    std::vector<ChatMsg> messages;
};

struct NodeInfo {
    std::string name;
    std::string ip;
    std::string role;
    bool online = false;
    float rtt_ms = -1.0f;
    std::string extra;
};

struct MacroInfo {
    std::string id;
    std::string title;
    std::string sub;
    uint32_t accent_hex = 0x38F2D6;
};

struct AgyTarget {
    std::string id;       // Full UUID or "__new__"
    std::string title;
    std::string state;    // working, idle, new
    std::string project_id;
};

struct TelemetrySnapshot {
    bool connected = false;
    bool asr_ready = false;
    std::string asr_engine = "CUDA · Whisper";
    std::string host_addr;
    int64_t last_rx_ms = 0;
    std::string fleet_state = "standby";
    int activity = 18;
    HostInfo host;
    std::vector<AgentInfo> agents;
    std::vector<AgyTarget> agy_targets;
    std::vector<NodeInfo> nodes;
    std::vector<MacroInfo> macros;
};

struct VoiceNetEvent {
    enum Kind { Partial, Status, Result } kind = Partial;
    int seq = 0;
    bool ok = true;
    std::string phase;
    std::string route;
    std::string text;
    std::string reply;
    std::string target_id;
    std::string target_title;
    int set_deck = -1;
    int set_theme = -1;
    int set_sub = -1;
    int set_led = -1;
};

struct ToastMessage {
    bool ok = true;
    std::string title;
    std::string detail;
    double born_time = 0.0;
    double duration = 3.2;
};

struct CmdHistoryItem {
    std::string time_str;
    std::string title;
    bool ok = true;
};

struct LocalHwState {
    int battery_pct = 100;
    float battery_v = 4.1f;
    std::string battery_status = "Discharging";
    float temp_cpu = 36.0f;
    float temp_gpu = 36.0f;
    float temp_ddr = 35.0f;
    float temp_bat = 30.0f;
    int cpu_mhz = 1200;
    std::string governor = "ondemand";
    int udisk_free_mb = 3900;
    std::string wifi_ip = "--";
    bool fn_switch = false;
};

// UTF-8 safe truncation to max_chars unicode codepoints (adds "…" if truncated)
inline std::string utf8_trunc(const std::string& s, size_t max_chars) {
    if (max_chars == 0) return "";
    size_t i = 0, count = 0;
    size_t cut_pos = s.size();
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        size_t len = 1;
        if ((c & 0x80) == 0) len = 1;
        else if ((c & 0xE0) == 0xC0) len = 2;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xF8) == 0xF0) len = 4;
        if (i + len > s.size()) break;
        if (count == max_chars) {
            cut_pos = i;
            break;
        }
        i += len;
        ++count;
    }
    if (cut_pos < s.size()) {
        // Back up 1 codepoint for ellipsis if max_chars > 2
        if (max_chars > 2) {
            size_t j = 0, c2 = 0, prev = 0;
            while (j < cut_pos && c2 < max_chars - 1) {
                unsigned char ch = static_cast<unsigned char>(s[j]);
                size_t len = (ch < 0x80) ? 1 : ((ch & 0xE0) == 0xC0 ? 2 : ((ch & 0xF0) == 0xE0 ? 3 : 4));
                prev = j + len;
                j = prev;
                ++c2;
            }
            return s.substr(0, prev) + "…";
        }
        return s.substr(0, cut_pos);
    }
    return s;
}

inline SDL_Color hex_to_color(uint32_t hex, uint8_t a = 255) {
    return SDL_Color{
        static_cast<uint8_t>((hex >> 16) & 0xFF),
        static_cast<uint8_t>((hex >> 8) & 0xFF),
        static_cast<uint8_t>(hex & 0xFF),
        a
    };
}

inline SDL_Color lerp_color(SDL_Color a, SDL_Color b, float t) {
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    return SDL_Color{
        static_cast<uint8_t>(a.r + (b.r - a.r) * t),
        static_cast<uint8_t>(a.g + (b.g - a.g) * t),
        static_cast<uint8_t>(a.b + (b.b - a.b) * t),
        static_cast<uint8_t>(a.a + (b.a - a.a) * t)
    };
}

inline SDL_Color hsv_to_rgb(float h_deg, float s, float v, uint8_t a = 255) {
    while (h_deg < 0.0f) h_deg += 360.0f;
    while (h_deg >= 360.0f) h_deg -= 360.0f;
    float c = v * s;
    float x = c * (1.0f - std::abs(std::fmod(h_deg / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float r = 0, g = 0, b = 0;
    if (h_deg < 60)      { r = c; g = x; b = 0; }
    else if (h_deg < 120){ r = x; g = c; b = 0; }
    else if (h_deg < 180){ r = 0; g = c; b = x; }
    else if (h_deg < 240){ r = 0; g = x; b = c; }
    else if (h_deg < 300){ r = x; g = 0; b = c; }
    else                 { r = c; g = 0; b = x; }
    return SDL_Color{
        static_cast<uint8_t>((r + m) * 255.0f),
        static_cast<uint8_t>((g + m) * 255.0f),
        static_cast<uint8_t>((b + m) * 255.0f),
        a
    };
}

inline std::vector<MacroInfo> default_macros() {
    return {
        {"refresh",         "全集群刷新",   "DEEP SCAN",   0x38F2D6},
        {"notify_pc",       "桌面弹窗唤醒", "NOTIFY PC",   0x64D2FF},
        {"toggle_mute",     "主机静音切换", "AUDIO MUTE",  0xFFB84D},
        {"dgx_probe",       "探测算力节点", "PING SPARK",  0xB388FF},
        {"pomodoro_toggle", "番茄钟 25m",   "FOCUS TIMER", 0xFF6B81},
        {"led_cycle",       "切换氛围灯秀", "22-LED RGB",  0x4ADE80},
        {"snapshot_pc",     "生成状态简报", "SAVE REPORT", 0x38BDF8},
        {"haptic_test",     "触觉灯效自检", "HW TEST",     0xF59E0B},
        {"clear_alerts",    "静音/清预警",  "ACK ALL",     0x94A3B8}
    };
}

} // namespace aether
