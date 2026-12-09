#include "CanRouter.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <unistd.h>

/**
 * CAN 路由器入口
 *
 *   ./Can_Router [端口] [总线...]
 *   ./Can_Router                      // udp/9000，can0 + can1
 *   ./Can_Router 9000 can0            // 只开 can0
 */
int main(int argc, char** argv)
{
    uint16_t port = 9000;
    std::vector<std::string> buses{"can0", "can1"};

    if (argc >= 2) port = static_cast<uint16_t>(std::atoi(argv[1]));
    if (argc >= 3) {
        buses.clear();
        for (int i = 2; i < argc; ++i) buses.emplace_back(argv[i]);
    }

    CanRouter router(port, buses);
    if (!router.ok()) {
        fprintf(stderr, "启动失败: %s\n", router.error().c_str());
        return 1;
    }

    fprintf(stderr, "CAN 路由器启动: udp/%u", port);
    for (const auto& b : buses) fprintf(stderr, " %s", b.c_str());
    fprintf(stderr, "\n");

    for (;;) {
        router.poll();
        usleep(1000);   // 1 kHz 轮询，够用且几乎不吃 CPU
    }
}
