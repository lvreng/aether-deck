#include "audio.hpp"
#include <cmath>
#include <cstring>

namespace aether {

namespace {
constexpr float kPi = 3.14159265358979323846f;
}

SynthAudio::~SynthAudio() {
    shutdown();
}

bool SynthAudio::init() {
    if (dev_ != 0) return true;
    SDL_AudioSpec want{}, have{};
    want.freq = 44100;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    want.callback = &SynthAudio::audio_cb;
    want.userdata = this;

    dev_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (dev_ == 0) {
        return false;
    }
    sample_rate_ = have.freq > 0 ? have.freq : 44100;
    SDL_PauseAudioDevice(dev_, 0);
    return true;
}

void SynthAudio::shutdown() {
    if (dev_ != 0) {
        SDL_CloseAudioDevice(dev_);
        dev_ = 0;
    }
}

void SynthAudio::set_volume(int pct_0_100) {
    if (pct_0_100 < 0) pct_0_100 = 0;
    if (pct_0_100 > 100) pct_0_100 = 100;
    volume_pct_ = pct_0_100;
}

void SynthAudio::add_voice(Voice v) {
    if (dev_ == 0 || muted_ || volume_pct_ <= 0) return;
    std::lock_guard<std::mutex> lk(mtx_);
    if (voices_.size() < 24) {
        voices_.push_back(v);
    }
}

void SynthAudio::play(SfxType sfx) {
    if (dev_ == 0 || muted_ || volume_pct_ <= 0) return;
    switch (sfx) {
        case SfxType::NavTick:
            add_voice({980.0f, 1220.0f, 0, 0, 0.038f, 0.16f, 0, 0.0f});
            break;
        case SfxType::DeckWhoosh:
            add_voice({340.0f, 680.0f, 0, 0, 0.11f, 0.14f, 1, 0.0f});
            add_voice({680.0f, 1020.0f, 0, 0, 0.09f, 0.10f, 0, 0.025f});
            break;
        case SfxType::Confirm:
            add_voice({587.3f, 587.3f, 0, 0, 0.08f, 0.18f, 0, 0.0f});
            add_voice({880.0f, 880.0f, 0, 0, 0.12f, 0.20f, 0, 0.045f});
            break;
        case SfxType::Cancel:
            add_voice({460.0f, 290.0f, 0, 0, 0.10f, 0.16f, 1, 0.0f});
            break;
        case SfxType::Pulse:
            add_voice({220.0f, 660.0f, 0, 0, 0.18f, 0.20f, 0, 0.0f});
            add_voice({440.0f, 880.0f, 0, 0, 0.22f, 0.14f, 1, 0.03f});
            break;
        case SfxType::Chime:
            add_voice({523.25f, 523.25f, 0, 0, 0.18f, 0.18f, 0, 0.00f});
            add_voice({659.25f, 659.25f, 0, 0, 0.20f, 0.18f, 0, 0.08f});
            add_voice({783.99f, 783.99f, 0, 0, 0.26f, 0.20f, 0, 0.16f});
            add_voice({1046.5f, 1046.5f, 0, 0, 0.34f, 0.18f, 0, 0.24f});
            break;
        case SfxType::Alert:
            add_voice({740.0f, 520.0f, 0, 0, 0.11f, 0.22f, 2, 0.00f});
            add_voice({740.0f, 480.0f, 0, 0, 0.14f, 0.22f, 2, 0.14f});
            break;
        case SfxType::Laser:
            add_voice({1450.0f, 420.0f, 0, 0, 0.085f, 0.16f, 1, 0.0f});
            break;
        case SfxType::Deflect:
            add_voice({660.0f, 1320.0f, 0, 0, 0.09f, 0.20f, 0, 0.0f});
            add_voice({990.0f, 1580.0f, 0, 0, 0.07f, 0.12f, 1, 0.02f});
            break;
        case SfxType::Nova:
            add_voice({180.0f, 55.0f, 0, 0, 0.38f, 0.28f, 0, 0.0f});
            add_voice({620.0f, 140.0f, 0, 0, 0.30f, 0.18f, 3, 0.0f});
            add_voice({523.2f, 1046.5f, 0, 0, 0.28f, 0.14f, 1, 0.06f});
            break;
        case SfxType::MicOpen:
            add_voice({523.25f, 783.99f, 0, 0, 0.075f, 0.18f, 0, 0.0f});
            add_voice({783.99f, 1046.5f, 0, 0, 0.095f, 0.16f, 0, 0.045f});
            break;
        case SfxType::MicSend:
            add_voice({783.99f, 523.25f, 0, 0, 0.08f, 0.16f, 0, 0.0f});
            break;
    }
}

void SynthAudio::audio_cb(void* userdata, Uint8* stream, int len) {
    auto* self = static_cast<SynthAudio*>(userdata);
    auto* out = reinterpret_cast<int16_t*>(stream);
    int frames = len / (2 * static_cast<int>(sizeof(int16_t)));
    self->mix(out, frames);
}

void SynthAudio::mix(int16_t* out, int frames) {
    std::memset(out, 0, static_cast<size_t>(frames) * 2 * sizeof(int16_t));
    if (muted_ || volume_pct_ <= 0) return;

    float master = (volume_pct_.load() / 100.0f) * 0.65f;
    float dt = 1.0f / static_cast<float>(sample_rate_);

    std::lock_guard<std::mutex> lk(mtx_);
    if (voices_.empty()) return;

    for (int i = 0; i < frames; ++i) {
        float sample = 0.0f;
        for (auto& v : voices_) {
            if (v.delay > 0.0f) {
                v.delay -= dt;
                continue;
            }
            if (v.time >= v.duration) continue;
            float u = v.time / v.duration;
            float env = (u < 0.08f) ? (u / 0.08f) : std::pow(1.0f - (u - 0.08f) / 0.92f, 1.6f);
            float freq = v.freq_start + (v.freq_end - v.freq_start) * u;
            v.phase += 2.0f * kPi * freq * dt;
            if (v.phase > 2.0f * kPi) v.phase -= 2.0f * kPi;

            float w = 0.0f;
            if (v.wave == 0) {
                w = std::sin(v.phase);
            } else if (v.wave == 1) {
                float p = v.phase / (2.0f * kPi);
                w = 4.0f * std::fabs(p - 0.5f) - 1.0f;
            } else if (v.wave == 2) {
                w = std::tanh(std::sin(v.phase) * 2.4f);
            } else {
                rng_ = rng_ * 1664525u + 1013904223u;
                w = (static_cast<float>((rng_ >> 16) & 0xFFFF) / 32768.0f) - 1.0f;
            }
            sample += w * env * v.amp;
            v.time += dt;
        }
        sample *= master;
        if (sample > 0.95f) sample = 0.95f;
        if (sample < -0.95f) sample = -0.95f;
        int16_t s16 = static_cast<int16_t>(sample * 32000.0f);
        out[i * 2] = s16;
        out[i * 2 + 1] = s16;
    }

    // Remove finished voices
    size_t widx = 0;
    for (size_t ridx = 0; ridx < voices_.size(); ++ridx) {
        if (voices_[ridx].time < voices_[ridx].duration) {
            if (widx != ridx) voices_[widx] = voices_[ridx];
            ++widx;
        }
    }
    voices_.resize(widx);
}

} // namespace aether
