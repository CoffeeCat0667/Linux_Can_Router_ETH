#pragma once

#include <linux/can.h>
#include <linux/can/raw.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
#include <cstdint>
#include <string>
#include <vector>

/**
 * SocketCAN 薄封装类
 *
 * 用法：
 *   CanBus can("vcan0");                        // 打开接口
 *   if (!can.ok()) { ... }                      // 打开失败处理
 *
 *   can.send(0x123, {0xDE, 0xAD, 0xBE, 0xEF});  // 发送
 *   CanBus::Frame f;
 *   if (can.readBlocking(f)) { ... }            // 阻塞收
 *   if (can.readNonBlocking(f)) { ... }         // 非阻塞收
 */
class CanBus
{
public:
    /// 收发共用的报文结构（直接复用内核的 can_frame，不额外造轮子）
    using Frame = struct can_frame;

    /**
     * 构造函数：打开 CAN 接口
     * @param ifname 接口名，如 "vcan0"、"can0"
     *
     * 内部完成固定三步：socket → ioctl(SIOCGIFINDEX) → bind
     * 出错时不抛异常，事后用 ok() 检查（嵌入式项目普遍禁用异常，保持一致）
     */
    explicit CanBus(const std::string& ifname)
    {
        // 1. 创建原始 CAN 套接字（首次调用会触发内核自动加载 can_raw 模块）
        sock_ = socket(PF_CAN, SOCK_RAW, CAN_RAW);
        if (sock_ < 0) return;

        // 2. 接口名 → 接口编号（bind 需要编号而不是名字）
        struct ifreq ifr;
        memset(&ifr, 0, sizeof(ifr));
        strncpy(ifr.ifr_name, ifname.c_str(), IFNAMSIZ - 1);
        if (ioctl(sock_, SIOCGIFINDEX, &ifr) < 0) { close(); return; }

        // 3. 绑定到该接口（can_ifindex 填 0 则绑所有 CAN 接口）
        struct sockaddr_can addr = {};
        addr.can_family  = AF_CAN;
        addr.can_ifindex = ifr.ifr_ifindex;
        if (bind(sock_, (struct sockaddr*)&addr, sizeof(addr)) < 0) { close(); return; }
    }

    /// 析构：关闭套接字，释放内核资源
    ~CanBus() { close(); }

    /// 禁止拷贝：一个 socket 只归一个对象管理，防止重复 close
    CanBus(const CanBus&) = delete;
    CanBus& operator=(const CanBus&) = delete;

    /// 构造是否成功（bind 失败、接口不存在等都会导致 false）
    bool ok() const { return sock_ >= 0; }

    /// 上一次操作是否发生了真错误（与"非阻塞无数据"区分开）
    bool hasError() const { return last_errno_ != 0 && last_errno_ != EAGAIN; }

    /**
     * 发送一帧
     * @param id       报文 ID：<=0x7FF 自动按标准帧发送；>0x7FF 自动置扩展帧标志
     * @param data     数据内容，最多 8 字节（超出部分丢弃）
     * @return true 发送成功；false 失败（可用 hasError()/errno 排查）
     */
    bool send(uint32_t id, const std::vector<uint8_t>& data)
    {
        if (!ok()) return false;

        Frame frame = {};
        if (id > 0x7FF)
            frame.can_id = (id & 0x1FFFFFFF) | CAN_EFF_FLAG;   // 扩展帧：必须带标志
        else
            frame.can_id = id & 0x7FF;                         // 标准帧

        frame.can_dlc = static_cast<uint8_t>(data.size() > 8 ? 8 : data.size());
        memcpy(frame.data, data.data(), frame.can_dlc);

        return write(sock_, &frame, sizeof(frame)) == sizeof(frame);
    }

    /**
     * 阻塞读：没有报文时一直等待，收到一帧才返回
     * 适合专职收帧的线程
     * @param frame 出参：收到的报文
     * @return true 收到一帧；false 读出错（socket 已失效等）
     */
    bool readBlocking(Frame& frame)
    {
        if (!ok()) return false;
        restoreBlocking();                        // 恢复为阻塞模式
        ssize_t n = read(sock_, &frame, sizeof(frame));
        if (n < 0) { last_errno_ = errno; return false; }
        last_errno_ = 0;
        return n == sizeof(frame);
    }

    /**
     * 非阻塞读：没有报文立即返回 false，绝不卡住
     * 适合主循环里"顺手收一下，接着干别的"
     * @param frame 出参：收到的报文（无数据时内容无效）
     * @return true 收到一帧；false 没数据（errno==EAGAIN）或出错（hasError()==true）
     */
    bool readNonBlocking(Frame& frame)
    {
        if (!ok()) return false;
        setNonBlocking();                         // 打上 O_NONBLOCK 标志
        ssize_t n = read(sock_, &frame, sizeof(frame));
        if (n < 0) { last_errno_ = errno; return false; }   // EAGAIN = 暂无数据
        last_errno_ = 0;
        return n == sizeof(frame);
    }

    // ===== 下面是 CAN FD 用的接口（现有 Frame/can_frame 那套保持不动） =====

    /// 统一帧：classic 和 FD 拉平成一种表示，路由器两侧收发都用它
    struct Rx
    {
        uint32_t id  = 0;        // 不含 CAN_EFF_FLAG
        bool     ext = false;    // 29 位扩展帧
        bool     fd  = false;    // CAN FD
        uint8_t  len = 0;        // 字节数 0~8（classic）/ 0~64（FD）
        uint8_t  data[64] = {};
    };

    /// 打开 CAN FD 收发（构造后调用一次）。控制器不支持 FD 时经典帧照常工作
    bool enableFd()
    {
        if (!ok()) return false;

        int on = 1;
        if (setsockopt(sock_, SOL_CAN_RAW, CAN_RAW_FD_FRAMES, &on, sizeof(on)) < 0) {
            last_errno_ = errno;
            return false;
        }
        return true;
    }

    /// 发一帧：按 rx.fd 自动选 can_frame / canfd_frame（内核按长度区分经典帧与 FD 帧）
    bool sendRx(const Rx& rx)
    {
        if (!ok()) return false;

        ssize_t n;
        if (rx.fd) {
            struct canfd_frame f = {};
            f.can_id = (rx.id & CAN_EFF_MASK) | (rx.ext ? CAN_EFF_FLAG : 0);
            f.len    = rx.len > 64 ? 64 : rx.len;
            memcpy(f.data, rx.data, f.len);
            n = write(sock_, &f, sizeof(f));
        } else {
            struct can_frame f = {};
            f.can_id  = rx.ext ? ((rx.id & CAN_EFF_MASK) | CAN_EFF_FLAG)
                               : (rx.id & CAN_SFF_MASK);
            f.can_dlc = rx.len > 8 ? 8 : rx.len;
            memcpy(f.data, rx.data, f.can_dlc);
            n = write(sock_, &f, sizeof(f));
        }

        if (n < 0) { last_errno_ = errno; return false; }
        last_errno_ = 0;
        return true;
    }

    /**
     * 收一帧，classic 和 FD 都能收（FD 帧要靠 enableFd() 打开）
     * @param rx 出参
     * @param nonblocking true = 没数据立即返回 false
     * @return true 收到；false 没数据或出错（用 hasError() 区分）
     */
    bool readRx(Rx& rx, bool nonblocking = false)
    {
        if (!ok()) return false;

        uint8_t buf[CANFD_MTU];
        ssize_t n = recv(sock_, buf, sizeof(buf), nonblocking ? MSG_DONTWAIT : 0);
        if (n < 0) { last_errno_ = errno; return false; }
        last_errno_ = 0;

        if (n == CANFD_MTU) {
            struct canfd_frame f;
            memcpy(&f, buf, sizeof(f));
            rx.fd  = true;
            rx.len = f.len > 64 ? 64 : f.len;
            memcpy(rx.data, f.data, rx.len);
            rx.id  = f.can_id & CAN_EFF_MASK;
            rx.ext = (f.can_id & CAN_EFF_FLAG) != 0;
            return true;
        }
        if (n == CAN_MTU) {
            struct can_frame f;
            memcpy(&f, buf, sizeof(f));
            rx.fd  = false;
            rx.len = f.can_dlc > 8 ? 8 : f.can_dlc;
            memcpy(rx.data, f.data, rx.len);
            rx.id  = f.can_id & CAN_EFF_MASK;
            rx.ext = (f.can_id & CAN_EFF_FLAG) != 0;
            return true;
        }
        return false;   // 长度既不是 CAN_MTU 也不是 CANFD_MTU，不该发生
    }

private:
    /// 给套接字打上非阻塞标志（幂等，重复设置无副作用）
    void setNonBlocking()
    {
        if (!nonblocking_) {
            int flags = fcntl(sock_, F_GETFL, 0);
            fcntl(sock_, F_SETFL, flags | O_NONBLOCK);
            nonblocking_ = true;
        }
    }

    /// 恢复阻塞模式
    void restoreBlocking()
    {
        if (nonblocking_) {
            int flags = fcntl(sock_, F_GETFL, 0);
            fcntl(sock_, F_SETFL, flags & ~O_NONBLOCK);
            nonblocking_ = false;
        }
    }

    void close()
    {
        if (sock_ >= 0) { ::close(sock_); sock_ = -1; }
    }

    int  sock_       = -1;    // 套接字描述符，-1 = 未打开
    bool nonblocking_ = false; // 当前是否处于非阻塞模式
    int  last_errno_  = 0;    // 最近一次操作的 errno，用于错误诊断
};
