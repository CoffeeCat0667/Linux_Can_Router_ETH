#pragma once

#include "CanBus.h"
#include "UdpJson.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

/**
 * CAN 路由器（协议见 docs/can_router_protocol.md）
 *
 * 两条线：
 *   主机 --UDP JSON--> 路由器 --CAN--> 总线
 *   总线 --CAN--> 路由器 --UDP JSON--> 主机（收到心跳后才发，1 s 没心跳就停）
 */
class CanRouter
{
public:
    /**
     * @param udp_port  监听端口（协议示例 9000）
     * @param bus_names 要打开的 CAN 接口，如 {"can0", "can1"}
     */
    CanRouter(uint16_t udp_port, const std::vector<std::string>& bus_names);

    bool ok() const { return ok_; }
    const std::string& error() const { return error_; }

    /// 跑一轮：收 UDP 命令、把总线上的帧打包回传给主机。调用方循环调用即可
    void poll();

private:
    void onUdp(const std::string& raw, const UdpJson::Peer& from);
    void onCanCommand(const nlohmann::json& j);
    void pushCanToHost();

    CanBus* findBus(const std::string& name);

    UdpJson udp_;
    std::vector<std::pair<std::string, std::unique_ptr<CanBus>>> buses_;
    UdpJson::Peer host_ = {};      // 最近一次心跳的来源地址
    bool          host_seen_ = false;
    int64_t       last_hb_ms_ = 0;
    bool          ok_ = false;
    std::string   error_;
};
