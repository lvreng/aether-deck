#pragma once

#include "app_state.hpp"
#include "audio.hpp"
#include "game_breaker.hpp"
#include "gfx.hpp"
#include "hw_trimui.hpp"
#include "net_client.hpp"
#include "voice.hpp"
#include <deque>
#include <string>
#include <vector>

namespace aether {

enum class ButtonEvent {
    Up, Down, Left, Right,
    A, B, X, Y,
    L1, R1, L2, R2,
    Select, Start, Menu
};

struct HeldState {
    bool up = false, down = false, left = false, right = false;
    bool l2 = false, r2 = false;
    bool a = false, b = false, x = false, y = false;
    bool select = false, start = false;
    float stick_x = 0.0f, stick_y = 0.0f;
};

class AetherApp {
public:
    AetherApp(Gfx& gfx, TrimuiHardware& hw, SynthAudio& audio, NetClient& net);

    void load_config(const std::string& path);
    void save_config(const std::string& path) const;

    void on_button(ButtonEvent ev, double now_s);
    void on_voice_hold_begin(double now_s);
    void on_voice_hold_end(double now_s);
    void update(float dt, double now_s, const HeldState& held);
    void render(double now_s);

    bool should_quit() const { return quit_; }
    bool is_chat_open() const { return chat_open_ && !overlay_open_ && voice_phase_ == VoiceHudPhase::Idle; }
    void request_quit() { quit_ = true; }
    std::string status_summary() const;

private:
    struct CoreWave {
        float r, max_r, life, max_life;
        SDL_Color col;
    };
    struct Star {
        float x, y, z, speed;
    };

    void switch_deck(int next, double now_s);
    void push_toast(bool ok, const std::string& title, const std::string& detail, double now_s);
    void add_cmd_history(const std::string& title, bool ok);
    void trigger_macro(int idx, double now_s);
    void handle_remote_ctrl(const RemoteCtrlCmd& c, double now_s);

    // Rendering helpers
    void render_header(const Theme& th, double now_s);
    void render_footer(const Theme& th);
    void render_deck_hub(const Theme& th, int ox, double now_s);
    void render_deck_agents(const Theme& th, int ox, double now_s);
    void render_deck_cluster(const Theme& th, int ox, double now_s);
    void render_deck_macros(const Theme& th, int ox, double now_s);
    void render_deck_lab(const Theme& th, int ox, double now_s);
    void render_lab_hw_studio(const Theme& th, int x, int y, int w, int h, double now_s);
    void render_lab_zen_clock(const Theme& th, int x, int y, int w, int h, double now_s);
    void render_overlay(const Theme& th, double now_s);
    void render_voice_hud(const Theme& th, double now_s);
    void render_fullscreen_chat(const Theme& th, double now_s);
    void render_toast(const Theme& th, double now_s);

    struct ChatBlock {
        bool is_user = false;
        std::string time;
        std::vector<std::string> lines;
        int y_top = 0;
        int height = 0;
    };

    void open_fullscreen_chat(const AgentInfo& ag, double now_s);
    void rebuild_preview_layout();
    void rebuild_full_chat_layout(bool jump_to_bottom);

    void render_neural_core(const Theme& th, int x, int y, int w, int h, double now_s);

    Gfx& gfx_;
    TrimuiHardware& hw_;
    SynthAudio& audio_;
    NetClient& net_;
    NeuralBreakerGame game_;
    VoiceEngine voice_;

    enum class VoiceHudPhase { Idle, Listening, Finalizing, Confirm, Running, Result };
    VoiceHudPhase voice_phase_ = VoiceHudPhase::Idle;
    int voice_seq_ = 0;
    int voice_target_idx_ = 0;
    int voice_target_scroll_ = 0;
    int voice_reply_scroll_ = 0;
    int voice_reply_total_lines_ = 0;
    bool voice_locked_mode_ = false; // true when triggered from Deck 1 or follow-up from open Reply HUD
    std::string voice_locked_id_;
    std::string voice_locked_title_;
    bool voice_has_local_hint_ = false;
    float voice_hud_anim_ = 0.0f;
    double voice_phase_time_ = 0.0;
    bool voice_ok_ = true;
    std::string voice_text_;
    std::string voice_route_;
    std::string voice_reply_;
    VoiceVisualState voice_vis_;

    bool quit_ = false;
    int deck_ = 0; // 0..4
    float deck_anim_x_ = 0.0f;
    float tab_pill_x_ = 0.0f;
    int theme_idx_ = 0;

    // Hub 3D Neural Core state
    int viz_mode_ = 0; // 0=Orbital Core, 1=Wave Matrix, 2=Radar Scan, 3=Pulse Rings
    float core_rot_x_ = 0.35f;
    float core_rot_y_ = 0.25f;
    float core_vel_x_ = 0.0f;
    float core_vel_y_ = 0.45f;
    std::vector<CoreWave> core_waves_;
    std::vector<Star> stars_;

    // Deck 1: Agents + On-Demand Preview Cache
    int agent_sel_ = 0;
    int agent_scroll_ = 0;
    std::string pinned_agent_id_;
    std::string preview_req_cid_;
    std::string preview_loaded_cid_;
    double preview_select_time_ = 0.0;
    double preview_last_fetch_ = 0.0;
    std::vector<ChatMsg> preview_msgs_;
    std::vector<ChatBlock> preview_blocks_;

    // Full-Screen Conversation Reader (on-demand loaded, pre-laid-out, viewport-culled 60fps)
    bool chat_open_ = false;
    bool chat_loading_ = false;
    std::string chat_cid_;
    std::string chat_title_;
    std::string chat_state_;
    int chat_steps_ = 0;
    double chat_last_fetch_ = 0.0;
    std::vector<ChatMsg> chat_msgs_;
    std::vector<ChatBlock> chat_blocks_;
    int chat_total_h_ = 0;
    float chat_scroll_y_ = 0.0f;
    float chat_target_y_ = 0.0f;

    // Deck 2: Cluster
    int node_sel_ = 0;

    // Deck 3: Stream Deck 3x3
    int macro_sel_ = 0;
    float macro_press_[9] = {};
    std::deque<CmdHistoryItem> cmd_history_;

    // Deck 4: Lab sub-mode (0=Game, 1=HW Studio, 2=Zen Clock)
    int lab_sub_ = 0;
    int studio_sel_ = 0;     // 0=Mode, 1=Hue, 2=Bright, 3=MotorV, 4=TestPattern
    int studio_pat_idx_ = 0; // 0..3

    // START Overlay
    bool overlay_open_ = false;
    int overlay_sel_ = 0;

    // Pomodoro 25m timer
    bool pomo_running_ = false;
    float pomo_remaining_ = 25.0f * 60.0f;
    float pomo_total_ = 25.0f * 60.0f;

    // Telemetry + Local HW + History sparklines
    TelemetrySnapshot snap_;
    LocalHwState local_hw_;
    double last_sensor_poll_ = -10.0;
    double last_history_sample_ = -10.0;
    std::vector<float> gpu_hist_;
    std::vector<float> cpu_hist_;
    std::string prev_fleet_state_ = "standby";
    bool prev_fn_switch_ = false;

    // Toast
    ToastMessage toast_;
    bool has_toast_ = false;
    std::string config_path_;
};

} // namespace aether
