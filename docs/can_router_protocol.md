# CAN 路由器 UDP 协议 v1.0

> 主机 ↔ CAN 路由器，UDP 传 JSON。双向共用同一套外壳，靠 `cmd` 区分命令。

## 0. 一页速览

| 项目 | 规格 |
| --- | --- |
| 传输层 | UDP 单播 |
| 路由器监听 | 9000/udp（示例端口，可配置） |
| 回包地址 | 路由器发回**收到请求的源 IP:端口**，不另开端口 |
| 编码 | UTF-8 JSON，单行无缩进 |
| 命令 | `heartbeat` / `can` |
| 心跳 | 主机 10 Hz（100 ms）发，路由器逐包回传 |
| 断链 | 主机 300 ms 收不到回传 → 重连；路由器 1 s 收不到心跳 → 停发 |
| 合包 | 一包可带 1~N 条 CAN 帧，**整包只有一个时间戳** |
| 单包上限 | 1472 B（不触发 IP 分片） |
| 时间戳 | UNIX 毫秒，UTC |

---

## 1. 报文

### 1.1 外壳

所有报文都是 `cmd` + `timestamp` + 各自的内容：

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `cmd` | string | `heartbeat` 或 `can` |
| `timestamp` | int | UNIX 毫秒 |

### 1.2 心跳（主机 → 路由器）

10 Hz 发送：

```json
{"cmd":"heartbeat","timestamp":1796800000123}
```

### 1.3 心跳回传（路由器 → 主机）

```json
{"cmd":"heartbeat","timestamp":1796800000123}
```

结构与请求**完全一致**，时间戳**原样带回主机发来的值**（不是路由器的当前时刻）。主机用 `now - timestamp` 得到 RTT，顺便能区分"通了但慢"和"断了"。

### 1.4 CAN 数据（双向同构）

```text
{"cmd":"can","timestamp":1796800000123,"frames":[ … ]}
```

主机发出的是"要路由器写到总线上的帧"，路由器发出的是"从总线上读到的帧"。结构一样，方向由谁发出决定，**不额外加方向字段**。

`frames` 是数组，至少 1 条，多条即合包。

---

## 2. frames 条目

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `bus` | string | 总线名，如 `can0`、`can1` |
| `type` | string | `classic`（经典 CAN）或 `fd`（CAN FD） |
| `id` | string | CAN 标识符，十六进制字符串，如 `"0x200"` |
| `ext` | bool | 可选，默认 `false`。扩展帧写 `true` |
| `dlc` | int | 负荷**字节数**，不是 CAN FD 的 DLC 编码 |
| `data` | string | 负荷内容，小写十六进制、无空格，长度 = `2*dlc` |

**`id` 用十六进制字符串**：`0x` 前缀 + 小写十六进制数字，如 `"0x200"`、`"0x18ff00aa"`。CAN 这一行（`candump`、分析仪、过滤掩码）本来就全按十六进制读写，29 位 ID 写成十进制既难核对又容易看错位。

`ext=false` 时数值取 0~0x7FF（11 位），`ext=true` 时取 0~0x1FFFFFFF（29 位）。标准帧和扩展帧的值域有重叠——同样一个 `"0x100"`，可能是标准帧也可能是扩展帧，光看数值分不出来，所以必须有一位显式声明。常见的标准帧省掉 `ext` 即可。

**`dlc`**：用实际字节数，classic 0~8、fd 0~64。CAN FD 那套 DLC 编码（0~15 映射到 8/12/16/20/24/32/48/64）只存在于总线上，SocketCAN 的 `canfd_frame.len` 本来就是字节数，两端直接对应，不用查表。

---

## 3. 合包

- 一包 1~N 条帧，整包共用一个 `timestamp`。
- 时间戳取该包的**生成时刻**：主机下发时是发送时刻，路由器回传时是包内第一帧从总线读到的时刻。
- 单包总长 ≤ 1472 B，塞满就开下一包。实测上限：最大的标准帧约 78 B/条，一包最多 18 条；最大的 FD 帧约 202 B/条，一包最多 7 条。
- 不积压时单帧一包，积压时尽量塞满。这是路由器侧的发送策略，协议不强制。
- 数组顺序 = 发送顺序，接收端按序处理，不重排。UDP 本身不保证跨包到达顺序，跨包乱序由应用容忍。

---

## 4. 心跳与重连

**主机侧**

- 每 100 ms 发一次 `heartbeat`，与 CAN 数据共用同一个 socket。
- 收到回传即链路正常，记录 RTT。
- **连续 300 ms（3 个周期）没收到回传 → 判定断链 → 重连**：重建 socket（或重新解析路由器地址），清空未发队列，立刻恢复心跳，直到重新收到回传。

**路由器侧**

- 收到 `heartbeat` 立即回传，不节流。
- **1 s（10 个周期）没收到主机心跳 → 判定主机离线**：停止向该地址回传 CAN 数据，总线上的数据直接丢弃、不缓存。收到心跳后自动恢复。

两边各自独立地用"收不到对方心跳"判链，不互相依赖。

---

## 5. 示例

心跳报文见 §1.2 / §1.3。下面是 CAN 数据的三种典型包型。

### 5.1 下发：3 条帧合包（319 B）

classic 11 位、classic 29 位、CAN FD 各一条：

```json
{"cmd":"can","timestamp":1796800000123,"frames":[{"bus":"can0","type":"classic","id":"0x123","dlc":8,"data":"0102030405060708"},{"bus":"can0","type":"classic","id":"0x18ff00aa","ext":true,"dlc":2,"data":"a5ff"},{"bus":"can1","type":"fd","id":"0x18daf110","ext":true,"dlc":16,"data":"a1b2c3d4e5f60718293a4b5c6d7e8f90"}]}
```

### 5.2 回传：2 条帧合包（268 B）

路由器侧积压时的样子：

```json
{"cmd":"can","timestamp":1796800000126,"frames":[{"bus":"can0","type":"classic","id":"0x321","dlc":8,"data":"deadbeef00ff1234"},{"bus":"can1","type":"fd","id":"0x18fef100","ext":true,"dlc":32,"data":"00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"}]}
```

### 5.3 单帧（115 B）

```json
{"cmd":"can","timestamp":1796800000130,"frames":[{"bus":"can0","type":"classic","id":"0x7ff","dlc":1,"data":"ff"}]}
```

示例里的 `id` 就是总线上的写法：`"0x123"` 标准帧、`"0x18ff00aa"` 扩展帧，和 `candump` 的输出一致。

---

## 6. 接收端校验

按顺序执行，任一步失败**整包丢弃**：

| # | 检查 |
| --- | --- |
| 1 | 长度 1~1472 B，UTF-8 可解码 |
| 2 | JSON 合法，顶层是对象 |
| 3 | `cmd` 是 `heartbeat` 或 `can` |
| 4 | `can` 包：`frames` 是非空数组 |
| 5 | 每条帧：`bus` 是非空字符串，`type` 是 `classic`/`fd` |
| 6 | `id` 是 `0x` 前缀的十六进制字符串，解析后数值在对应位宽内；`ext` 缺省按 `false` |
| 7 | `dlc` 在 0~8（classic）/ 0~64（fd）内 |
| 8 | `data` 是十六进制，长度 == `2*dlc` |
| 9 | `timestamp` 是非负整数 |

未知字段忽略，不要因为多一个字段就拒包。

---

## 7. 与 SocketCAN 的对应

| 本协议 | SocketCAN |
| --- | --- |
| `bus` = `can0` | `socket(PF_CAN, SOCK_RAW, CAN_RAW)` + `bind()` 到该接口 |
| `type` = `fd` | 打开 `CAN_RAW_FD_FRAMES`，用 `struct canfd_frame` |
| `ext` = `true` | `can_id` 置 `CAN_EFF_FLAG` 位 |
| `id` | `strtoul(id, NULL, 16)` 得到数值，填进 `can_id` 的低 29 位 |
| `dlc` | `can_frame.can_dlc` / `canfd_frame.len`（都是字节数） |
| `data` | `can_frame.data[]` / `canfd_frame.data[]` |

从总线读数据回传时，`can_id` 里可能带着 `CAN_EFF_FLAG`、`CAN_RTR_FLAG`、`CAN_ERR_FLAG`，打包前按位摘掉再填 `id` 和 `ext`。本协议不传远程帧和错误帧。
