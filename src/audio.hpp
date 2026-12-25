#pragma once

#include <SDL2/SDL.h>
#include <atomic>
#include <mutex>
#include <vector>

namespace aether {

enum class SfxType {
    NavTick,
    DeckWhoosh,
    Confirm,
    Cancel,
    Pulse,
    Chime,
    Alert,
    Laser,
    Deflect,
    Nova,
    MicOpen,
    MicSend
};

class SynthAudio {
public:
    SynthAudio() = default;
    ~SynthAudio();

    bool init();
    void shutdown();

    void set_volume(int pct_0_100);
    int volume() const { return volume_pct_; }
    void set_muted(bool m) { muted_ = m; }
    bool muted() const { return muted_; }

    void play(SfxType sfx);

private:
    struct Voice {
        float freq_start = 440.0f;
        float freq_end = 440.0f;
        float phase = 0.0f;
        float time = 0.0f;
        float duration = 0.1f;
        float amp = 0.25f;
        int wave = 0; // 0=sine, 1=triangle, 2=soft-square, 3=noise
        float delay = 0.0f;
    };

    static void audio_cb(void* userdata, Uint8* stream, int len);
    void mix(int16_t* out, int frames);
    void add_voice(Voice v);

    SDL_AudioDeviceID dev_ = 0;
    int sample_rate_ = 44100;
    std::atomic<int> volume_pct_{65};
    std::atomic<bool> muted_{false};
    std::mutex mtx_;
    std::vector<Voice> voices_;
    uint32_t rng_ = 0xA37E1234u;
};

} // namespace aether
