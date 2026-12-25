#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace aether {

struct VoiceVisualState {
    bool active = false;
    float level = 0.0f;          // 0..1 smooth RMS loudness
    float db = -60.0f;           // -60..0 dBFS
    float duration_s = 0.0f;
    float bands[32] = {};        // 0..1 smoothed 32-band voiceprint spectrum
    float peaks[32] = {};        // 0..1 slowly decaying peak caps
    float waveform[128] = {};    // -1..1 live oscilloscope samples
};

class VoiceEngine {
public:
    using ChunkCallback = std::function<void(const int16_t* samples, size_t count)>;

    VoiceEngine();
    ~VoiceEngine();

    // Start live hardware capture from TRIMUI Brick built-in mono mic (hw:0,0 @ 16kHz)
    bool start_mic(ChunkCallback cb);

    // Deterministic real-audio playback capture from a 16kHz S16_LE mono WAV file (for E2E QA)
    bool start_wav_sim(const std::string& wav_path, ChunkCallback cb);

    void stop();
    bool is_capturing() const { return capturing_.load(); }

    // Call every UI frame (60fps) to decay visual smoothing cleanly & fetch snapshot
    void step_visuals(float dt, VoiceVisualState& out);

private:
    void mic_thread_fn();
    void wav_thread_fn(std::string wav_path);
    void process_samples(const int16_t* samples, size_t count);

    std::atomic<bool> capturing_{false};
    std::atomic<bool> stop_req_{false};
    std::atomic<int> child_pid_{-1};

    ChunkCallback cb_;
    std::thread th_;

    mutable std::mutex vis_mtx_;
    float raw_bands_[32] = {};
    float smooth_bands_[32] = {};
    float peak_bands_[32] = {};
    float waveform_[128] = {};
    float raw_level_ = 0.0f;
    float smooth_level_ = 0.0f;
    float cur_db_ = -60.0f;
    double start_time_s_ = 0.0;

    // Precomputed 32-band logarithmic Goertzel coefficients for 16kHz / 256-sample window
    float goertzel_coeff_[32] = {};
    float hanning_[256] = {};
    float dc_prev_x_ = 0.0f;
    float dc_prev_y_ = 0.0f;
    std::vector<int16_t> ring_;
};

std::string base64_encode(const uint8_t* data, size_t len);

} // namespace aether
