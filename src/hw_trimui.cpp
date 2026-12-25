#include "hw_trimui.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <sstream>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace aether {

namespace {
bool file_exists(const char* p) {
    struct stat st{};
    return stat(p, &st) == 0;
}

std::string trim_ws(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t'))
        s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    return s.substr(i);
}
} // namespace

TrimuiHardware::~TrimuiHardware() {
    shutdown();
}

bool TrimuiHardware::write_sysfs(const std::string& path, const std::string& val) {
    std::ofstream ofs(path);
    if (!ofs.is_open()) return false;
    ofs << val;
    return ofs.good();
}

std::string TrimuiHardware::read_sysfs(const std::string& path) {
    std::ifstream ifs(path);
    if (!ifs.is_open()) return "";
    std::string line;
    std::getline(ifs, line);
    return trim_ws(line);
}

void TrimuiHardware::init() {
    if (initialized_) return;
    initialized_ = true;

    has_led_hw_ = file_exists("/sys/class/led_anim/frame_hex");
    has_motor_hw_ = file_exists("/sys/class/gpio/gpio227/value");

    if (has_led_hw_) {
        orig_effect_enable_ = read_sysfs("/sys/class/led_anim/effect_enable");
        orig_max_scale_ = read_sysfs("/sys/class/led_anim/max_scale");
        // Disable kernel auto-effect so we have direct silky 22-LED frame control
        write_sysfs("/sys/class/led_anim/effect_enable", "0");
        write_sysfs("/sys/class/led_anim/max_scale", std::to_string(led_brightness_));
    }

    if (has_motor_hw_) {
        write_sysfs("/sys/class/gpio/gpio227/value", "0");
        if (file_exists("/sys/class/motor/voltage")) {
            write_sysfs("/sys/class/motor/voltage", std::to_string(motor_mv_.load() * 1000));
        }
        stop_motor_ = false;
        motor_thread_ = std::thread(&TrimuiHardware::motor_worker, this);
    }
}

void TrimuiHardware::shutdown() {
    if (!initialized_) return;
    initialized_ = false;

    if (has_motor_hw_) {
        stop_motor_ = true;
        if (motor_thread_.joinable()) {
            motor_thread_.join();
        }
        write_sysfs("/sys/class/gpio/gpio227/value", "0");
    }

    if (has_led_hw_) {
        // Restore original TRIMUI Brick LED behavior cleanly
        if (!orig_max_scale_.empty()) {
            write_sysfs("/sys/class/led_anim/max_scale", orig_max_scale_);
        }
        write_sysfs("/sys/class/led_anim/effect_enable", orig_effect_enable_.empty() ? "1" : orig_effect_enable_);
    }
}

void TrimuiHardware::motor_worker() {
    while (!stop_motor_) {
        std::vector<PulseStep> steps;
        {
            std::lock_guard<std::mutex> lk(motor_mtx_);
            if (!motor_queue_.empty()) {
                steps = std::move(motor_queue_.front());
                motor_queue_.pop();
            }
        }
        if (steps.empty()) {
            usleep(8000);
            continue;
        }
        for (const auto& s : steps) {
            if (stop_motor_) break;
            if (s.on_ms > 0) {
                write_sysfs("/sys/class/gpio/gpio227/value", "1");
                usleep(static_cast<useconds_t>(s.on_ms) * 1000);
                write_sysfs("/sys/class/gpio/gpio227/value", "0");
            }
            if (s.off_ms > 0 && !stop_motor_) {
                usleep(static_cast<useconds_t>(s.off_ms) * 1000);
            }
        }
        write_sysfs("/sys/class/gpio/gpio227/value", "0");
    }
    write_sysfs("/sys/class/gpio/gpio227/value", "0");
}

void TrimuiHardware::set_motor_voltage_mv(int mv) {
    if (mv < 1800) mv = 1800;
    if (mv > 3300) mv = 3300;
    motor_mv_ = mv;
    if (has_motor_hw_ && file_exists("/sys/class/motor/voltage")) {
        write_sysfs("/sys/class/motor/voltage", std::to_string(mv * 1000));
    }
}

void TrimuiHardware::rumble(HapticPattern pat) {
    if (!has_motor_hw_ || !haptics_enabled_ || stealth_) return;
    std::vector<PulseStep> seq;
    switch (pat) {
        case HapticPattern::Tick:
            seq = {{14, 0}};
            break;
        case HapticPattern::Confirm:
            seq = {{28, 0}};
            break;
        case HapticPattern::Double:
            seq = {{24, 55}, {28, 0}};
            break;
        case HapticPattern::Alert:
            seq = {{36, 48}, {36, 48}, {52, 0}};
            break;
        case HapticPattern::Nova:
            seq = {{70, 35}, {40, 0}};
            break;
    }
    std::lock_guard<std::mutex> lk(motor_mtx_);
    while (motor_queue_.size() > 2) motor_queue_.pop();
    motor_queue_.push(std::move(seq));
}

const char* TrimuiHardware::led_mode_name(LedMode m) {
    switch (m) {
        case LedMode::AiSync:       return "AI 状态联动";
        case LedMode::CyberRainbow: return "赛博流光彩虹";
        case LedMode::NebulaBreath: return "星云呼吸律动";
        case LedMode::NeuralPulse:  return "双核脉冲扫描";
        case LedMode::Off:          return "暗夜隐身关闭";
    }
    return "AI 状态联动";
}

void TrimuiHardware::set_led_mode(LedMode mode) {
    led_mode_ = mode;
    if (has_led_hw_) {
        write_sysfs("/sys/class/led_anim/effect_enable", "0");
    }
}

void TrimuiHardware::set_led_brightness(int scale_0_60) {
    if (scale_0_60 < 0) scale_0_60 = 0;
    if (scale_0_60 > 60) scale_0_60 = 60;
    led_brightness_ = scale_0_60;
    if (has_led_hw_ && !stealth_) {
        write_sysfs("/sys/class/led_anim/max_scale", std::to_string(led_brightness_));
    }
}

void TrimuiHardware::set_stealth(bool stealth) {
    if (stealth_ == stealth) return;
    stealth_ = stealth;
    if (has_led_hw_) {
        write_sysfs("/sys/class/led_anim/max_scale", stealth_ ? "0" : std::to_string(led_brightness_));
    }
}

void TrimuiHardware::flash_led(SDL_Color color, float duration_s) {
    flash_color_ = color;
    flash_until_ = SDL_GetTicks() / 1000.0 + duration_s;
}

void TrimuiHardware::update_leds(double now_s, const std::string& fleet_state, int activity, SDL_Color theme_accent) {
    if (now_s - last_led_push_ < 0.045) return; // ~22 Hz smooth hardware updates
    last_led_push_ = now_s;

    constexpr int NUM_LEDS = 22;
    SDL_Color leds[NUM_LEDS];

    bool off = stealth_ || led_mode_ == LedMode::Off || led_brightness_ <= 0;
    if (off) {
        for (int i = 0; i < NUM_LEDS; ++i) leds[i] = {0, 0, 0, 255};
    } else if (led_mode_ == LedMode::CyberRainbow) {
        for (int i = 0; i < NUM_LEDS; ++i) {
            float hue = std::fmod(now_s * 75.0f + i * (360.0f / NUM_LEDS), 360.0f);
            leds[i] = hsv_to_rgb(hue, 0.92f, 0.95f);
        }
    } else if (led_mode_ == LedMode::NebulaBreath) {
        float breath = 0.32f + 0.68f * (0.5f + 0.5f * std::sin(now_s * 2.4f));
        for (int i = 0; i < NUM_LEDS; ++i) {
            float h = custom_hue_ + std::sin(now_s * 1.1f + i * 0.28f) * 24.0f;
            leds[i] = hsv_to_rgb(h, 0.88f, breath);
        }
    } else if (led_mode_ == LedMode::NeuralPulse) {
        float pos = std::fmod(now_s * 12.0f, static_cast<float>(NUM_LEDS));
        for (int i = 0; i < NUM_LEDS; ++i) {
            float d = std::fabs(static_cast<float>(i) - pos);
            if (d > NUM_LEDS * 0.5f) d = NUM_LEDS - d;
            float glow = std::exp(-d * d * 0.35f);
            float v = 0.14f + 0.86f * glow;
            leds[i] = hsv_to_rgb(custom_hue_ + glow * 45.0f, 0.90f, v);
        }
    } else {
        // AiSync: reflects actual AI Fleet state & activity!
        SDL_Color base = theme_accent;
        float speed = 2.2f;
        if (fleet_state == "working") {
            base = {42, 245, 195, 255};
            speed = 4.5f + activity * 0.04f;
        } else if (fleet_state == "thinking") {
            base = {178, 128, 255, 255};
            speed = 3.2f;
        } else if (fleet_state == "waiting") {
            base = {255, 188, 52, 255};
            speed = 5.5f;
        } else if (fleet_state == "error") {
            base = {255, 68, 92, 255};
            speed = 8.0f;
        } else {
            base = theme_accent;
            speed = 1.6f;
        }
        for (int i = 0; i < NUM_LEDS; ++i) {
            float wave = 0.35f + 0.65f * (0.5f + 0.5f * std::sin(now_s * speed + i * 0.42f));
            leds[i] = {
                static_cast<uint8_t>(base.r * wave),
                static_cast<uint8_t>(base.g * wave),
                static_cast<uint8_t>(base.b * wave),
                255
            };
        }
    }

    // Transient flash overlay
    if (!stealth_ && now_s < flash_until_) {
        float t = static_cast<float>(flash_until_ - now_s) / 0.25f;
        if (t > 1.0f) t = 1.0f;
        for (int i = 0; i < NUM_LEDS; ++i) {
            leds[i] = lerp_color(leds[i], flash_color_, t * 0.85f);
        }
    }

    // Store 5 zone preview colors for UI Hardware Studio
    {
        std::lock_guard<std::mutex> lk(zone_mtx_);
        preview_zones_[0] = leds[0];   // Top M bar
        preview_zones_[1] = leds[5];   // L/R shoulders
        preview_zones_[2] = leds[10];  // F1
        preview_zones_[3] = leds[14];  // F2
        preview_zones_[4] = leds[19];  // Rear strip
    }

    if (has_led_hw_) {
        char buf[NUM_LEDS * 8 + 16];
        char* p = buf;
        for (int i = 0; i < NUM_LEDS; ++i) {
            p += std::snprintf(p, 10, "%02X%02X%02X%c", leds[i].r, leds[i].g, leds[i].b, (i + 1 < NUM_LEDS) ? ' ' : '\n');
        }
        write_sysfs("/sys/class/led_anim/frame_hex", buf);
    }
}

void TrimuiHardware::update_leds_voice(double now_s, const float bands[32], float level, bool thinking) {
    if (now_s - last_led_push_ < 0.035) return; // ~28 Hz responsive audio reactivity
    last_led_push_ = now_s;

    constexpr int NUM_LEDS = 22;
    SDL_Color leds[NUM_LEDS];
    bool off = stealth_ || led_brightness_ <= 0;

    if (off) {
        for (int i = 0; i < NUM_LEDS; ++i) leds[i] = {0, 0, 0, 255};
    } else if (thinking) {
        // Fast orbiting violet-cyan neural comet while AI is processing voice command
        float pos = std::fmod(now_s * 18.0f, static_cast<float>(NUM_LEDS));
        for (int i = 0; i < NUM_LEDS; ++i) {
            float d = std::fabs(static_cast<float>(i) - pos);
            if (d > NUM_LEDS * 0.5f) d = NUM_LEDS - d;
            float glow = std::exp(-d * d * 0.28f);
            leds[i] = hsv_to_rgb(205.0f + glow * 85.0f, 0.90f, 0.16f + 0.84f * glow);
        }
    } else {
        // Live audio-reactive 22-LED spectrum: cyan -> violet -> coral with loudness!
        for (int i = 0; i < NUM_LEDS; ++i) {
            int bi = (i * 28) / NUM_LEDS;
            float e = std::clamp(bands[bi] * 0.72f + level * 0.45f, 0.08f, 1.0f);
            float hue = 175.0f + e * 145.0f; // Cyan at quiet -> violet/coral at loud speech
            leds[i] = hsv_to_rgb(hue, 0.95f, e);
        }
    }

    {
        std::lock_guard<std::mutex> lk(zone_mtx_);
        preview_zones_[0] = leds[0];
        preview_zones_[1] = leds[5];
        preview_zones_[2] = leds[10];
        preview_zones_[3] = leds[14];
        preview_zones_[4] = leds[19];
    }

    if (has_led_hw_) {
        char buf[NUM_LEDS * 8 + 16];
        char* p = buf;
        for (int i = 0; i < NUM_LEDS; ++i) {
            p += std::snprintf(p, 10, "%02X%02X%02X%c", leds[i].r, leds[i].g, leds[i].b, (i + 1 < NUM_LEDS) ? ' ' : '\n');
        }
        write_sysfs("/sys/class/led_anim/frame_hex", buf);
    }
}

void TrimuiHardware::get_zone_preview(SDL_Color out_zones[5]) const {
    std::lock_guard<std::mutex> lk(zone_mtx_);
    for (int i = 0; i < 5; ++i) out_zones[i] = preview_zones_[i];
}

bool TrimuiHardware::poll_fn_switch() {
    // On TRIMUI Brick, gpio243 is active-low (1 = normal/off, 0 = Fn switch engaged)
    if (!file_exists("/sys/class/gpio/gpio243/value")) return false;
    return read_sysfs("/sys/class/gpio/gpio243/value") == "0";
}

std::string TrimuiHardware::cycle_governor() {
    const char* gov_path = "/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor";
    if (!file_exists(gov_path)) return "desktop";
    std::string cur = read_sysfs(gov_path);
    std::string next = "performance";
    if (cur == "performance") next = "powersave";
    else if (cur == "powersave") next = "ondemand";
    else next = "performance";
    write_sysfs(gov_path, next);
    return read_sysfs(gov_path);
}

void TrimuiHardware::poll_sensors(LocalHwState& out) {
    // Battery
    std::string cap = read_sysfs("/sys/class/power_supply/axp2202-battery/capacity");
    if (!cap.empty()) out.battery_pct = std::atoi(cap.c_str());
    std::string volt = read_sysfs("/sys/class/power_supply/axp2202-battery/voltage_now");
    if (!volt.empty()) out.battery_v = std::atof(volt.c_str()) / 1000000.0f;
    std::string st = read_sysfs("/sys/class/power_supply/axp2202-battery/status");
    if (!st.empty()) out.battery_status = st;

    // Thermal zones
    auto read_temp = [](const char* path, float fallback) -> float {
        std::string s = read_sysfs(path);
        if (s.empty()) return fallback;
        float v = std::atof(s.c_str());
        return (v > 200.0f) ? (v / 1000.0f) : v;
    };
    out.temp_cpu = read_temp("/sys/class/thermal/thermal_zone0/temp", out.temp_cpu);
    out.temp_gpu = read_temp("/sys/class/thermal/thermal_zone1/temp", out.temp_gpu);
    out.temp_ddr = read_temp("/sys/class/thermal/thermal_zone2/temp", out.temp_ddr);
    out.temp_bat = read_temp("/sys/class/thermal/thermal_zone3/temp", out.temp_bat);

    // CPU freq & governor
    std::string freq = read_sysfs("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq");
    if (!freq.empty()) out.cpu_mhz = std::atoi(freq.c_str()) / 1000;
    std::string gov = read_sysfs("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor");
    if (!gov.empty()) out.governor = gov;

    // UDISK free space
    struct statvfs vfs{};
    const char* disk_path = file_exists("/mnt/UDISK") ? "/mnt/UDISK" : "/";
    if (statvfs(disk_path, &vfs) == 0) {
        uint64_t avail = static_cast<uint64_t>(vfs.f_bavail) * vfs.f_frsize;
        out.udisk_free_mb = static_cast<int>(avail / (1024 * 1024));
    }

    // Wi-Fi IP
    out.wifi_ip = "离线";
    struct ifaddrs* ifaddr = nullptr;
    if (getifaddrs(&ifaddr) == 0) {
        for (auto* ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next) {
            if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
            std::string ifn = ifa->ifa_name ? ifa->ifa_name : "";
            if (ifn == "lo") continue;
            char ipbuf[INET_ADDRSTRLEN]{};
            auto* sin = reinterpret_cast<struct sockaddr_in*>(ifa->ifa_addr);
            if (inet_ntop(AF_INET, &sin->sin_addr, ipbuf, sizeof(ipbuf))) {
                out.wifi_ip = ipbuf;
                if (ifn.rfind("wlan", 0) == 0 || ifn.rfind("wl", 0) == 0) break;
            }
        }
        freeifaddrs(ifaddr);
    }

    out.fn_switch = poll_fn_switch();
}

} // namespace aether
