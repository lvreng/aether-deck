#pragma once

#include "app_state.hpp"
#include <atomic>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

namespace aether {

enum class LedMode : int {
    AiSync = 0,     // Linked to live AI fleet state
    CyberRainbow,   // Smooth flowing 22-LED rainbow wave
    NebulaBreath,   // Smooth breathing around custom hue
    NeuralPulse,    // Rhythmic twin-beat scanner
    Off             // Stealth off
};

enum class HapticPattern : int {
    Tick = 0,       // 14ms crisp UI tick
    Confirm,        // 28ms tactile press
    Double,         // Double pulse (completion / toggle)
    Alert,          // Triple pulse (warning / game hit)
    Nova            // Heavy EMP burst
};

class TrimuiHardware {
public:
    TrimuiHardware() = default;
    ~TrimuiHardware();

    void init();
    void shutdown();

    // Sensors (call periodically, e.g. every 1s)
    void poll_sensors(LocalHwState& out);
    bool poll_fn_switch();

    // CPU Governor cycling
    std::string cycle_governor();

    // Haptics
    void set_haptics_enabled(bool enabled) { haptics_enabled_ = enabled; }
    bool haptics_enabled() const { return haptics_enabled_; }
    void set_motor_voltage_mv(int mv);
    int motor_voltage_mv() const { return motor_mv_; }
    void rumble(HapticPattern pat);

    // 22-LED RGB controller
    void set_led_mode(LedMode mode);
    LedMode led_mode() const { return led_mode_; }
    static const char* led_mode_name(LedMode m);

    void set_led_brightness(int scale_0_60);
    int led_brightness() const { return led_brightness_; }

    void set_custom_hue(float hue_deg) { custom_hue_ = hue_deg; }
    float custom_hue() const { return custom_hue_; }

    void set_stealth(bool stealth);
    bool stealth() const { return stealth_; }

    // Trigger short transient flash across LEDs (e.g. button press, game hit, EMP)
    void flash_led(SDL_Color color, float duration_s = 0.25f);

    // Update 22-LED frame at ~20Hz from main loop
    void update_leds(double now_s, const std::string& fleet_state, int activity, SDL_Color theme_accent);

    // Voice-reactive 22-LED voiceprint spectrum mode (while holding L2 or AI thinking)
    void update_leds_voice(double now_s, const float bands[32], float level, bool thinking);

    // Read current preview colors for the 5 visual zones (M, LR, F1, F2, REAR)
    void get_zone_preview(SDL_Color out_zones[5]) const;

    bool has_led_hw() const { return has_led_hw_; }
    bool has_motor_hw() const { return has_motor_hw_; }

private:
    struct PulseStep {
        int on_ms;
        int off_ms;
    };

    void motor_worker();
    static bool write_sysfs(const std::string& path, const std::string& val);
    static std::string read_sysfs(const std::string& path);

    bool initialized_ = false;
    bool has_led_hw_ = false;
    bool has_motor_hw_ = false;

    // Saved original LED state for clean restore
    std::string orig_effect_enable_;
    std::string orig_max_scale_;

    std::atomic<bool> haptics_enabled_{true};
    std::atomic<int> motor_mv_{2800};
    std::atomic<bool> stop_motor_{false};
    std::thread motor_thread_;
    std::mutex motor_mtx_;
    std::queue<std::vector<PulseStep>> motor_queue_;

    LedMode led_mode_ = LedMode::AiSync;
    int led_brightness_ = 28; // 0..60
    float custom_hue_ = 172.0f;
    bool stealth_ = false;

    SDL_Color flash_color_{56, 242, 214, 255};
    double flash_until_ = 0.0;
    double last_led_push_ = 0.0;

    mutable std::mutex zone_mtx_;
    SDL_Color preview_zones_[5] = {
        {56,242,214,255},{96,165,250,255},{56,242,214,255},{96,165,250,255},{56,242,214,255}
    };
};

} // namespace aether
