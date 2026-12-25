#include "voice.hpp"

#include <SDL2/SDL.h>
#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <sys/select.h>
#include <sys/wait.h>
#include <unistd.h>

namespace aether {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kSampleRate = 16000.0f;
constexpr int kWinSize = 256;
} // namespace

std::string base64_encode(const uint8_t* data, size_t len) {
    static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8;
        if (i + 2 < len) v |= static_cast<uint32_t>(data[i + 2]);
        out.push_back(T[(v >> 18) & 0x3F]);
        out.push_back(T[(v >> 12) & 0x3F]);
        out.push_back((i + 1 < len) ? T[(v >> 6) & 0x3F] : '=');
        out.push_back((i + 2 < len) ? T[v & 0x3F] : '=');
    }
    return out;
}

VoiceEngine::VoiceEngine() {
    // Precompute logarithmic voiceprint frequency centers from 110 Hz to 6400 Hz
    const float f_min = 110.0f;
    const float f_max = 6400.0f;
    for (int b = 0; b < 32; ++b) {
        float u = static_cast<float>(b) / 31.0f;
        float freq = f_min * std::pow(f_max / f_min, u);
        float w = 2.0f * kPi * freq / kSampleRate;
        goertzel_coeff_[b] = 2.0f * std::cos(w);
    }
    for (int i = 0; i < kWinSize; ++i) {
        hanning_[i] = 0.5f * (1.0f - std::cos(2.0f * kPi * i / static_cast<float>(kWinSize - 1)));
    }
}

VoiceEngine::~VoiceEngine() {
    stop();
}

bool VoiceEngine::start_mic(ChunkCallback cb) {
    stop();
    cb_ = std::move(cb);
    stop_req_ = false;
    capturing_ = true;
    dc_prev_x_ = 0.0f;
    dc_prev_y_ = 0.0f;
    ring_.clear();
    {
        std::lock_guard<std::mutex> lk(vis_mtx_);
        std::memset(raw_bands_, 0, sizeof(raw_bands_));
        std::memset(waveform_, 0, sizeof(waveform_));
        raw_level_ = 0.0f;
        cur_db_ = -60.0f;
        start_time_s_ = SDL_GetTicks() / 1000.0;
    }
    th_ = std::thread(&VoiceEngine::mic_thread_fn, this);
    return true;
}

bool VoiceEngine::start_wav_sim(const std::string& wav_path, ChunkCallback cb) {
    stop();
    cb_ = std::move(cb);
    stop_req_ = false;
    capturing_ = true;
    dc_prev_x_ = 0.0f;
    dc_prev_y_ = 0.0f;
    ring_.clear();
    {
        std::lock_guard<std::mutex> lk(vis_mtx_);
        std::memset(raw_bands_, 0, sizeof(raw_bands_));
        std::memset(waveform_, 0, sizeof(waveform_));
        raw_level_ = 0.0f;
        cur_db_ = -60.0f;
        start_time_s_ = SDL_GetTicks() / 1000.0;
    }
    th_ = std::thread(&VoiceEngine::wav_thread_fn, this, wav_path);
    return true;
}

void VoiceEngine::stop() {
    stop_req_ = true;
    int pid = child_pid_.exchange(-1);
    if (pid > 0) {
        kill(pid, SIGTERM);
    }
    if (th_.joinable()) {
        th_.join();
    }
    if (pid > 0) {
        int st = 0;
        waitpid(pid, &st, WNOHANG);
    }
    capturing_ = false;
}

void VoiceEngine::process_samples(const int16_t* samples, size_t count) {
    if (count == 0) return;

    // 1. High-pass DC filter + RMS & waveform
    double sum_sq = 0.0;
    std::vector<float> clean(count);
    for (size_t i = 0; i < count; ++i) {
        float x = static_cast<float>(samples[i]) / 32768.0f;
        float y = x - dc_prev_x_ + 0.992f * dc_prev_y_;
        dc_prev_x_ = x;
        dc_prev_y_ = y;
        clean[i] = y;
        sum_sq += static_cast<double>(y) * static_cast<double>(y);
    }
    float rms = std::sqrt(static_cast<float>(sum_sq / static_cast<double>(count)));
    float db = 20.0f * std::log10(std::max(1e-5f, rms));
    // Map comfortable room speech (-54 dB .. -8 dB) -> 0..1 visual energy
    float norm_lvl = std::clamp((db + 54.0f) / 44.0f, 0.0f, 1.0f);

    // 2. 32-band Goertzel voiceprint DFT over latest kWinSize samples
    float bands[32] = {};
    if (count >= kWinSize) {
        const float* win_ptr = clean.data() + (count - kWinSize);
        for (int b = 0; b < 32; ++b) {
            float coeff = goertzel_coeff_[b];
            float q0 = 0.0f, q1 = 0.0f, q2 = 0.0f;
            for (int n = 0; n < kWinSize; ++n) {
                q0 = coeff * q1 - q2 + win_ptr[n] * hanning_[n];
                q2 = q1;
                q1 = q0;
            }
            float power = q1 * q1 + q2 * q2 - q1 * q2 * coeff;
            float mag = std::sqrt(std::max(0.0f, power)) / (kWinSize * 0.28f);
            // Gentle speech tilt boost for high frequencies + log compression
            float tilt = 1.0f + (b / 31.0f) * 1.9f;
            float b_db = 20.0f * std::log10(std::max(1e-5f, mag * tilt));
            bands[b] = std::clamp((b_db + 62.0f) / 40.0f, 0.0f, 1.0f);
        }
    }

    {
        std::lock_guard<std::mutex> lk(vis_mtx_);
        raw_level_ = norm_lvl;
        cur_db_ = std::clamp(db, -60.0f, 0.0f);
        for (int b = 0; b < 32; ++b) raw_bands_[b] = bands[b];
        // Decimate into 128-point oscilloscope ring
        size_t step = std::max<size_t>(1, count / 64);
        int shift = std::min<int>(64, static_cast<int>(count / step));
        if (shift > 0 && shift < 128) {
            std::memmove(waveform_, waveform_ + shift, static_cast<size_t>(128 - shift) * sizeof(float));
        }
        for (int i = 0; i < shift; ++i) {
            size_t idx = std::min(count - 1, static_cast<size_t>(i) * step);
            // Boost quiet waveform visually with soft tanh compression
            waveform_[128 - shift + i] = std::tanh(clean[idx] * 9.0f);
        }
    }

    // 3. Batch into ~64ms (1024-sample) network stream packets
    ring_.insert(ring_.end(), samples, samples + count);
    while (ring_.size() >= 1024) {
        if (cb_) cb_(ring_.data(), 1024);
        ring_.erase(ring_.begin(), ring_.begin() + 1024);
    }
}

void VoiceEngine::mic_thread_fn() {
    int pipefd[2];
    if (pipe(pipefd) != 0) {
        capturing_ = false;
        return;
    }

    pid_t pid = fork();
    if (pid == 0) {
        // Child process: capture raw 16kHz S16_LE mono PCM from hardware mic
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        close(pipefd[1]);
        const char* args[] = {
            "arecord", "-q", "-D", "hw:0,0",
            "-f", "S16_LE", "-r", "16000", "-c", "1",
            "-t", "raw", "-F", "16000", "-B", "64000",
            nullptr
        };
        execvp("arecord", const_cast<char* const*>(args));
        _exit(127);
    }

    close(pipefd[1]);
    if (pid < 0) {
        close(pipefd[0]);
        capturing_ = false;
        return;
    }
    child_pid_ = pid;

    int flags = fcntl(pipefd[0], F_GETFL, 0);
    fcntl(pipefd[0], F_SETFL, flags | O_NONBLOCK);

    constexpr size_t FRAME_SAMPLES = 512; // 32ms @ 16kHz
    std::vector<uint8_t> buf;
    buf.reserve(FRAME_SAMPLES * 2 * 2);
    uint8_t tmp[2048];

    while (!stop_req_) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(pipefd[0], &rfds);
        struct timeval tv{0, 30000};
        int sr = select(pipefd[0] + 1, &rfds, nullptr, nullptr, &tv);
        if (sr > 0 && FD_ISSET(pipefd[0], &rfds)) {
            ssize_t n = read(pipefd[0], tmp, sizeof(tmp));
            if (n <= 0) break;
            buf.insert(buf.end(), tmp, tmp + n);
            while (buf.size() >= FRAME_SAMPLES * 2) {
                process_samples(reinterpret_cast<const int16_t*>(buf.data()), FRAME_SAMPLES);
                buf.erase(buf.begin(), buf.begin() + FRAME_SAMPLES * 2);
            }
        }
    }

    // Flush any remaining PCM
    if (!ring_.empty() && cb_) {
        cb_(ring_.data(), ring_.size());
        ring_.clear();
    }

    close(pipefd[0]);
    int p = child_pid_.exchange(-1);
    if (p > 0) {
        kill(p, SIGTERM);
        int st = 0;
        waitpid(p, &st, 0);
    }
    capturing_ = false;
}

void VoiceEngine::wav_thread_fn(std::string wav_path) {
    std::ifstream ifs(wav_path, std::ios::binary);
    if (!ifs.is_open()) {
        capturing_ = false;
        return;
    }
    // Skip standard 44-byte WAV header if RIFF
    char hdr[44]{};
    ifs.read(hdr, 44);
    if (std::memcmp(hdr, "RIFF", 4) != 0) {
        ifs.seekg(0);
    }
    constexpr size_t FRAME_SAMPLES = 512; // 32ms
    int16_t pcm[FRAME_SAMPLES];
    while (!stop_req_ && ifs.good()) {
        ifs.read(reinterpret_cast<char*>(pcm), sizeof(pcm));
        std::streamsize got = ifs.gcount();
        if (got < 2) break;
        process_samples(pcm, static_cast<size_t>(got / 2));
        usleep(30000); // ~real-time 32ms pacing so spectrum & live partial text stream realistically!
    }
    if (!ring_.empty() && cb_) {
        cb_(ring_.data(), ring_.size());
        ring_.clear();
    }
    capturing_ = false;
}

void VoiceEngine::step_visuals(float dt, VoiceVisualState& out) {
    std::lock_guard<std::mutex> lk(vis_mtx_);
    bool active = capturing_.load();
    out.active = active;
    out.db = active ? cur_db_ : -60.0f;
    out.duration_s = active ? std::max(0.0f, static_cast<float>(SDL_GetTicks() / 1000.0 - start_time_s_)) : 0.0f;

    float target_lvl = active ? raw_level_ : 0.0f;
    float atk = (target_lvl > smooth_level_) ? 22.0f : 9.0f;
    smooth_level_ += (target_lvl - smooth_level_) * std::min(1.0f, dt * atk);
    out.level = smooth_level_;

    for (int b = 0; b < 32; ++b) {
        float tb = active ? raw_bands_[b] : 0.0f;
        float k = (tb > smooth_bands_[b]) ? 26.0f : 6.5f;
        smooth_bands_[b] += (tb - smooth_bands_[b]) * std::min(1.0f, dt * k);
        if (smooth_bands_[b] >= peak_bands_[b]) {
            peak_bands_[b] = smooth_bands_[b];
        } else {
            peak_bands_[b] = std::max(0.0f, peak_bands_[b] - dt * 0.42f);
        }
        out.bands[b] = smooth_bands_[b];
        out.peaks[b] = peak_bands_[b];
    }
    for (int i = 0; i < 128; ++i) {
        out.waveform[i] = active ? waveform_[i] : (waveform_[i] * std::exp(-12.0f * dt));
        if (!active) waveform_[i] = out.waveform[i];
    }
}

} // namespace aether
