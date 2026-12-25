#pragma once

#include "app_state.hpp"
#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace aether {

struct RemoteCtrlCmd {
    std::string cmd;
    std::string arg;
};

class NetClient {
public:
    NetClient() = default;
    ~NetClient();

    void start(const std::string& initial_host_ip, int port = 17888, int ctrl_port = 17890);
    void stop();

    void force_reconnect();
    void send_action(const std::string& id, const std::string& arg = "");
    void send_voice_start(int seq, int sample_rate = 16000);
    void send_voice_chunk(int seq, const std::string& b64_pcm);
    void send_voice_end(int seq);
    void send_voice_cancel(int seq);
    void send_voice_confirm(int seq, const std::string& text, const std::string& target_id,
                            const std::string& target_title, const std::string& mode = "agy");
    void send_conv_fetch(const std::string& cid, int limit = 6, bool full = false);

    TelemetrySnapshot snapshot() const;
    bool pop_toast(ToastMessage& out);
    bool pop_voice_event(VoiceNetEvent& out);
    bool pop_conv_detail(ConvDetailEvent& out);
    bool pop_ctrl_cmd(RemoteCtrlCmd& out);

    // For QA status reporting
    void set_status_summary(const std::string& summary);

private:
    void udp_beacon_loop();
    void tcp_client_loop();
    void ctrl_server_loop();
    void handle_json_line(const std::string& line);

    std::atomic<bool> stop_{false};
    std::atomic<bool> reconnect_req_{false};

    mutable std::mutex host_mtx_;
    std::string host_ip_;
    int host_port_ = 17888;
    int ctrl_port_ = 17890;

    mutable std::mutex state_mtx_;
    TelemetrySnapshot state_;

    std::mutex out_mtx_;
    std::deque<std::string> outbox_;

    std::mutex toast_mtx_;
    std::deque<ToastMessage> toasts_;

    std::mutex voice_mtx_;
    std::deque<VoiceNetEvent> voice_events_;

    std::mutex conv_mtx_;
    std::deque<ConvDetailEvent> conv_details_;

    std::mutex ctrl_mtx_;
    std::deque<RemoteCtrlCmd> ctrl_cmds_;

    std::mutex status_mtx_;
    std::string status_summary_ = "OK";

    std::thread beacon_th_;
    std::thread client_th_;
    std::thread ctrl_th_;
};

} // namespace aether
