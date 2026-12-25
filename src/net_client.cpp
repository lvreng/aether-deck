#include "net_client.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sstream>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#include <unordered_map>

namespace aether {

// Minimal, rock-solid recursive-descent JSON parser (zero external dependencies)
namespace mini_json {

struct Value {
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;
    bool b = false;
    double n = 0.0;
    std::string s;
    std::vector<Value> arr;
    std::vector<std::string> obj_keys;
    std::vector<Value> obj_vals;

    const Value* get(const std::string& k) const {
        if (type != Object) return nullptr;
        for (size_t i = 0; i < obj_keys.size(); ++i) {
            if (obj_keys[i] == k) return &obj_vals[i];
        }
        return nullptr;
    }
    std::string str(const std::string& k, const std::string& def = "") const {
        const Value* v = get(k);
        return (v && v->type == String) ? v->s : def;
    }
    double num(const std::string& k, double def = 0.0) const {
        const Value* v = get(k);
        return (v && v->type == Number) ? v->n : def;
    }
    int integer(const std::string& k, int def = 0) const {
        const Value* v = get(k);
        return (v && v->type == Number) ? static_cast<int>(std::llround(v->n)) : def;
    }
    bool boolean(const std::string& k, bool def = false) const {
        const Value* v = get(k);
        return (v && v->type == Bool) ? v->b : def;
    }
};

class Parser {
public:
    explicit Parser(const std::string& src) : s_(src) {}
    bool parse(Value& out) {
        skip_ws();
        if (!parse_value(out)) return false;
        skip_ws();
        return true;
    }
private:
    void skip_ws() {
        while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\r' || s_[pos_] == '\n'))
            ++pos_;
    }
    bool parse_value(Value& out) {
        skip_ws();
        if (pos_ >= s_.size()) return false;
        char c = s_[pos_];
        if (c == '{') return parse_object(out);
        if (c == '[') return parse_array(out);
        if (c == '"') { out.type = Value::String; return parse_string(out.s); }
        if (c == 't' && s_.compare(pos_, 4, "true") == 0) { pos_ += 4; out.type = Value::Bool; out.b = true; return true; }
        if (c == 'f' && s_.compare(pos_, 5, "false") == 0) { pos_ += 5; out.type = Value::Bool; out.b = false; return true; }
        if (c == 'n' && s_.compare(pos_, 4, "null") == 0) { pos_ += 4; out.type = Value::Null; return true; }
        if (c == '-' || (c >= '0' && c <= '9')) return parse_number(out);
        return false;
    }
    bool parse_number(Value& out) {
        size_t start = pos_;
        if (s_[pos_] == '-') ++pos_;
        while (pos_ < s_.size() && (std::isdigit(static_cast<unsigned char>(s_[pos_])) ||
               s_[pos_] == '.' || s_[pos_] == 'e' || s_[pos_] == 'E' || s_[pos_] == '+' || s_[pos_] == '-')) {
            if ((s_[pos_] == '+' || s_[pos_] == '-') && pos_ > start && s_[pos_ - 1] != 'e' && s_[pos_ - 1] != 'E')
                break;
            ++pos_;
        }
        out.type = Value::Number;
        out.n = std::strtod(s_.substr(start, pos_ - start).c_str(), nullptr);
        return pos_ > start;
    }
    static void append_utf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) out.push_back(static_cast<char>(cp));
        else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    bool parse_string(std::string& out) {
        if (pos_ >= s_.size() || s_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return true;
            if (c == '\\' && pos_ < s_.size()) {
                char e = s_[pos_++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u':
                        if (pos_ + 4 <= s_.size()) {
                            uint32_t cp = static_cast<uint32_t>(std::strtoul(s_.substr(pos_, 4).c_str(), nullptr, 16));
                            pos_ += 4;
                            append_utf8(out, cp);
                        }
                        break;
                    default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }
    bool parse_array(Value& out) {
        out.type = Value::Array;
        ++pos_;
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return true; }
        while (pos_ < s_.size()) {
            Value elem;
            if (!parse_value(elem)) return false;
            out.arr.push_back(std::move(elem));
            skip_ws();
            if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
            if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return true; }
            return false;
        }
        return false;
    }
    bool parse_object(Value& out) {
        out.type = Value::Object;
        ++pos_;
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return true; }
        while (pos_ < s_.size()) {
            skip_ws();
            std::string key;
            if (!parse_string(key)) return false;
            skip_ws();
            if (pos_ >= s_.size() || s_[pos_] != ':') return false;
            ++pos_;
            Value val;
            if (!parse_value(val)) return false;
            out.obj_keys.push_back(std::move(key));
            out.obj_vals.push_back(std::move(val));
            skip_ws();
            if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
            if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return true; }
            return false;
        }
        return false;
    }

    const std::string& s_;
    size_t pos_ = 0;
};

std::string escape_json(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '"' || c == '\\') { out.push_back('\\'); out.push_back(c); }
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else out.push_back(c);
    }
    return out;
}

} // namespace mini_json

NetClient::~NetClient() {
    stop();
}

void NetClient::start(const std::string& initial_host_ip, int port, int ctrl_port) {
    stop_ = false;
    {
        std::lock_guard<std::mutex> lk(host_mtx_);
        if (!initial_host_ip.empty()) host_ip_ = initial_host_ip;
        host_port_ = port;
        ctrl_port_ = ctrl_port;
    }
    {
        std::lock_guard<std::mutex> lk(state_mtx_);
        state_.macros = default_macros();
        state_.host_addr = initial_host_ip;
    }
    beacon_th_ = std::thread(&NetClient::udp_beacon_loop, this);
    client_th_ = std::thread(&NetClient::tcp_client_loop, this);
    ctrl_th_ = std::thread(&NetClient::ctrl_server_loop, this);
}

void NetClient::stop() {
    stop_ = true;
    if (beacon_th_.joinable()) beacon_th_.join();
    if (client_th_.joinable()) client_th_.join();
    if (ctrl_th_.joinable()) ctrl_th_.join();
}

void NetClient::force_reconnect() {
    reconnect_req_ = true;
}

void NetClient::send_action(const std::string& id, const std::string& arg) {
    std::string line = "{\"type\":\"action\",\"id\":\"" + mini_json::escape_json(id) +
                       "\",\"arg\":\"" + mini_json::escape_json(arg) + "\"}\n";
    std::lock_guard<std::mutex> lk(out_mtx_);
    if (outbox_.size() < 160) outbox_.push_back(std::move(line));
}

void NetClient::send_voice_start(int seq, int sample_rate) {
    std::string line = "{\"type\":\"voice_start\",\"seq\":" + std::to_string(seq) +
                       ",\"sr\":" + std::to_string(sample_rate) + "}\n";
    std::lock_guard<std::mutex> lk(out_mtx_);
    outbox_.push_back(std::move(line));
}

void NetClient::send_voice_chunk(int seq, const std::string& b64_pcm) {
    std::string line = "{\"type\":\"voice_chunk\",\"seq\":" + std::to_string(seq) +
                       ",\"b64\":\"" + b64_pcm + "\"}\n";
    std::lock_guard<std::mutex> lk(out_mtx_);
    if (outbox_.size() < 160) outbox_.push_back(std::move(line));
}

void NetClient::send_voice_end(int seq) {
    std::string line = "{\"type\":\"voice_end\",\"seq\":" + std::to_string(seq) + "}\n";
    std::lock_guard<std::mutex> lk(out_mtx_);
    outbox_.push_back(std::move(line));
}

void NetClient::send_voice_cancel(int seq) {
    std::string line = "{\"type\":\"voice_cancel\",\"seq\":" + std::to_string(seq) + "}\n";
    std::lock_guard<std::mutex> lk(out_mtx_);
    outbox_.push_back(std::move(line));
}

void NetClient::send_voice_confirm(int seq, const std::string& text, const std::string& target_id,
                                   const std::string& target_title, const std::string& mode) {
    std::string line = "{\"type\":\"voice_confirm\",\"seq\":" + std::to_string(seq) +
                       ",\"text\":\"" + mini_json::escape_json(text) +
                       "\",\"target_id\":\"" + mini_json::escape_json(target_id) +
                       "\",\"target_title\":\"" + mini_json::escape_json(target_title) +
                       "\",\"mode\":\"" + mini_json::escape_json(mode) + "\"}\n";
    std::lock_guard<std::mutex> lk(out_mtx_);
    outbox_.push_back(std::move(line));
}

void NetClient::send_conv_fetch(const std::string& cid, int limit, bool full) {
    if (cid.empty()) return;
    std::string line = "{\"type\":\"conv_fetch\",\"cid\":\"" + mini_json::escape_json(cid) +
                       "\",\"limit\":" + std::to_string(limit) +
                       ",\"full\":" + (full ? "true" : "false") + "}\n";
    std::lock_guard<std::mutex> lk(out_mtx_);
    if (outbox_.size() < 160) outbox_.push_back(std::move(line));
}

bool NetClient::pop_conv_detail(ConvDetailEvent& out) {
    std::lock_guard<std::mutex> lk(conv_mtx_);
    if (conv_details_.empty()) return false;
    out = std::move(conv_details_.front());
    conv_details_.pop_front();
    return true;
}

TelemetrySnapshot NetClient::snapshot() const {
    std::lock_guard<std::mutex> lk(state_mtx_);
    return state_;
}

bool NetClient::pop_toast(ToastMessage& out) {
    std::lock_guard<std::mutex> lk(toast_mtx_);
    if (toasts_.empty()) return false;
    out = std::move(toasts_.front());
    toasts_.pop_front();
    return true;
}

bool NetClient::pop_voice_event(VoiceNetEvent& out) {
    std::lock_guard<std::mutex> lk(voice_mtx_);
    if (voice_events_.empty()) return false;
    out = std::move(voice_events_.front());
    voice_events_.pop_front();
    return true;
}

bool NetClient::pop_ctrl_cmd(RemoteCtrlCmd& out) {
    std::lock_guard<std::mutex> lk(ctrl_mtx_);
    if (ctrl_cmds_.empty()) return false;
    out = std::move(ctrl_cmds_.front());
    ctrl_cmds_.pop_front();
    return true;
}

void NetClient::set_status_summary(const std::string& summary) {
    std::lock_guard<std::mutex> lk(status_mtx_);
    status_summary_ = summary;
}

void NetClient::udp_beacon_loop() {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(17889);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        close(fd);
        return;
    }
    struct timeval tv{0, 400000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    char buf[512];
    while (!stop_) {
        struct sockaddr_in src{};
        socklen_t slen = sizeof(src);
        ssize_t n = recvfrom(fd, buf, sizeof(buf) - 1, 0, reinterpret_cast<struct sockaddr*>(&src), &slen);
        if (n > 0) {
            buf[n] = '\0';
            int port = 17888;
            char host_name[128]{};
            char ip_str[64]{};
            if (std::sscanf(buf, "AETHER_HOST %d %127s %63s", &port, host_name, ip_str) >= 1) {
                char sender_ip[INET_ADDRSTRLEN]{};
                inet_ntop(AF_INET, &src.sin_addr, sender_ip, sizeof(sender_ip));
                std::string resolved = (ip_str[0] != '\0') ? std::string(ip_str) : std::string(sender_ip);
                std::lock_guard<std::mutex> lk(host_mtx_);
                if (resolved != host_ip_ || port != host_port_) {
                    host_ip_ = resolved;
                    host_port_ = port;
                    reconnect_req_ = true;
                }
            }
        }
    }
    close(fd);
}

void NetClient::handle_json_line(const std::string& line) {
    mini_json::Value root;
    mini_json::Parser parser(line);
    if (!parser.parse(root) || root.type != mini_json::Value::Object) return;

    std::string type = root.str("type");
    if (type == "conv_detail") {
        ConvDetailEvent ev;
        ev.cid = root.str("cid", "");
        ev.full = root.boolean("full", false);
        if (const auto* ms = root.get("messages"); ms && ms->type == mini_json::Value::Array) {
            for (const auto& mv : ms->arr) {
                if (mv.type == mini_json::Value::Object) {
                    ChatMsg cm;
                    cm.role = mv.str("role", "ai");
                    cm.time = mv.str("time", "");
                    cm.text = mv.str("text", "");
                    if (!cm.text.empty()) ev.messages.push_back(std::move(cm));
                }
            }
        }
        std::lock_guard<std::mutex> lk(conv_mtx_);
        if (conv_details_.size() > 8) conv_details_.pop_front();
        conv_details_.push_back(std::move(ev));
        return;
    }
    if (type == "voice_partial" || type == "voice_status" || type == "voice_result") {
        VoiceNetEvent ve;
        if (type == "voice_partial") ve.kind = VoiceNetEvent::Partial;
        else if (type == "voice_status") ve.kind = VoiceNetEvent::Status;
        else ve.kind = VoiceNetEvent::Result;
        ve.seq = root.integer("seq", 0);
        ve.ok = root.boolean("ok", true);
        ve.phase = root.str("phase", "");
        ve.route = root.str("route", "");
        ve.text = root.str("text", "");
        ve.reply = root.str("reply", "");
        ve.target_id = root.str("target_id", "");
        ve.target_title = root.str("target_title", "");
        ve.set_deck = root.integer("deck", -1);
        ve.set_theme = root.integer("theme", -1);
        ve.set_sub = root.integer("sub", -1);
        ve.set_led = root.integer("led", -1);
        std::lock_guard<std::mutex> lk(voice_mtx_);
        voice_events_.push_back(std::move(ve));
        return;
    }

    if (type == "toast") {
        ToastMessage tm;
        tm.ok = root.boolean("ok", true);
        tm.title = root.str("title", "指令完成");
        tm.detail = root.str("detail", "");
        tm.born_time = SDL_GetTicks() / 1000.0;
        std::lock_guard<std::mutex> lk(toast_mtx_);
        toasts_.push_back(std::move(tm));
        return;
    }

    if (type != "state") return;

    TelemetrySnapshot next;
    next.connected = true;
    next.asr_ready = root.boolean("asr_ready", false);
    next.asr_engine = root.str("asr_engine", "CUDA · Whisper");
    {
        std::lock_guard<std::mutex> lk(host_mtx_);
        next.host_addr = host_ip_;
    }
    next.last_rx_ms = SDL_GetTicks();
    next.fleet_state = root.str("fleet_state", "standby");
    next.activity = root.integer("activity", 15);

    if (const auto* h = root.get("host"); h && h->type == mini_json::Value::Object) {
        next.host.name = h->str("name", "Host PC");
        next.host.ip = h->str("ip", next.host_addr);
        next.host.cpu_pct = h->integer("cpu_pct", 0);
        next.host.ram_used_gb = static_cast<float>(h->num("ram_used_gb", 0.0));
        next.host.ram_total_gb = static_cast<float>(h->num("ram_total_gb", 0.0));
        next.host.muted = h->boolean("muted", false);
        next.host.gpu_name = h->str("gpu_name", "GPU");
        next.host.gpu_util = h->integer("gpu_util", 0);
        next.host.gpu_temp = h->integer("gpu_temp", 0);
        next.host.vram_used_mb = h->integer("vram_used_mb", 0);
        next.host.vram_total_mb = h->integer("vram_total_mb", 0);
        next.host.gpu_power_w = static_cast<float>(h->num("gpu_power_w", 0.0));
    }

    if (const auto* ags = root.get("agents"); ags && ags->type == mini_json::Value::Array) {
        for (const auto& a : ags->arr) {
            if (a.type != mini_json::Value::Object) continue;
            AgentInfo ai;
            ai.id = a.str("id");
            ai.full_id = a.str("full_id");
            ai.source = a.str("source", "Agent");
            ai.name = a.str("name", "Unnamed");
            ai.model = a.str("model", "LLM");
            ai.state = a.str("state", "idle");
            ai.elapsed_s = a.integer("elapsed_s", 0);
            ai.steps = a.integer("steps", 0);
            ai.detail = a.str("detail");
            if (const auto* lgs = a.get("logs"); lgs && lgs->type == mini_json::Value::Array) {
                for (const auto& lv : lgs->arr) {
                    if (lv.type == mini_json::Value::String) ai.logs.push_back(lv.s);
                }
            }
            if (const auto* ms = a.get("messages"); ms && ms->type == mini_json::Value::Array) {
                for (const auto& mv : ms->arr) {
                    if (mv.type == mini_json::Value::Object) {
                        ChatMsg cm;
                        cm.role = mv.str("role", "ai");
                        cm.text = mv.str("text", "");
                        if (!cm.text.empty()) ai.messages.push_back(std::move(cm));
                    }
                }
            }
            next.agents.push_back(std::move(ai));
        }
    }

    if (const auto* tgts = root.get("agy_targets"); tgts && tgts->type == mini_json::Value::Array) {
        for (const auto& t : tgts->arr) {
            if (t.type != mini_json::Value::Object) continue;
            AgyTarget at;
            at.id = t.str("id");
            at.title = t.str("title", "Antigravity");
            at.state = t.str("state", "idle");
            at.project_id = t.str("project_id");
            next.agy_targets.push_back(std::move(at));
        }
    }

    if (const auto* nds = root.get("nodes"); nds && nds->type == mini_json::Value::Array) {
        for (const auto& nd : nds->arr) {
            if (nd.type != mini_json::Value::Object) continue;
            NodeInfo ni;
            ni.name = nd.str("name", "node");
            ni.ip = nd.str("ip", "--");
            ni.role = nd.str("role", "Compute");
            ni.online = nd.boolean("online", false);
            ni.rtt_ms = static_cast<float>(nd.num("rtt_ms", -1.0));
            ni.extra = nd.str("extra", "");
            next.nodes.push_back(std::move(ni));
        }
    }

    if (const auto* mcs = root.get("macros"); mcs && mcs->type == mini_json::Value::Array && !mcs->arr.empty()) {
        for (const auto& m : mcs->arr) {
            if (m.type != mini_json::Value::Object) continue;
            MacroInfo mi;
            mi.id = m.str("id");
            mi.title = m.str("title");
            mi.sub = m.str("sub");
            std::string acc = m.str("accent", "0x38F2D6");
            mi.accent_hex = static_cast<uint32_t>(std::strtoul(acc.c_str(), nullptr, 0));
            next.macros.push_back(std::move(mi));
        }
    } else {
        next.macros = default_macros();
    }

    std::lock_guard<std::mutex> lk(state_mtx_);
    state_ = std::move(next);
}

void NetClient::tcp_client_loop() {
    while (!stop_) {
        std::string ip;
        int port = 17888;
        {
            std::lock_guard<std::mutex> lk(host_mtx_);
            ip = host_ip_;
            port = host_port_;
        }
        reconnect_req_ = false;
        if (ip.empty()) {
            {
                std::lock_guard<std::mutex> lk(state_mtx_);
                state_.connected = false;
                state_.host_addr = "自动发现主机中...";
            }
            for (int i = 0; i < 10 && !stop_ && !reconnect_req_; ++i) usleep(100000);
            continue;
        }

        int fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) { usleep(500000); continue; }

        int flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        struct sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(static_cast<uint16_t>(port));
        if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) {
            close(fd);
            usleep(1000000);
            continue;
        }

        int rc = connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr));
        bool ok = (rc == 0);
        if (!ok && errno == EINPROGRESS) {
            fd_set wfds;
            FD_ZERO(&wfds);
            FD_SET(fd, &wfds);
            struct timeval tv{1, 500000};
            if (select(fd + 1, nullptr, &wfds, nullptr, &tv) > 0) {
                int err = 0;
                socklen_t elen = sizeof(err);
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
                ok = (err == 0);
            }
        }

        if (!ok) {
            close(fd);
            {
                std::lock_guard<std::mutex> lk(state_mtx_);
                state_.connected = false;
                state_.host_addr = ip;
            }
            for (int i = 0; i < 15 && !stop_ && !reconnect_req_; ++i) usleep(100000);
            continue;
        }

        int nodelay = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
        std::string rx_buf;
        char tmp[4096];

        while (!stop_ && !reconnect_req_) {
            // Flush outbox
            std::string to_send;
            {
                std::lock_guard<std::mutex> lk(out_mtx_);
                while (!outbox_.empty()) {
                    to_send += outbox_.front();
                    outbox_.pop_front();
                }
            }
            if (!to_send.empty()) {
                ssize_t wn = send(fd, to_send.data(), to_send.size(), MSG_NOSIGNAL);
                if (wn < 0 && errno != EAGAIN && errno != EWOULDBLOCK) break;
            }

            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(fd, &rfds);
            struct timeval tv{0, 15000};
            int sr = select(fd + 1, &rfds, nullptr, nullptr, &tv);
            if (sr > 0 && FD_ISSET(fd, &rfds)) {
                ssize_t rn = recv(fd, tmp, sizeof(tmp), 0);
                if (rn <= 0) break;
                rx_buf.append(tmp, static_cast<size_t>(rn));
                size_t nl;
                while ((nl = rx_buf.find('\n')) != std::string::npos) {
                    std::string line = rx_buf.substr(0, nl);
                    rx_buf.erase(0, nl + 1);
                    if (!line.empty()) handle_json_line(line);
                }
            }
        }

        close(fd);
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            state_.connected = false;
        }
        for (int i = 0; i < 8 && !stop_ && !reconnect_req_; ++i) usleep(100000);
    }
}

void NetClient::ctrl_server_loop() {
    int srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0) return;
    int yes = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(ctrl_port_));
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(srv, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0 || listen(srv, 4) != 0) {
        close(srv);
        return;
    }

    while (!stop_) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(srv, &rfds);
        struct timeval tv{0, 200000};
        if (select(srv + 1, &rfds, nullptr, nullptr, &tv) <= 0) continue;
        int cfd = accept(srv, nullptr, nullptr);
        if (cfd < 0) continue;
        struct timeval rtv{0, 500000};
        setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &rtv, sizeof(rtv));
        char buf[512]{};
        ssize_t n = recv(cfd, buf, sizeof(buf) - 1, 0);
        if (n > 0) {
            std::istringstream iss(std::string(buf, static_cast<size_t>(n)));
            std::string line;
            while (std::getline(iss, line)) {
                while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
                if (line.empty()) continue;
                std::istringstream ls(line);
                std::string cmd, arg;
                ls >> cmd;
                std::getline(ls, arg);
                if (!arg.empty() && arg[0] == ' ') arg.erase(0, 1);
                if (cmd == "STATUS") {
                    std::string s;
                    {
                        std::lock_guard<std::mutex> lk(status_mtx_);
                        s = status_summary_ + "\n";
                    }
                    send(cfd, s.data(), s.size(), MSG_NOSIGNAL);
                } else {
                    {
                        std::lock_guard<std::mutex> lk(ctrl_mtx_);
                        ctrl_cmds_.push_back({cmd, arg});
                    }
                    const char* ack = "OK\n";
                    send(cfd, ack, 3, MSG_NOSIGNAL);
                }
            }
        }
        close(cfd);
    }
    close(srv);
}

} // namespace aether
