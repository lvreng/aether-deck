#include "app_state.hpp"
#include "audio.hpp"
#include "decks.hpp"
#include "gfx.hpp"
#include "hw_trimui.hpp"
#include "net_client.hpp"

#include <SDL2/SDL.h>
#include <atomic>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {
std::atomic<bool> g_sig_quit{false};

void on_signal(int) {
    g_sig_quit = true;
}

struct RepeatTracker {
    bool held = false;
    double next_fire = 0.0;

    bool update(bool now_held, double now_s) {
        if (!now_held) {
            held = false;
            return false;
        }
        if (!held) {
            held = true;
            next_fire = now_s + 0.28;
            return true;
        }
        if (now_s >= next_fire) {
            next_fire = now_s + 0.095;
            return true;
        }
        return false;
    }
};
} // namespace

int main(int argc, char** argv) {
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);

    std::string host_ip;
    if (const char* env_ip = std::getenv("AETHER_HOST_IP"); env_ip && env_ip[0] != '\0') {
        host_ip = env_ip;
    }
    int host_port = 17888;
    if (const char* env_p = std::getenv("AETHER_HOST_PORT"); env_p && env_p[0] != '\0') {
        host_port = std::atoi(env_p);
    }
    std::string cfg_path = "/mnt/UDISK/Apps/AetherDeck/state.cfg";
    if (const char* env_cfg = std::getenv("AETHER_CFG"); env_cfg && env_cfg[0] != '\0') {
        cfg_path = env_cfg;
    }
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--host" && i + 1 < argc) host_ip = argv[++i];
        else if (a == "--port" && i + 1 < argc) host_port = std::atoi(argv[++i]);
        else if (a == "--cfg" && i + 1 < argc) cfg_path = argv[++i];
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK) != 0) {
        std::fprintf(stderr, "[AETHER] SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    // Load TRIMUI Brick official controller mapping database
    SDL_GameControllerAddMappingsFromFile("/usr/trimui/gamecontrollerdb.txt");
    SDL_ShowCursor(SDL_DISABLE);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");

    SDL_Window* win = SDL_CreateWindow(
        "Aether Deck — AI Command Center",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        aether::SCREEN_W, aether::SCREEN_H,
        SDL_WINDOW_SHOWN
    );
    if (!win) {
        std::fprintf(stderr, "[AETHER] SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) {
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
    }
    if (!ren) {
        std::fprintf(stderr, "[AETHER] SDL_CreateRenderer failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }
    SDL_RenderSetLogicalSize(ren, aether::SCREEN_W, aether::SCREEN_H);

    // Open controller (GameController preferred, Joystick fallback)
    SDL_GameController* gc = nullptr;
    SDL_Joystick* joy = nullptr;
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        if (SDL_IsGameController(i)) {
            gc = SDL_GameControllerOpen(i);
            if (gc) {
                std::fprintf(stdout, "[AETHER] Controller: %s\n", SDL_GameControllerName(gc));
                break;
            }
        }
    }
    if (!gc && SDL_NumJoysticks() > 0) {
        joy = SDL_JoystickOpen(0);
    }

    aether::Gfx gfx;
    if (!gfx.init(ren)) {
        std::fprintf(stderr, "[AETHER] Gfx init failed\n");
        if (gc) SDL_GameControllerClose(gc);
        if (joy) SDL_JoystickClose(joy);
        SDL_DestroyRenderer(ren);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }

    aether::TrimuiHardware hw;
    hw.init();

    aether::SynthAudio audio;
    audio.init();

    aether::NetClient net;
    net.start(host_ip, host_port, 17890);

    aether::AetherApp app(gfx, hw, audio, net);
    app.load_config(cfg_path);

    // Boot startup flourish
    audio.play(aether::SfxType::Chime);
    hw.rumble(aether::HapticPattern::Double);

    RepeatTracker rep_up, rep_down, rep_left, rep_right;
    bool prev_l2 = false, prev_r2 = false, prev_voice_hold = false;
    uint64_t perf_freq = SDL_GetPerformanceFrequency();
    uint64_t last_ticks = SDL_GetPerformanceCounter();
    uint64_t frame_count = 0;

    while (!g_sig_quit && !app.should_quit()) {
        uint64_t now_ticks = SDL_GetPerformanceCounter();
        float dt = static_cast<float>(now_ticks - last_ticks) / static_cast<float>(perf_freq);
        last_ticks = now_ticks;
        if (dt > 0.05f) dt = 0.05f;
        if (dt < 0.001f) dt = 0.001f;
        double now_s = SDL_GetTicks() / 1000.0;

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                app.request_quit();
            } else if (ev.type == SDL_CONTROLLERDEVICEADDED && !gc) {
                gc = SDL_GameControllerOpen(ev.cdevice.which);
            } else if (ev.type == SDL_CONTROLLERDEVICEREMOVED && gc) {
                if (ev.cdevice.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(gc))) {
                    SDL_GameControllerClose(gc);
                    gc = nullptr;
                }
            } else if (ev.type == SDL_CONTROLLERBUTTONDOWN) {
                // TRIMUI Nintendo-style physical labels: A=right(b1), B=bottom(b0), X=top(b3), Y=left(b2)
                switch (ev.cbutton.button) {
                    case SDL_CONTROLLER_BUTTON_B:             app.on_button(aether::ButtonEvent::A, now_s); break;
                    case SDL_CONTROLLER_BUTTON_A:             app.on_button(aether::ButtonEvent::B, now_s); break;
                    case SDL_CONTROLLER_BUTTON_Y:             app.on_button(aether::ButtonEvent::X, now_s); break;
                    case SDL_CONTROLLER_BUTTON_X:             app.on_button(aether::ButtonEvent::Y, now_s); break;
                    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:  app.on_button(aether::ButtonEvent::L1, now_s); break;
                    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: app.on_button(aether::ButtonEvent::R1, now_s); break;
                    case SDL_CONTROLLER_BUTTON_BACK:          app.on_button(aether::ButtonEvent::Select, now_s); break;
                    case SDL_CONTROLLER_BUTTON_START:         app.on_button(aether::ButtonEvent::Start, now_s); break;
                    case SDL_CONTROLLER_BUTTON_GUIDE:         app.on_button(aether::ButtonEvent::Menu, now_s); break;
                    default: break;
                }
            } else if (ev.type == SDL_JOYBUTTONDOWN && !gc) {
                switch (ev.jbutton.button) {
                    case 1: app.on_button(aether::ButtonEvent::A, now_s); break;
                    case 0: app.on_button(aether::ButtonEvent::B, now_s); break;
                    case 3: app.on_button(aether::ButtonEvent::X, now_s); break;
                    case 2: app.on_button(aether::ButtonEvent::Y, now_s); break;
                    case 4: app.on_button(aether::ButtonEvent::L1, now_s); break;
                    case 5: app.on_button(aether::ButtonEvent::R1, now_s); break;
                    case 6: app.on_button(aether::ButtonEvent::Select, now_s); break;
                    case 7: app.on_button(aether::ButtonEvent::Start, now_s); break;
                    case 8: app.on_button(aether::ButtonEvent::Menu, now_s); break;
                    default: break;
                }
            } else if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
                switch (ev.key.keysym.sym) {
                    case SDLK_RETURN: case SDLK_SPACE: case SDLK_z: app.on_button(aether::ButtonEvent::A, now_s); break;
                    case SDLK_BACKSPACE: case SDLK_x:              app.on_button(aether::ButtonEvent::B, now_s); break;
                    case SDLK_c: case SDLK_e:                      app.on_button(aether::ButtonEvent::X, now_s); break;
                    case SDLK_v: case SDLK_r:                      app.on_button(aether::ButtonEvent::Y, now_s); break;
                    case SDLK_q: case SDLK_PAGEUP:                 app.on_button(aether::ButtonEvent::L1, now_s); break;
                    case SDLK_w: case SDLK_PAGEDOWN:               app.on_button(aether::ButtonEvent::R1, now_s); break;
                    case SDLK_TAB:                                 app.on_button(aether::ButtonEvent::Select, now_s); break;
                    case SDLK_m:                                   app.on_button(aether::ButtonEvent::Start, now_s); break;
                    case SDLK_ESCAPE:                              app.on_button(aether::ButtonEvent::Menu, now_s); break;
                    default: break;
                }
            }
        }

        // Poll unified held state (GameController + Analog Sticks + Keyboard)
        // NOTE: Physical D-Pad Down is dedicated to Push-To-Talk Voice Recording!
        // Left Analog Stick handles full 4-way navigation cleanly without conflict.
        aether::HeldState held;
        bool voice_hold = false;
        const Uint8* kb = SDL_GetKeyboardState(nullptr);
        if (kb[SDL_SCANCODE_UP])    held.up = true;
        if (kb[SDL_SCANCODE_DOWN])  held.down = true;
        if (kb[SDL_SCANCODE_LEFT])  held.left = true;
        if (kb[SDL_SCANCODE_RIGHT]) held.right = true;
        if (kb[SDL_SCANCODE_Z] || kb[SDL_SCANCODE_SPACE]) held.a = true;
        if (kb[SDL_SCANCODE_L]) voice_hold = true;

        if (gc) {
            if (SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_DPAD_UP))    held.up = true;
            if (SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_DPAD_DOWN))  voice_hold = true;
            if (SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_DPAD_LEFT))  held.left = true;
            if (SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) held.right = true;
            // Swapped physical Nintendo A/B/X/Y -> SDL B/A/Y/X
            if (SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_B))          held.a = true;
            if (SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_A))          held.b = true;
            if (SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_Y))          held.x = true;
            if (SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_X))          held.y = true;
            if (SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_BACK))       held.select = true;
            if (SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_START))      held.start = true;

            float lx = SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTX) / 32767.0f;
            float ly = SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTY) / 32767.0f;
            float rx = SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_RIGHTX) / 32767.0f;
            float ry = SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_RIGHTY) / 32767.0f;
            // Pick larger deflection per-axis independently so mild drift on one stick never blocks the other!
            held.stick_x = (std::fabs(lx) >= std::fabs(rx)) ? lx : rx;
            held.stick_y = (std::fabs(ly) >= std::fabs(ry)) ? ly : ry;
            if (std::fabs(held.stick_x) < 0.12f) held.stick_x = 0.0f;
            if (std::fabs(held.stick_y) < 0.12f) held.stick_y = 0.0f;

            float lt = SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_TRIGGERLEFT) / 32767.0f;
            float rt = SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) / 32767.0f;
            held.l2 = (lt > 0.45f);
            held.r2 = (rt > 0.45f);

            // SELECT + START combo clean exit
            if (held.select && held.start) {
                app.save_config(cfg_path);
                app.request_quit();
            }
        } else if (joy) {
            uint8_t hat = SDL_JoystickGetHat(joy, 0);
            if (hat & SDL_HAT_UP)    held.up = true;
            if (hat & SDL_HAT_DOWN)  voice_hold = true;
            if (hat & SDL_HAT_LEFT)  held.left = true;
            if (hat & SDL_HAT_RIGHT) held.right = true;
            if (SDL_JoystickGetButton(joy, 1)) held.a = true;
            if (SDL_JoystickGetButton(joy, 0)) held.b = true;
            if (SDL_JoystickGetButton(joy, 3)) held.x = true;
            if (SDL_JoystickGetButton(joy, 2)) held.y = true;
            if (SDL_JoystickGetButton(joy, 6)) held.select = true;
            if (SDL_JoystickGetButton(joy, 7)) held.start = true;
            float lx = SDL_JoystickGetAxis(joy, 0) / 32767.0f;
            float ly = SDL_JoystickGetAxis(joy, 1) / 32767.0f;
            float rx = (SDL_JoystickNumAxes(joy) > 3) ? (SDL_JoystickGetAxis(joy, 3) / 32767.0f) : 0.0f;
            float ry = (SDL_JoystickNumAxes(joy) > 4) ? (SDL_JoystickGetAxis(joy, 4) / 32767.0f) : 0.0f;
            held.stick_x = (std::fabs(lx) >= std::fabs(rx)) ? lx : rx;
            held.stick_y = (std::fabs(ly) >= std::fabs(ry)) ? ly : ry;
            if (std::fabs(held.stick_x) < 0.12f) held.stick_x = 0.0f;
            if (std::fabs(held.stick_y) < 0.12f) held.stick_y = 0.0f;
            if (SDL_JoystickGetAxis(joy, 2) > 14000) held.l2 = true;
            if (SDL_JoystickGetAxis(joy, 5) > 14000) held.r2 = true;
            if (held.select && held.start) {
                app.save_config(cfg_path);
                app.request_quit();
            }
        }

        // Physical D-Pad Down = Push-To-Talk Voice Recording (hold to talk, release to confirm!)
        if (voice_hold && !prev_voice_hold) app.on_voice_hold_begin(now_s);
        if (!voice_hold && prev_voice_hold) app.on_voice_hold_end(now_s);
        prev_voice_hold = voice_hold;

        // L2 / R2 edge triggers
        if (held.l2 && !prev_l2) app.on_button(aether::ButtonEvent::L2, now_s);
        if (held.r2 && !prev_r2) app.on_button(aether::ButtonEvent::R2, now_s);
        prev_l2 = held.l2;
        prev_r2 = held.r2;

        // Smooth directional repeat:
        // Inside Full-Screen Chat Reader, analog sticks drive silky 60fps continuous scrolling directly in app.update(),
        // so suppress discrete repeat jumps from the stick (D-Pad/keyboard still fire discrete steps cleanly).
        bool stick_nav = !app.is_chat_open();
        bool nav_up    = held.up    || (stick_nav && held.stick_y < -0.55f);
        bool nav_down  = held.down  || (stick_nav && held.stick_y >  0.55f);
        bool nav_left  = held.left  || (stick_nav && held.stick_x < -0.55f);
        bool nav_right = held.right || (stick_nav && held.stick_x >  0.55f);
        if (rep_up.update(nav_up, now_s))       app.on_button(aether::ButtonEvent::Up, now_s);
        if (rep_down.update(nav_down, now_s))   app.on_button(aether::ButtonEvent::Down, now_s);
        if (rep_left.update(nav_left, now_s))   app.on_button(aether::ButtonEvent::Left, now_s);
        if (rep_right.update(nav_right, now_s)) app.on_button(aether::ButtonEvent::Right, now_s);

        app.update(dt, now_s, held);
        app.render(now_s);
        SDL_RenderPresent(ren);
        ++frame_count;
    }

    app.save_config(cfg_path);
    net.stop();
    audio.shutdown();
    hw.shutdown();
    gfx.shutdown();
    if (gc) SDL_GameControllerClose(gc);
    if (joy) SDL_JoystickClose(joy);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();

    std::fprintf(stdout, "[AETHER] Clean exit after %llu frames.\n",
                 static_cast<unsigned long long>(frame_count));
    return 0;
}
