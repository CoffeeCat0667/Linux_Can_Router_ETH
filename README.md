# Linux CAN Router (ETH)

在 armhf Linux 上用 **UDP + JSON** 收发 CAN 帧的路由器。上位机通过以太网下发 JSON，路由器把帧写进 SocketCAN 总线；总线上的帧再打包成 JSON 回传给上位机。经典 CAN 与 CAN FD 都支持。

## 特性

- **零第三方运行时依赖**：只链接 libc / libstdc++，JSON 库是头文件内置（`third_party/`）
- **单进程单线程**：1 kHz 轮询，无锁、无队列
- **合包**：一包可带 1~N 条帧，整包 ≤ 1472 B，不触发 IP 分片
- **心跳闸门**：收到心跳才回传总线数据，1 s 收不到心跳自动停发并丢弃（不缓存）
- **整包校验**：协议校验任一条不过就整包丢弃，不会出现半包写进总线

## 目录结构

```
├── Entry.cpp                  # 程序入口（main）
├── Middleware/
│   ├── Inc/CanBus.h           # SocketCAN 薄封装（classic + CAN FD）
│   ├── Inc/UdpJson.h          # UDP 收发薄封装
│   └── Src/
├── Software/
│   ├── Inc/CanRouter.h
│   └── Src/CanRouter.cpp      # 协议实现：心跳 / CAN 转发 / 合包
├── cmake/armhf.toolchain.cmake
├── docs/can_router_protocol.md
└── third_party/nlohmann/json.hpp
```

## 构建

依赖：CMake ≥ 3.16、`arm-linux-gnueabihf` 工具链

```bash
sudo apt install g++-arm-linux-gnueabihf      # Ubuntu/Debian

cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=cmake/armhf.toolchain.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

产物 `build/Can_Router`：ELF 32-bit ARM EABI5、硬浮点 ABI（VFPv3-D16）、**静态链接**。

工具链默认带 `-static`：目标板的 glibc / libstdc++ 往往比编译机旧（例如报 `GLIBC_2.32 not found`、`GLIBCXX_3.4.29 not found`），动态链接的产物拷上去直接起不来。本项目不用 `getaddrinfo` / `dlopen` / NSS，静态链接没有副作用，产物拷到任何 armhf Linux 都能跑。

想在 x86 上直接调试，去掉 `-DCMAKE_TOOLCHAIN_FILE` 重新配置即可。

## 运行

```bash
./Can_Router [端口] [总线...]

./Can_Router                  # udp/9000，can0 + can1
./Can_Router 9000 can0        # 只开 can0
```

总线需要先起来：

```bash
sudo ip link set can0 up type can bitrate 1000000
# 本地联调可以用虚拟总线
sudo ip link add dev vcan0 type vcan
sudo ip link set vcan0 up
```

## 协议速览

路由器监听 `9000/udp`，回包发回请求的源 IP:端口（不另开端口），载荷是单行 UTF-8 JSON。

```jsonc
// 心跳：主机 10 Hz 发，路由器原样回传
{"cmd":"heartbeat","timestamp":1796800000123}

// CAN 数据：双向同构，方向由谁发出决定
{"cmd":"can","timestamp":1796800000123,"frames":[
  {"bus":"can0","type":"classic","id":"0x123","dlc":4,"data":"01020304"},
  {"bus":"can0","type":"classic","id":"0x18ff00aa","ext":true,"dlc":2,"data":"a5ff"},
  {"bus":"can1","type":"fd","id":"0x18daf110","ext":true,"dlc":16,"data":"a1b2c3d4e5f60718293a4b5c6d7e8f90"}
]}
```

完整定义（校验规则、合包策略、断链重连）见 [docs/can_router_protocol.md](docs/can_router_protocol.md)。

## 许可证

[MIT](LICENSE)
