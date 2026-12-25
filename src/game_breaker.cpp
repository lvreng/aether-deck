#include "game_breaker.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace aether {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

float angle_diff(float a, float b) {
    float d = std::fmod(a - b + kPi, kTwoPi);
    if (d < 0.0f) d += kTwoPi;
    return d - kPi;
}
} // namespace

NeuralBreakerGame::NeuralBreakerGame() {
    reset();
}

void NeuralBreakerGame::reset() {
    shield_angle_ = -kPi * 0.5f;
    fire_cd_ = 0.0f;
    spawn_timer_ = 0.45f;
    elapsed_ = 0.0f;
    shake_ = 0.0f;
    hp_ = max_hp_;
    score_ = 0;
    combo_ = 1;
    combo_timer_ = 0.0f;
    emp_charge_ = 60.0f;
    wave_ = 1;
    game_over_ = false;
    paused_ = false;
    threats_.clear();
    bolts_.clear();
    particles_.clear();
    rings_.clear();
    rings_.push_back({16.0f, 240.0f, 0.55f, 0.55f, {56, 242, 214, 255}});
}

float NeuralBreakerGame::next_rand() {
    rng_ = rng_ * 1664525u + 1013904223u;
    return static_cast<float>((rng_ >> 8) & 0xFFFFFF) / static_cast<float>(0x1000000);
}

void NeuralBreakerGame::spawn_burst(float x, float y, SDL_Color col, int count, float speed) {
    for (int i = 0; i < count; ++i) {
        if (particles_.size() > 140) break;
        float a = next_rand() * kTwoPi;
        float sp = speed * (0.35f + next_rand() * 0.85f);
        float ml = 0.25f + next_rand() * 0.35f;
        particles_.push_back({x, y, std::cos(a) * sp, std::sin(a) * sp, ml, ml, col, 2.5f + next_rand() * 3.0f});
    }
}

void NeuralBreakerGame::spawn_threat() {
    float ang = next_rand() * kTwoPi;
    float dist = 340.0f;
    float px = std::cos(ang) * dist;
    float py = std::sin(ang) * dist;

    float rroll = next_rand();
    int kind = 0;
    float speed = 95.0f + wave_ * 11.0f;
    int hp = 1;
    float rad = 11.0f;
    if (rroll < 0.14f) {
        kind = 3; // Green bonus data orb!
        speed = 88.0f + wave_ * 6.0f;
        rad = 10.0f;
    } else if (rroll < 0.38f && wave_ >= 2) {
        kind = 1; // Fast amber spike
        speed = 135.0f + wave_ * 13.0f;
        rad = 9.0f;
    } else if (rroll < 0.54f && wave_ >= 3) {
        kind = 2; // Heavy magenta corrupter
        speed = 72.0f + wave_ * 7.0f;
        hp = 2;
        rad = 15.0f;
    }

    float nx = -px / dist;
    float ny = -py / dist;
    threats_.push_back({px, py, nx * speed, ny * speed, rad, hp, kind, 0.0f});
}

void NeuralBreakerGame::update(float dt, float stick_x, float stick_y, int dpad_rot,
                               bool fire_pressed, bool nova_pressed, bool dash_pressed,
                               TrimuiHardware& hw, SynthAudio& audio) {
    if (game_over_) {
        if (fire_pressed) {
            reset();
            audio.play(SfxType::Confirm);
            hw.rumble(HapticPattern::Confirm);
        }
        return;
    }

    if (dash_pressed) {
        // Flip shield 180 degrees instantaneously! (Super fun tactical move!)
        shield_angle_ += kPi;
        rings_.push_back({shield_radius_, shield_radius_ + 36.0f, 0.22f, 0.22f, {96, 165, 250, 255}});
        audio.play(SfxType::NavTick);
        hw.rumble(HapticPattern::Tick);
    }

    elapsed_ += dt;
    wave_ = 1 + static_cast<int>(elapsed_ / 14.0f);
    if (shake_ > 0.0f) shake_ = std::max(0.0f, shake_ - dt * 28.0f);
    if (fire_cd_ > 0.0f) fire_cd_ -= dt;
    if (combo_timer_ > 0.0f) {
        combo_timer_ -= dt;
        if (combo_timer_ <= 0.0f) combo_ = 1;
    }

    // Responsive 360-degree aiming: Analog Stick OR D-Pad directional/rotational
    float mag = std::sqrt(stick_x * stick_x + stick_y * stick_y);
    if (mag > 0.28f) {
        float target = std::atan2(stick_y, stick_x);
        float d = angle_diff(target, shield_angle_);
        shield_angle_ += d * std::min(1.0f, dt * 16.0f);
    } else if (dpad_rot != 0) {
        shield_angle_ += static_cast<float>(dpad_rot) * 5.2f * dt;
    }

    // Fire plasma bolt along shield normal
    if (fire_pressed && fire_cd_ <= 0.0f) {
        fire_cd_ = 0.16f;
        float c = std::cos(shield_angle_), s = std::sin(shield_angle_);
        bolts_.push_back({c * (shield_radius_ + 10.0f), s * (shield_radius_ + 10.0f), c * 460.0f, s * 460.0f, 0.9f});
        audio.play(SfxType::Laser);
        hw.rumble(HapticPattern::Tick);
    }

    // EMP Nova (Y button) when charge >= 100
    if (nova_pressed && emp_charge_ >= 100.0f) {
        emp_charge_ = 0.0f;
        shake_ = 10.0f;
        rings_.push_back({30.0f, 360.0f, 0.55f, 0.55f, {192, 132, 252, 255}});
        rings_.push_back({20.0f, 300.0f, 0.45f, 0.45f, {56, 242, 214, 255}});
        audio.play(SfxType::Nova);
        hw.rumble(HapticPattern::Nova);
        hw.flash_led({192, 132, 252, 255}, 0.35f);
        for (const auto& t : threats_) {
            if (t.kind != 3) {
                score_ += 40 * combo_;
                spawn_burst(t.x, t.y, {192, 132, 252, 255}, 10, 180.0f);
            }
        }
        threats_.erase(std::remove_if(threats_.begin(), threats_.end(),
                                      [](const Threat& t) { return t.kind != 3; }),
                       threats_.end());
        if (score_ > best_score_) best_score_ = score_;
    }

    // Spawner
    spawn_timer_ -= dt;
    if (spawn_timer_ <= 0.0f) {
        spawn_threat();
        float base = std::max(0.36f, 1.18f - wave_ * 0.08f);
        spawn_timer_ = base * (0.75f + next_rand() * 0.5f);
    }

    // Update bolts
    for (auto& b : bolts_) {
        b.x += b.vx * dt;
        b.y += b.vy * dt;
        b.life -= dt;
    }
    bolts_.erase(std::remove_if(bolts_.begin(), bolts_.end(),
                                [](const Bolt& b) { return b.life <= 0.0f; }),
                 bolts_.end());

    // Update threats & collisions
    for (size_t i = 0; i < threats_.size();) {
        auto& t = threats_[i];
        t.x += t.vx * dt;
        t.y += t.vy * dt;
        t.spin += dt * 4.0f;

        float dist = std::sqrt(t.x * t.x + t.y * t.y);
        float ang = std::atan2(t.y, t.x);
        bool destroyed = false;

        // Check bolt hits (don't destroy green bonus orbs with bolts!)
        if (t.kind != 3) {
            for (auto& b : bolts_) {
                if (b.life <= 0.0f) continue;
                float dx = t.x - b.x, dy = t.y - b.y;
                if (dx * dx + dy * dy < (t.r + 9.0f) * (t.r + 9.0f)) {
                    b.life = 0.0f;
                    t.hp -= 1;
                    if (t.hp <= 0) {
                        destroyed = true;
                        score_ += (t.kind == 2 ? 60 : 30) * combo_;
                        combo_ = std::min(8, combo_ + 1);
                        combo_timer_ = 3.2f;
                        emp_charge_ = std::min(100.0f, emp_charge_ + 9.0f);
                        spawn_burst(t.x, t.y, {56, 242, 214, 255}, 12, 160.0f);
                        audio.play(SfxType::Deflect);
                        hw.flash_led({56, 242, 214, 255}, 0.12f);
                    } else {
                        spawn_burst(t.x, t.y, {244, 114, 182, 255}, 6, 110.0f);
                        audio.play(SfxType::NavTick);
                    }
                    break;
                }
            }
        }

        // Check orbital shield deflection
        if (!destroyed && std::fabs(dist - shield_radius_) < (t.r + 8.0f)) {
            if (std::fabs(angle_diff(ang, shield_angle_)) <= shield_arc_ * 0.56f) {
                destroyed = true;
                if (t.kind == 3) {
                    // Caught green bonus orb with shield! Extra score + EMP!
                    score_ += 80 * combo_;
                    emp_charge_ = std::min(100.0f, emp_charge_ + 22.0f);
                    spawn_burst(t.x, t.y, {74, 222, 128, 255}, 14, 170.0f);
                    audio.play(SfxType::Confirm);
                    hw.rumble(HapticPattern::Double);
                    hw.flash_led({74, 222, 128, 255}, 0.18f);
                } else {
                    score_ += 25 * combo_;
                    combo_ = std::min(8, combo_ + 1);
                    combo_timer_ = 3.2f;
                    emp_charge_ = std::min(100.0f, emp_charge_ + 12.0f);
                    spawn_burst(t.x, t.y, {96, 165, 250, 255}, 12, 160.0f);
                    audio.play(SfxType::Deflect);
                    hw.rumble(HapticPattern::Tick);
                    hw.flash_led({96, 165, 250, 255}, 0.14f);
                }
            }
        }

        // Check core hit
        if (!destroyed && dist < 34.0f + t.r) {
            destroyed = true;
            if (t.kind == 3) {
                // Green orb heals or boosts core!
                if (hp_ < max_hp_) ++hp_;
                score_ += 50;
                emp_charge_ = std::min(100.0f, emp_charge_ + 18.0f);
                spawn_burst(0, 0, {74, 222, 128, 255}, 14, 150.0f);
                audio.play(SfxType::Chime);
            } else {
                hp_ -= 1;
                combo_ = 1;
                shake_ = 12.0f;
                spawn_burst(t.x, t.y, {251, 113, 133, 255}, 18, 200.0f);
                rings_.push_back({24.0f, 160.0f, 0.35f, 0.35f, {251, 113, 133, 255}});
                audio.play(SfxType::Alert);
                hw.rumble(HapticPattern::Alert);
                hw.flash_led({255, 64, 92, 255}, 0.25f);
                if (hp_ <= 0) {
                    game_over_ = true;
                    if (score_ > best_score_) best_score_ = score_;
                }
            }
        }

        if (destroyed) {
            if (score_ > best_score_) best_score_ = score_;
            threats_.erase(threats_.begin() + static_cast<ptrdiff_t>(i));
        } else {
            ++i;
        }
    }

    // Particles & Rings
    for (auto& p : particles_) {
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        p.vx *= 0.94f;
        p.vy *= 0.94f;
        p.life -= dt;
    }
    particles_.erase(std::remove_if(particles_.begin(), particles_.end(),
                                    [](const Particle& p) { return p.life <= 0.0f; }),
                     particles_.end());

    for (auto& r : rings_) {
        r.life -= dt;
        float u = 1.0f - (r.life / r.max_life);
        r.r = 20.0f + (r.max_r - 20.0f) * u;
    }
    rings_.erase(std::remove_if(rings_.begin(), rings_.end(),
                                [](const WaveRing& r) { return r.life <= 0.0f; }),
                 rings_.end());
}

void NeuralBreakerGame::render(Gfx& gfx, const Theme& th, int x, int y, int w, int h,
                               const TelemetrySnapshot& net, double now_s) {
    gfx.draw_card(x, y, w, h, 18, th, false);

    float sx = (shake_ > 0.1f) ? (std::sin(now_s * 70.0) * shake_) : 0.0f;
    float sy = (shake_ > 0.1f) ? (std::cos(now_s * 62.0) * shake_) : 0.0f;
    float cx = x + w * 0.5f + sx;
    float cy = y + h * 0.52f + sy;

    // Radar concentric rings
    SDL_Color grid_c{th.border.r, th.border.g, th.border.b, th.light ? (uint8_t)90 : (uint8_t)65};
    gfx.stroke_circle(cx, cy, 74.0f, 1.5f, grid_c);
    gfx.stroke_circle(cx, cy, 155.0f, 1.5f, grid_c);
    gfx.stroke_circle(cx, cy, 235.0f, 1.5f, grid_c);

    // Expanding shockwaves
    for (const auto& r : rings_) {
        float a = std::clamp(r.life / r.max_life, 0.0f, 1.0f);
        SDL_Color rc = r.col;
        rc.a = static_cast<uint8_t>(a * 210);
        gfx.stroke_circle(cx, cy, r.r, 3.5f, rc);
    }

    // Central AI Core
    float pulse = 28.0f + std::sin(now_s * 5.0) * 3.0f;
    if (!th.light) gfx.draw_glow(cx, cy, 78.0f, th.accent, 65);
    gfx.fill_circle(cx, cy, pulse, th.accent);
    gfx.fill_circle(cx, cy, pulse * 0.55f, th.panel);
    gfx.fill_circle(cx, cy, 7.0f, th.accent2);

    // Orbital Shield Arc + Turret
    float deg_center = shield_angle_ * (180.0f / kPi);
    float deg_span = shield_arc_ * (180.0f / kPi);
    if (!th.light) {
        float tx = cx + std::cos(shield_angle_) * shield_radius_;
        float ty = cy + std::sin(shield_angle_) * shield_radius_;
        gfx.draw_glow(tx, ty, 44.0f, th.accent, 75);
    }
    gfx.draw_arc(cx, cy, shield_radius_, 8.5f, deg_center - deg_span * 0.5f, deg_span, th.accent);
    // Turret muzzle tip & faint laser aim line
    float mx = cx + std::cos(shield_angle_) * (shield_radius_ + 11.0f);
    float my = cy + std::sin(shield_angle_) * (shield_radius_ + 11.0f);
    gfx.draw_thick_line(mx, my, cx + std::cos(shield_angle_) * 230.0f, cy + std::sin(shield_angle_) * 230.0f,
                        1.4f, {th.accent.r, th.accent.g, th.accent.b, 58});
    gfx.fill_circle(mx, my, 5.5f, th.text);

    // Plasma Bolts
    for (const auto& b : bolts_) {
        float bx = cx + b.x, by = cy + b.y;
        gfx.draw_thick_line(bx - b.vx * 0.025f, by - b.vy * 0.025f, bx, by, 4.0f, th.accent);
        gfx.fill_circle(bx, by, 4.5f, th.text);
    }

    // Threats (with glowing motion trails & crisp cores)
    for (const auto& t : threats_) {
        float tx = cx + t.x, ty = cy + t.y;
        if (tx < x + 16 || tx > x + w - 16 || ty < y + 16 || ty > y + h - 16) continue;
        SDL_Color tc = th.accent2;
        if (t.kind == 1) tc = th.warn;
        else if (t.kind == 2) tc = th.danger;
        else if (t.kind == 3) tc = th.ok;

        gfx.draw_thick_line(tx - t.vx * 0.14f, ty - t.vy * 0.14f, tx, ty, 3.0f, {tc.r, tc.g, tc.b, 110});
        if (!th.light) gfx.draw_glow(tx, ty, t.r * 2.5f, tc, 62);
        gfx.fill_circle(tx, ty, t.r, tc);
        gfx.fill_circle(tx, ty, t.r * 0.42f, th.text);
        if (t.kind == 2) {
            gfx.stroke_circle(tx, ty, t.r + 4.0f, 2.0f, th.text);
        } else if (t.kind == 3) {
            gfx.stroke_circle(tx, ty, t.r + 5.0f, 1.8f, th.ok);
        }
    }

    // Particles
    for (const auto& p : particles_) {
        float px = cx + p.x, py = cy + p.y;
        if (px < x + 8 || px > x + w - 8 || py < y + 8 || py > y + h - 8) continue;
        SDL_Color pc = p.col;
        pc.a = static_cast<uint8_t>(std::clamp(p.life / p.max_life, 0.0f, 1.0f) * 255.0f);
        gfx.fill_circle(px, py, p.r, pc);
    }

    // HUD Corners
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%06d", score_);
    gfx.draw_text("NEURAL BREAKER · 脉冲护盾", x + 22, y + 16, 17, FontRole::Display, th.accent);
    gfx.draw_text("SCORE", x + 22, y + 48, 12, FontRole::Body, th.text_muted);
    gfx.draw_text(buf, x + 22, y + 64, 30, FontRole::Display, th.text);

    std::snprintf(buf, sizeof(buf), "BEST %06d  ·  WAVE %d  ·  x%d", best_score_, wave_, combo_);
    gfx.draw_text(buf, x + 22, y + 102, 13, FontRole::Body, combo_ > 1 ? th.warn : th.text_dim);

    // Top-right Core HP & EMP Charge
    gfx.draw_text("核心完整度", x + w - 22, y + 18, 13, FontRole::Body, th.text_dim, Align::Right);
    for (int i = 0; i < max_hp_; ++i) {
        int bx = x + w - 22 - (max_hp_ - i) * 26;
        SDL_Color hc = (i < hp_) ? th.ok : SDL_Color{th.border.r, th.border.g, th.border.b, 90};
        gfx.fill_rounded_rect(bx, y + 40, 20, 10, 4, hc);
    }
    gfx.draw_text(emp_charge_ >= 100.0f ? "EMP 核爆就绪 [按 Y 释放!]" : "EMP 充能",
                  x + w - 22, y + 60, 13, FontRole::Body, emp_charge_ >= 100.0f ? th.accent : th.text_dim, Align::Right);
    gfx.draw_progress_bar(x + w - 192, y + 82, 170, 10, emp_charge_ / 100.0f,
                          emp_charge_ >= 100.0f ? th.warn : th.accent2, th);

    // Bottom-left live AI Monitor pill while gaming!
    std::string live_str = net.connected
        ? ("后台实时监听: " + net.fleet_state + " · GPU " + std::to_string(net.host.gpu_util) + "%")
        : "后台监听: 离线独立模式";
    gfx.draw_pill_badge(x + 20, y + h - 42, live_str, 12,
                        th.light ? SDL_Color{226, 234, 246, 230} : SDL_Color{18, 28, 48, 220}, th.text_dim);

    // Bottom-right controls legend
    gfx.draw_text("方向/摇杆 旋转护盾 · [A] 激光 · [B] 180°闪避 · [Y] EMP核爆",
                  x + w - 20, y + h - 36, 13, FontRole::Body, th.text_dim, Align::Right);

    if (game_over_) {
        gfx.fill_rounded_rect(x + w / 2 - 200, y + h / 2 - 85, 400, 170, 18,
                              th.light ? SDL_Color{255, 255, 255, 242} : SDL_Color{10, 16, 30, 240});
        gfx.stroke_rounded_rect(x + w / 2 - 200, y + h / 2 - 85, 400, 170, 18, th.danger, 2);
        gfx.draw_text("核心过载 · SIMULATION OVER", x + w / 2, y + h / 2 - 58, 22, FontRole::Display, th.danger, Align::Center);
        std::snprintf(buf, sizeof(buf), "本次得分 %d  |  历史最高 %d", score_, best_score_);
        gfx.draw_text(buf, x + w / 2, y + h / 2 - 14, 17, FontRole::Body, th.text, Align::Center);
        gfx.draw_text("按下 [A] 键立即重启脉冲防守", x + w / 2, y + h / 2 + 30, 16, FontRole::Display, th.accent, Align::Center);
    }
}

} // namespace aether
