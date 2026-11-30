# 光柱调度器：按设计文档改造后的实现与实测

代码位置：`kernel/td/sched.c`（重写）、`kernel/td/sched.h`（结构体与常量）。旧的“纯轮转版”备份在 `kernel/td/sched.c.orig-simple`、`sched.h.orig-simple`。

## 一、文档条款 → 代码

| 文档要求 | 现在的实现 |
|---|---|
| 规则一 唤醒升级（冷却 5 滴答，+1，封顶 20，清零无响应计数，`last_wake_tick` 无论升不升都刷新） | `task_wake()` |
| 规则二 持续消耗降级（每滴答 +1，满 10 减 1，下限 0） | `task_tick()`，由 `sched_tick()` 对当前任务调用 |
| 规则三 选择（高度最高优先，同高度取 `enqueue_time` 最小） | `pick_highest()` + `schedule()` |
| `task_set_state` 统一入口（READY 自动刷新入队时间、DEAD 自动出队） | `task_set_state()` |
| `task_block` 清零无响应计数后阻塞并切换 | `task_block(r, ticks)` |
| `task_yield` 清零无响应计数、回 READY、立即参与竞争 | `task_yield(r)` |
| 所有唤醒路径统一走 `task_wake` | 睡眠到期扫描、外部唤醒都用它 |
| 时钟中断里 `task_tick` 后 `schedule` 检查抢占 | `sched_tick()` 顺序：推进节拍 → 扫描到期睡眠 → `task_tick(current)` → `schedule()` |

保留的对外接口（其他文件不用改）：`sched_init`、`create_task`、`sched_tick`、`task_sleep`、`switch_task`、`mark_interactive`、`sched_get_current`。`schedule()` 因为要写回现场，签名变成 `schedule(struct regs *r)`（`efk.h` 同步改了）。

参数：`PILLAR_MIN=0`、`PILLAR_MAX=20`、`PILLAR_INIT=10`、`WAKE_COOL_TICKS=5`、`DECAY_TICKS=10`（100Hz 下 1 滴答 = 10ms）。

结构体去掉了旧版的 `time_slice_left`、`first_enqueue_time`、`last_run_tick`、`newbie_until_tick`（文档里没有这几个概念），新增 `run_start_tick`、`is_idle`。

## 二、文档没写死、我做了决定的四处

**1. idle 任务。** 文档的 `schedule()` 只从 READY 里挑；一旦所有任务都 BLOCKED，就没东西可跑，`*r` 不能指向任何任务（会退回一个已阻塞的现场）。所以在 `sched_init()` 里建了一个内置 `idle`（`sti; hlt` 循环），高度固定 0，且**不参与高度竞争**：只要有任何非 idle 的 READY 任务，idle 立刻让位。

**2. 当前任务要不要参与“平局”。** 文档说“若选出的候选就是当前任务则不用切换”，这需要把 RUNNING 也算进比较。照字面实现会有两个坑：
- 当前任务的 `enqueue_time` 是它入队时的旧值，永远比新就绪的对手小 → 它永远赢平局、永不轮转；
- 反过来若每次刷新它的入队时间，则同高度任务每个滴答互相抢一次（1000 次/秒上下文切换）。
所以折中：**同高度时当前任务最多连跑一个降级周期（10 滴答）**，之后让给等得最久的；高度不同则严格按高度立即抢占。这等于把“配额”隐藏在降级周期里，跟文档 4.6 那句“每个任务运行 pillar_height 个时间片”是同一个意思的两个说法。

**3. `mark_interactive` 的去留。** 文档规则一只有“阻塞→唤醒”一种升级入口，但 shell 是**轮询**键盘（从不阻塞），按纯文档它只会一路降到 0。所以保留 `mark_interactive(task)` 作为“响应了外部事件但没进阻塞”的升级入口，口径与 `task_wake` 完全一致（同样 5 滴答冷却、+1、封顶、清零计数、刷新 `last_wake_tick`）。这对应你规划文档 4.4 的“用户输入奖励”，等 4.4 正式实现时再按那套数字（冷却 3 秒、+5 上限、宽限时间）替换。

**4. 地平线 0 的副作用（这是文档本身的一个洞，实测确认了）。** 降级只发生在“任务正在跑”的滴答上。当所有任务都被压到 0 之后，`pillar_height > PILLAR_MIN` 不成立，降级再也压不下去 —— 高度全 0，优先级彻底失效，剩下的只有“同高度平局”那条量子规则在维持轮转。也就是说“贪婪者失光芒”只能把贪婪者罚到地平线，罚到底之后它和交互任务完全平级，没有“再低一档”的空间。两个选择：让交互任务有一个高于 0 的保底（比如被 `mark_interactive` 抬起来后衰减更慢），或者把地平线设为 1 并允许 0 作为“惩罚档”。

## 三、实测

**单任务（shell + idle，最终版本）：**`help` / `ef -v` / `haha` 全部正常，连打 20 个 a 一次 `Unknown command.`，空闲 20 秒提示符停在 6 个不再增长 —— 说明重写没有破坏原有闭环。

**三任务（额外加了 `spin` 纯算 + `sleeper`，只用于观测，跑完即弃）：**

```
[H t=0x32  idle=0 shell=8 spin=9  sleeper=9]
[H t=0x64  idle=0 shell=7 spin=7  sleeper=7]
[H t=0xFA  idle=0 shell=2 spin=2  sleeper=2]
[H t=0x15E idle=0 shell=0 spin=0  sleeper=0]
```

- 三条任务的光柱**同步下行**，每 10 滴答掉一格，约 320 滴答（3.2 秒）全部落地平线 → 规则二生效；
- 切换轨迹是严格的 `shell→spin→sleeper→shell`，间隔 10 滴答（0xB、0x15、0x1F、0x29……）→ 平局量子生效、没有饿死；
- idle 始终 0 且没有被选中过 → idle 兜底逻辑正确。

## 四、没能验证的部分（如实说）

规则一（唤醒升级）在实机没跑通验证。我临时加了一个 `sleeper` 任务，用 `int $0x80`（`SYS_SLEEP`，`rax=4`、`rbx=30`）去睡，结果它每轮都立刻返回、从不阻塞，`syscall_handler` 里我加的打印一次都没出现。把每条中断的 `int_no` 打出来看，`0x80` 也没出现（只有定时器的 `0x20` 和开头的 `0xFFFF`）。也就是说 **`int 0x80` 这条路没有进到 `syscall_handler`**，看上去落进了 `_isr_spurious` 兜底门（`int_no=0xFFFF` → 双 PIC EOI 后直接返回，所以静默、循环继续）。

这跟本次改造无关（`idt_install` 里 `0x80` 是最后写入的，`ISR_NOERR 128` 的存根也确实存在），但它是你“系统调用是用户态访问内核唯一入口”这条原则的地基，建议单独查：先在 ring0 里 `int $0x80` 打一条日志确认门确实命中，再逐步把 shell 的 `SYS_WRITE` 换成 `int 0x80` 调用。在它修好之前，“唤醒升级”只能算代码就位、未经实机证明。
