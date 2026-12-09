#pragma once

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
#include <cstdint>
#include <string>

/**
 * UDP 收发薄封装类（IPv4 单播）
 *
 * 载荷就是一段 JSON 文本，本类只搬字节，不解析也不组装——解析交给业务层
 * （或以后引入的 JSON 库）。
 *
 * 用法：
 *   UdpJson sock(9000);                              // 绑定 9000 端口收包
 *   if (!sock.ok()) { ... }                          // 打开失败处理
 *
 *   UdpJson::Peer from;
 *   std::string json;
 *   if (sock.recvBlocking(json, from))               // 收到请求
 *       sock.send("{\"cmd\":\"heartbeat\"}", from);  // 原路回给发送方
 *
 *   sock.send(payload, "192.168.1.10", 8000);        // 主动发给已知对端
 */
class UdpJson
{
public:
    /// 对端地址（IPv4）；收到报文时带出来，再丢回 send() 就是"原路回包"
    using Peer = struct sockaddr_in;

    /**
     * 构造函数：建 socket，bind_port 非 0 时顺便 bind
     * @param bind_port 本地监听端口；填 0 表示不绑定（纯发送端）
     *
     * 与 CanBus 一致：出错不抛异常，事后用 ok() 检查
     */
    explicit UdpJson(uint16_t bind_port = 0)
    {
        sock_ = socket(AF_INET, SOCK_DGRAM, 0);
        if (sock_ < 0) return;
        if (bind_port == 0) return;   // 纯发送端不需要 bind，内核发第一包时自动分配端口

        Peer addr = {};
        addr.sin_family      = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        addr.sin_port        = htons(bind_port);
        if (bind(sock_, (struct sockaddr*)&addr, sizeof(addr)) < 0) { close(); return; }
    }

    /// 析构：关闭套接字
    ~UdpJson() { close(); }

    /// 禁止拷贝：一个 socket 只归一个对象管理，防止重复 close
    UdpJson(const UdpJson&) = delete;
    UdpJson& operator=(const UdpJson&) = delete;

    /// 构造是否成功（端口被占用、权限不足等都会导致 false）
    bool ok() const { return sock_ >= 0; }

    /// 上一次操作是否发生了真错误（与"非阻塞无数据"区分开）
    bool hasError() const { return last_errno_ != 0 && last_errno_ != EAGAIN; }

    /**
     * 发送一段 JSON 文本给已知对端
     * @param to 目标地址，可以是 recv 带出来的 from（原路回包）
     * @return true 发送成功；false 失败
     */
    bool send(const std::string& json, const Peer& to)
    {
        if (!ok()) return false;

        ssize_t n = sendto(sock_, json.data(), json.size(), 0,
                           (const struct sockaddr*)&to, sizeof(to));
        if (n < 0) { last_errno_ = errno; return false; }
        last_errno_ = 0;
        return static_cast<size_t>(n) == json.size();
    }

    /// 发送给 "ip:port"，省得业务层自己填 sockaddr_in
    bool send(const std::string& json, const std::string& ip, uint16_t port)
    {
        Peer to = {};
        to.sin_family = AF_INET;
        to.sin_port   = htons(port);
        if (inet_pton(AF_INET, ip.c_str(), &to.sin_addr) != 1) {
            last_errno_ = EINVAL;
            return false;
        }
        return send(json, to);
    }

    /**
     * 阻塞收：没有报文就一直等，收到一包才返回
     * @param json 出参：收到的 JSON 文本
     * @param from 出参：源地址，直接传给 send() 即可原路回包
     * @return true 收到；false 出错
     */
    bool recvBlocking(std::string& json, Peer& from)
    {
        return recv(json, from, 0);
    }

    /**
     * 非阻塞收：没有报文立即返回 false，绝不卡住
     * @return true 收到；false 没数据（EAGAIN）或出错（用 hasError() 区分）
     */
    bool recvNonBlocking(std::string& json, Peer& from)
    {
        return recv(json, from, MSG_DONTWAIT);
    }

private:
    bool recv(std::string& json, Peer& from, int flags)
    {
        if (!ok()) return false;

        char buf[2048];   // 协议单包上限 1472 B，这里留余量；超长包会被内核截断
        socklen_t len = sizeof(from);
        ssize_t n = recvfrom(sock_, buf, sizeof(buf), flags, (struct sockaddr*)&from, &len);
        if (n < 0) { last_errno_ = errno; return false; }

        last_errno_ = 0;
        json.assign(buf, static_cast<size_t>(n));
        return true;
    }

    void close()
    {
        if (sock_ >= 0) { ::close(sock_); sock_ = -1; }
    }

    int sock_        = -1;   // 套接字描述符，-1 = 未打开
    int last_errno_  = 0;    // 最近一次操作的 errno，用于错误诊断
};
