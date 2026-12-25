#pragma once

#include "app_state.hpp"
#include "audio.hpp"
#include "gfx.hpp"
#include "hw_trimui.hpp"
#include <vector>

namespace aether {

class NeuralBreakerGame {
public:
    NeuralBreakerGame();

    void reset();
    void set_best_score(int s) { if (s > best_score_) best_score_ = s; }
    int best_score() const { return best_score_; }
    int score() const { return score_; }
    bool is_game_over() const { return game_over_; }

    void update(float dt, float stick_x, float stick_y, int dpad_rot,
                bool fire_pressed, bool nova_pressed, bool dash_pressed,
                TrimuiHardware& hw, SynthAudio& audio);

    void render(Gfx& gfx, const Theme& th, int x, int y, int w, int h,
                const TelemetrySnapshot& net, double now_s);

private:
    struct Threat {
        float x, y;
        float vx, vy;
        float r;
        int hp;
        int kind; // 0=glitch(cyan), 1=spike(amber), 2=corrupter(magenta), 3=data_orb(green bonus!)
        float spin;
    };
    struct Bolt {
        float x, y, vx, vy;
        float life;
    };
    struct Particle {
        float x, y, vx, vy;
        float life, max_life;
        SDL_Color col;
        float r;
    };
    struct WaveRing {
        float r, max_r;
        float life, max_life;
        SDL_Color col;
    };

    void spawn_burst(float x, float y, SDL_Color col, int count, float speed);
    void spawn_threat();
    float next_rand();

    float shield_angle_ = -1.5708f; // radians
    float shield_arc_ = 1.05f;      // ~60 deg arc
    float shield_radius_ = 74.0f;
    float fire_cd_ = 0.0f;
    float spawn_timer_ = 0.6f;
    float elapsed_ = 0.0f;
    float shake_ = 0.0f;

    int hp_ = 5;
    int max_hp_ = 5;
    int score_ = 0;
    int best_score_ = 0;
    int combo_ = 1;
    float combo_timer_ = 0.0f;
    float emp_charge_ = 55.0f; // 0..100
    int wave_ = 1;
    bool game_over_ = false;
    bool paused_ = false;

    uint32_t rng_ = 0x51A7BEEFu;
    std::vector<Threat> threats_;
    std::vector<Bolt> bolts_;
    std::vector<Particle> particles_;
    std::vector<WaveRing> rings_;
};

} // namespace aether
