# Eternal Firmament OS — 编译运行结果与三个 bug 修复

环境：Ubuntu 22.04 + gcc 11.4，QEMU 8.2（`-machine q35 -m 256M`，OVMF_CODE_4M 固件），镜像 64MB FAT32。

## 结论

现已能稳定启动到 shell 提示符 `ef> `，`help` / `ef -v` / 未知命令都正常执行；连续 8 次冷启动 8/8 干净，空闲 25 秒无任何多余输出（无刷屏）。

```
ef> help
Available commands:
  ef -v      Show system version
  help       Show this help
  \h        Alias for help
ef> ef -v
Eternal Firmament OS v0.1
ef> haha
Unknown command.
ef>
```

## Bug 1（核心）：抢占时没有保存被打断任务的现场 → shell 每 100ms 被重置

`kernel/td/sched.c` 的 `sched_tick()` 在时间片用完时只做了 `*r = 下一个任务->saved_context;`，却从未把**当前任务**的现场写回 `current_task->saved_context`。单任务时"下一个"就是自己，于是每 100ms iretq 回到任务最初的入口 —— shell 从 `shell_task` 开头重新开始，`char cmd[128]; int pos = 0;` 每次重建，已输入的字符全部丢失；又因为 `prompt_visible` 是 static，重启后不再打印提示符，表现就是"能看到回显，但命令永远不生效、提示符反复重画"。

```c
if (current_task->state == TASK_RUNNING) {
+   /* 关键：先把被中断任务的现场存回它自己的上下文 */
+   current_task->saved_context = *r;
    current_task->ticks_without_response++;
```

另外 `pillar_height` 每 10 tick 递减且没有下限，降到 0 后 `time_slice_left` 恒为 0，会变成**每个 tick（100Hz）都抢占一次**，这是"刷屏、画面乱跳"的直接来源。已加下限 1：

```c
if (current_task->ticks_without_response >= 10) {
-   if (current_task->pillar_height > 0)
+   if (current_task->pillar_height > 1)
        current_task->pillar_height--;
```

## Bug 2：IDT 只装了 0–47 和 0x80，固件遗留中断（向量 0x68）撞上空描述符 → 随机 #GP

`kernel/arch/x86_64/idt.c` 的 `idt_install()` 只填 0–31（异常）、32–47（PIC IRQ）和 0x80（系统调用），其余 200 多个向量是 `.bss` 里的全零描述符（P=0）。而 OVMF 配好的 LAPIC 定时器仍在往向量 0x68 发中断，一旦在 `sti` 之前送达（UEFI 服务返回时不保证把 IF 关掉），CPU 取到无效门 → `#GP`，错误码 0x682（= IDT 向量 0x68 相关）。表现为启动过程中随机卡死在 `Initializing page tables.` / `Loading CR3` 一带，打印 `Int: 000000000000000D Err: 0000000000000682` 后 `hlt`。有 / 无 `-monitor` 只是改变时序，所以看起来"偶发"。

### 复现证据（QEMU 跟踪真实异常，不是猜的）

```
qemu-system-x86_64 ... -d int -D /tmp/qemu.log
74: v=0d e=0682 i=0 cpl=0 IP=0008:0000000000101296 ...   ← 向量 0x0d(GP)，错误码 0x682
73: v=68 e=0000 ... 同一 IP                              ← 前置的向量 0x68 中断
```

同一日志里固件阶段有大量 `v=68`，确认是固件/APIC 遗留的向量 0x68 中断。

### 修复：256 个门全部先装兜底存根，再覆盖需要的

`irq.S` 增加万能存根：

```asm
.global _isr_spurious
_isr_spurious:
    pushq $0x00
    pushq $0xFFFF
    jmp isr_common
```

`idt.c`：

```c
+ for (int v = 0; v < 256; v++)
+     idt_set_gate((uint8_t)v, _isr_spurious, 0x08, 0x8E);
```

`irq_handler.c` 里 `0xFFFF` 直接双 PIC EOI 后返回，不再打印、不再停机。同时在 `entry.S` 的 `_start` 开头补 `cli`，把固件留下的 IF 关掉，自己装好 IDT/PIC 之后再统一 `sti`。

## Bug 3（显示）：回车执行命令前没输出换行

`users/public/shell.c` 的 `pos > 0` 分支直接 `shell_execute(cmd)`，结果粘在命令行后面（`ef> helpAvailable commands:`）。加一行：

```c
if (pos > 0) {
    cmd[pos] = '\0';
+   serial_write("\r\n");
    shell_execute(cmd);
```

## 顺带记录：为使重建版能跑起来，对原始代码做过的最小必要调整

- `sched.h` 补上 `int time_slice_left;`（`sched.c` 大量使用但结构体里没有）。
- `paging.c` 原稿用 PDP 项 + `LARGE_PAGE_BIT` 造"2MB 大页"，实际是 1GB 页且物理地址未 1GB 对齐，加载 CR3 后必 #GP；改写为 4KB 页 4 级恒等映射 0–64MB（`pt_tables[32][512]`）。
- `entry.S` 原稿沿用 UEFI 栈，CR3 一加载就三重故障重启（UEFI 栈物理地址不在恒等映射内）；改为 `.bss` 内 16KB 自有栈后再跳 `kernel_main`。
- `Makefile` 的 `run` 目标里 `-drive file=./disk.img` 需加 `file.locking=off`，否则报 "Failed to get write lock"（上一轮 qemu 未退干净时尤其明显）。

## 复现方法

```bash
cd ~/efi-boot && make
qemu-system-x86_64 -machine q35 -m 256M \
  -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd \
  -drive if=pflash,format=raw,file=./OVMF_VARS.fd \
  -drive file=disk.img,format=raw,if=ide,file.locking=off \
  -display none -serial stdio -net none
```

带图形界面就把 `-display none -serial stdio` 换成默认 gtk 显示；要自动输入可用 `-monitor unix:/tmp/qm.sock,server,nowait` 后 `sendkey`。

## 补充：`mark_interactive()` 已接线（按你的要求补上）

之前 `mark_interactive()` 没有任何调用点，`pillar_height` 只会从初始值一路衰减到下限 1，"交互任务拿更长时间片"的设计其实是空的。现在在按键被消费的那一刻打标记：

```c
char keyboard_getchar(void) {
    if (head == tail) return 0;
    char c = keybuf[tail];
    tail = (tail + 1) % KEYBUF_SIZE;
+   /* 拿到一个按键，说明当前任务在跟人交互：给它加时间片，免得刚要读就被抢占 */
+   mark_interactive(sched_get_current());
    return c;
}
```

放在 `keyboard_getchar()` 而不是 ISR 里，是因为只有"任务主动来取字符"才代表它在交互；中断触发时并不知道是哪个任务要这个键，标错人没有意义。

`mark_interactive()` 内部的自带限流仍然生效，所以不会每个键都往上加：

- `g_ticks < task->newbie_until_tick`：任务刚出生的一小段时间不加速；
- `g_ticks - task->last_wake_tick < 5`：最多每 5 个 tick（50ms）抬一格，快速连续输入不会瞬间堆到顶。

每次成功标记还会把 `ticks_without_response = 0`，等于"刚有人按键，这任务不算无响应"，不会触发 10 tick 的降档逻辑。时间片仍由 `time_slice_left = pillar_height * 10` 折算，所以 `pillar_height` 从 1 涨到 20，就是 100ms → 200ms，单次可连续跑的窗口翻倍。

### 验证（临时加了打印，跑完就删了）

在 `mark_interactive()` 里临时打印 `pillar_height` 和 `time_slice_left`，用 monitor 的 `sendkey` 逐键注入 `help` / `ef -v`：

```
ef> 
[boost p=0000000000000002 slice=0000000000000001]e
[boost p=0000000000000003 slice=0000000000000001]f
[boost p=0000000000000004 slice=0000000000000001] 
[boost p=0000000000000005 slice=0000000000000003]-
[boost p=0000000000000006 slice=0000000000000002]v
[boost p=0000000000000007 slice=0000000000000002]
Eternal Firmament OS v0.1
```

连按 32 个 `a` 时高度稳定封顶在 `p=0x14`（20），说明上限生效、没有无限累加；期间每隔几格因为 5 tick 限流保持原值（日志里 `p` 不涨但时间片仍在 1–0x13 之间滚动）。撤掉打印后重新编译，`help` / `ef -v` / 未知命令全部正常，空闲 25 秒提示符不增长，3 次冷启动 3/3 一次进入 `ef>` 并成功执行 `ef -v`。

## 顺带：现在 `make` 是真能一把跑通了

上一轮环境里没有 mingw，`bootloader.efi` 是拿 `objcopy -O pei-i386 -f pei-x86-64 --subsystem=10` 从 ELF 硬转的（不是严谨的交叉产物）。这次补装了 `mingw-w64`、`dosfstools`、`mtools`，`make` 走原版规则 `x86_64-w64-mingw32-gcc -nostdlib -shared -Wl,--subsystem,10 -Wl,-e,efi_main` 生成真正的 PE32+，再 `mkfs.fat` + `mcopy` 做盘，全流程无手工步骤。

另外给 `users/public/shell.c` 补了 `#include "keyboard.h"`，消掉 `implicit declaration of function 'keyboard_getchar'` 的警告（原来靠隐式声明也能跑，但返回值按 int 处理不规范）。剩下一个 `'inb' defined but not used` 属无害残留。
