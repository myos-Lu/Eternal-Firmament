# AST / ASTS 设计落位说明

本文对齐《AST 自适应安全传输层协议》，说明哪些条款已经在 Eternal Firmament OS 内核里落地、落在哪个文件、用什么方式验证，以及哪些条款在本内核当前形态下不可达、原因是什么、后续接入点在哪。

## 1. 协议骨架

- 传输底座：IP + TCP + TLS 1.3。
- 三项自适应能力：证书热替换、设备三元组绑定、上下文感知套件选择。
- 分布式吊销：多节点共享吊销表。
- ASTS：应用层安全服务协议，12 字节大端帧头，覆盖波次（Trace）与敏感级别（Lvl）。

## 2. 内核内已落地部分

### 2.1 ASTS 帧编解码（`kernel/ast/ast.c`）

12 字节帧头按大端打包：`v(1B) | S(1B) | Lvl(1B) | R(1B) | Trace(4B) | PayloadLen(4B)`。

- `asts_encode()`：按 cap 校验写入，帧头 + 载荷连续输出。
- `asts_decode()`：校验版本号、载荷长度与缓冲区一致，返回载荷指针。
- 帧类型常量：`ASTS_DATA` / `ASTS_POLICY_UPDATE` / `ASTS_AUDIT_SYNC` / `ASTS_SENSITIVE_CHECK` / `ASTS_SENSITIVE_ACK`。

自检输出：`ASTS: codec ok`。

### 2.2 敏感级别单调守卫（`asts_level_guard()`）

以 16 项 Trace→Lvl 表记录每个波次已达到的敏感级别。规则是只升不降：

- 新级别 ≥ 记录级别：接受并更新，返回 0。
- 新级别 < 记录级别：拒绝，返回 -2（降级视为协议违规）。
- 表满：返回 -1，由调用方决定淘汰策略。

这条对应协议里"敏感级别一旦提升，不允许在同一 Trace 上回落"的约束。自检输出：`ASTS: level guard ok`。

### 2.3 上下文感知套件选择（`asts_suite_select()`）

按 CPU 负载、RTT、丢包率三元组选择套件：

| 条件 | 套件 |
| --- | --- |
| CPU > 85% 或丢包 > 5% | AES-128-GCM（低开销优先） |
| RTT < 20 ms | AES-256-GCM（低时延链路给足强度） |
| 其余 | CHACHA20-POLY1305（无 AES 硬件加速时的稳健选择） |

自检输出：`ASTS: suite select ok`，shell `ast` 命令显示 `ast  ready  suite AES-256-GCM`。

### 2.4 对外观测

- syscall 25 `SYS_NETINFO`：网卡状态、IP、网关、收发计数。
- syscall 27 `SYS_ASTINFO`：AST 就绪状态与当前套件。
- shell 命令 `ast` 直接打印上述状态。

## 3. 未落地部分与原因

| 协议条款 | 状态 | 原因 |
| --- | --- | --- |
| TLS 1.3 握手栈 | 未实现 | 需要 X25519、AEAD、证书链解析与 ASN.1，属于独立工作量级；当前内核只有明文 ARP/ICMP 收发路径 |
| 证书热替换 | 未实现 | 依赖 TLS 会话与证书存储；内核无持久化密钥区 |
| 设备三元组绑定（TPM 2.0 NV `D_f` + HMAC） | 未实现 | QEMU 默认无 TPM 后端；无 TPM 命令通道与 NV 索引管理 |
| eBPF cgroup sockops 策略注入 | 未实现 | 无 cgroup、无 BPF 解释器/JIT、无 socket 层 |
| SmartNIC P4 卸载 | 未实现 | 当前网卡为 RTL8139（纯软件路径），无 P4 可编程数据面 |
| Raft 分布式吊销表 | 未实现 | 单机内核，无节点间通信与共识层 |
| AES-GCM / ChaCha20 实际加解密 | 未实现 | 只做了套件选择与帧封装，未接密码学原语 |
| ASTS 承载真实流量 | 最小闭环 | `astping` 将 ASTS 帧放入 ICMP 回显载荷，经 RTL8139 发出、回收、解码并过级别守卫；TCP/UDP 承载仍缺 |

结论：协议里"传输层自适应"的一半属于用户态/网卡/固件能力，当前内核能承接的是 ASTS 应用层帧、级别守卫、套件决策三件事，且已全部通过自检与回归。

## 4. 后续接入点

1. 已用 ICMP 载荷跑通 `encode → send → recv → decode`；下一步补 UDP（校验和 + 端口复用），把 ASTS 帧改挂 UDP 载荷。
2. 再做 TCP 三次握手与最小重传，为 TLS 1.3 提供载体。
3. TLS 1.3 只做 ECDHE + AEAD 的最小闭环，证书链先用内置自签证书，热替换留接口不做调度。
4. 套件选择结果下沉到 `asts_suite_select()` 的调用点，由握手阶段读取，避免决策与实际加密脱节。

## 5. 验证记录

- 内核自检：`ASTS: codec ok`、`ASTS: level guard ok`、`ASTS: suite select ok`。
- shell：`ast` → `ast  ready  suite AES-256-GCM`。
- 自动回归：`tools/regress.py` 的 `ast` case 断言上述四行全部出现。
- 网络侧：`NET: gateway ping ok`、`ping 10.0.2.2 ok`（RTL8139，10.0.2.15/24，网关 10.0.2.2）。
