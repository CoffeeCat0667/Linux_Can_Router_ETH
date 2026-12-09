#include "CanRouter.h"

#include <cstdio>
#include <cstring>
#include <ctime>

namespace {

const size_t kMaxPacket = 1472;   // 协议单包上限，超过会触发 IP 分片

int64_t nowMs()
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

int hexVal(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string toHex(const uint8_t* data, size_t len)
{
    static const char kHex[] = "0123456789abcdef";
    std::string s(len * 2, '0');
    for (size_t i = 0; i < len; ++i) {
        s[i * 2]     = kHex[data[i] >> 4];
        s[i * 2 + 1] = kHex[data[i] & 0x0F];
    }
    return s;
}

/// "0x123" -> 数值；格式或位宽不对返回 false
bool parseHexId(const std::string& s, uint32_t& out)
{
    if (s.size() < 3 || s[0] != '0' || (s[1] != 'x' && s[1] != 'X')) return false;

    uint32_t v = 0;
    for (size_t i = 2; i < s.size(); ++i) {
        int d = hexVal(s[i]);
        if (d < 0) return false;
        v = (v << 4) | static_cast<uint32_t>(d);
        if (v > CAN_EFF_MASK) return false;
    }
    out = v;
    return true;
}

/// 十六进制字符串 -> 字节；长度必须偶数、字符必须合法
bool parseHexData(const std::string& s, uint8_t* data)
{
    if (s.size() % 2 != 0) return false;

    for (size_t i = 0; i < s.size() / 2; ++i) {
        int hi = hexVal(s[i * 2]);
        int lo = hexVal(s[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        data[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

nlohmann::json frameToJson(const std::string& bus, const CanBus::Rx& rx)
{
    char idbuf[16];
    snprintf(idbuf, sizeof(idbuf), "0x%x", rx.id);

    nlohmann::json f;
    f["bus"]  = bus;
    f["type"] = rx.fd ? "fd" : "classic";
    f["id"]   = idbuf;
    if (rx.ext) f["ext"] = true;          // 标准帧省掉 ext，省带宽
    f["dlc"]  = rx.len;
    f["data"] = toHex(rx.data, rx.len);
    return f;
}

std::string makeCanPacket(int64_t timestamp, const nlohmann::json& frames)
{
    nlohmann::json pkt;
    pkt["cmd"]       = "can";
    pkt["timestamp"] = timestamp;
    pkt["frames"]    = frames;
    return pkt.dump();
}

}   // namespace

CanRouter::CanRouter(uint16_t udp_port, const std::vector<std::string>& bus_names)
    : udp_(udp_port)
{
    if (!udp_.ok()) {
        error_ = "UDP 端口打开失败: " + std::to_string(udp_port);
        return;
    }

    for (const auto& name : bus_names) {
        auto bus = std::make_unique<CanBus>(name);
        if (!bus->ok()) {
            error_ = "CAN 接口打开失败: " + name;
            return;
        }
        bus->enableFd();   // 打不开 FD 不影响经典帧收发，不当成失败
        buses_.emplace_back(name, std::move(bus));
    }

    ok_ = true;
}

void CanRouter::poll()
{
    std::string raw;
    UdpJson::Peer from;
    while (udp_.recvNonBlocking(raw, from))
        onUdp(raw, from);

    pushCanToHost();
}

void CanRouter::onUdp(const std::string& raw, const UdpJson::Peer& from)
{
    if (raw.empty() || raw.size() > kMaxPacket) return;                  // 校验 1：长度

    nlohmann::json j;
    try {
        j = nlohmann::json::parse(raw);
    } catch (...) {
        return;                                                         // 校验 2：JSON 合法
    }
    if (!j.is_object()) return;

    if (!j.contains("timestamp") || !j["timestamp"].is_number_integer()) return;
    if (j["timestamp"].get<int64_t>() < 0) return;                      // 校验 9：时间戳

    const std::string cmd = j.value("cmd", std::string());              // 校验 3：cmd
    if (cmd == "heartbeat") {
        udp_.send(raw, from);        // 结构与时间戳原样带回，不重新组装
        host_ = from;
        host_seen_ = true;
        last_hb_ms_ = nowMs();
    } else if (cmd == "can") {
        onCanCommand(j);
    }
    // 其它 cmd 直接丢弃
}

void CanRouter::onCanCommand(const nlohmann::json& j)
{
    auto it = j.find("frames");
    if (it == j.end() || !it->is_array() || it->empty()) return;        // 校验 4

    // 先整包校验，任一条不合法整包丢弃；校验通过再统一往总线写
    struct Out { CanBus* bus; CanBus::Rx rx; };
    std::vector<Out> out;
    out.reserve(it->size());

    for (const auto& f : *it) {
        if (!f.is_object()) return;

        CanBus* bus = findBus(f.value("bus", std::string()));           // 校验 5
        if (!bus) return;

        const std::string type = f.value("type", std::string());
        if (type != "classic" && type != "fd") return;

        CanBus::Rx rx;
        rx.fd  = (type == "fd");
        rx.ext = f.value("ext", false);                                 // 缺省按标准帧

        if (!f.contains("id") || !f["id"].is_string()) return;          // 校验 6
        if (!parseHexId(f["id"].get<std::string>(), rx.id)) return;
        if (rx.id > (rx.ext ? CAN_EFF_MASK : CAN_SFF_MASK)) return;

        if (!f.contains("dlc") || !f["dlc"].is_number_integer()) return; // 校验 7
        const int64_t dlc = f["dlc"].get<int64_t>();
        if (dlc < 0 || dlc > (rx.fd ? 64 : 8)) return;
        rx.len = static_cast<uint8_t>(dlc);

        if (!f.contains("data") || !f["data"].is_string()) return;      // 校验 8
        const std::string data = f["data"].get<std::string>();
        if (data.size() != static_cast<size_t>(dlc) * 2) return;
        if (!parseHexData(data, rx.data)) return;

        out.push_back({bus, rx});
    }

    for (const auto& o : out)
        o.bus->sendRx(o.rx);
}

void CanRouter::pushCanToHost()
{
    struct Item { std::string bus; CanBus::Rx rx; };
    std::vector<Item> items;

    CanBus::Rx rx;
    for (auto& b : buses_)
        while (b.second->readRx(rx, true))
            items.push_back({b.first, rx});

    if (items.empty()) return;

    // 1 s 没收到心跳 = 主机离线：总线数据直接丢，不缓存（协议 §4）
    if (!host_seen_ || nowMs() - last_hb_ms_ > 1000) return;

    nlohmann::json frames = nlohmann::json::array();
    int64_t ts = nowMs();

    for (const auto& it : items) {
        nlohmann::json next = frames;
        next.push_back(frameToJson(it.bus, it.rx));

        if (makeCanPacket(ts, next).size() > kMaxPacket) {
            udp_.send(makeCanPacket(ts, frames), host_);
            ts = nowMs();
            frames = nlohmann::json::array();
            frames.push_back(frameToJson(it.bus, it.rx));
        } else {
            frames = std::move(next);
        }
    }

    if (!frames.empty())
        udp_.send(makeCanPacket(ts, frames), host_);
}

CanBus* CanRouter::findBus(const std::string& name)
{
    for (auto& b : buses_)
        if (b.first == name) return b.second.get();
    return nullptr;
}
