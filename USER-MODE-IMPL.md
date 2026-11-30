# 用户态（ring3）落地报告

第一版 ring3 链路已跑通并逐项检验：用户程序从 0x400000 以 CPL3 执行，`int $0x80` 回内核，键盘中断打断 ring3 后能回到内核栈，退出与三条隔离红线全部实测通过。

## 一、这次真正改了什么

1. **GDT 扩到 16 项并加 TSS**（`kernel/arch/x86_64/idt.c`）
   新增 0x1B（用户代码，DPL3）/ 0x23（用户数据，DPL3），0x28 放 16 字节 TSS 描述符（两个 `gdt_entry` 拼成），`ltr` 在 `gdt_install` 的远返回之前完成。TSS 只填 `rsp0` 与 `iomap_base = sizeof(tss)`（等于 limit+1，表示没有 IO 位图，任何 `in/out` 都 #GP）。

2. **`tss_set_rsp0()` 随任务切换**（`kernel/td/sched.c`）
   `schedule()` 选出下一个任务后立刻 `tss_set_rsp0((uint64_t)best->stack)`，这样从 ring3 进中断时 CPU 自动落到**该任务自己的**内核栈，而不是上一个任务的残栈。

3. **用户页映射 `mmu_map_user()`**（`kernel/mm/paging/paging.c`）
   恒等映射的上级（`pml4[0]` / `pdp[0]` / `pd[i]`）本来是 `KERNEL_PML_ACCESS(0x03)`，U 位为 0，叶子给 U=1 也没用。新函数先 `mark_user_path()` 把这条路径的三级 U 位打开，再写叶子：`present|user` + 可选的 `writable`。**只读代码页 = 不开 W 位**，内核页叶子仍是 U=0，所以 U=1 的上级不会漏权限。

4. **用户镜像加载 `user_image_load()`**（`kernel/ki/user_image.c`）
   代码从 0x400000 起按 4KB 分页 `pmm_alloc_page` + 逐字节拷 + `mmu_map_user(..., 0)`；栈 4 页挂在 0x7FC000–0x800000，可写；初始 `rsp = 0x800000 - 16`。

5. **扁平二进制构建链**（`users/public/` + `Makefile`）
   `user_init.c` → `-ffunction-sections` 编译 → `user.ld`（`ENTRY(_start)`，`.text : { *(.text._start) *(.text*) *(.rodata*) *(.data*) }`，`. = 0x400000`）→ `objcopy -O binary` → `user_blob.S` 用 `.incbin "user_init.bin"` 内嵌进内核 `.rodata`。`_start` 必须排第一，否则 0x400000 落到的不是入口。

6. **syscall ABI 换成 Linux 风格**（`kernel/td/syscall.c`）
   `rax` 号、`rdi/rsi/rdx` 参数、返回值也在 `rax`。
   - `1 SYS_WRITE(fd, buf, len)`：fd 必须 1，`user_range_ok()` 逐页 `mmu_virt_to_phys` 验证 [0x400000,0x800000) 且页已映射，否则返回 -1；通过后逐字节 `serial_write`。
   - `31 SYS_READ_KEY()`：缓冲区空 → `rax=0` → 登记 `kbd_waiter` → `task_block(r,0)`；键盘中断置 READY 并唤醒。
   - `60 SYS_EXIT()`：`task_set_state(current, DEAD)` + `schedule(r)`。
   - 旧的 `2/3/4` 保留（版本号、mark_interactive、sleep）。

7. **用户任务 `create_user_task()`**（`kernel/td/sched.c`）
   复用 `alloc_task_slot()`，只覆写构造帧：`rip=entry / cs=0x1B / ss=0x23 / rsp=user stack / rflags=0x202`，并置 `is_user=1`。内核栈仍是 `t->stack`，专供 `rsp0`。

8. **异常按 CPL 分流**（`kernel/arch/x86_64/irq_handler.c`）
   `#PF`：`cs & 3` → 打印 `user page fault at <cr2>` + 杀任务 + 调度；CPL0 仍走原来的 `mmu_page_fault_handler`（自动补页那条路只留给内核，用户态够不着，否则用户随便越界就能拿到内存）。
   其余向量：CPL3 → 杀任务，CPL0 → 原来的打印 + `hlt` 停机。

## 二、检验结果（全部在真实 qemu + OVMF 冷启动上跑）

| 检验项 | 手段 | 结果 |
|---|---|---|
| 真的进了 ring3 | 用户程序读 `%%cs` 并经 `SYS_WRITE` 打印 | `cs=0x1b`（RPL=3） |
| 回显链路 | 注入 `hello world` | 逐字回显正确 |
| 键盘中断能打断 ring3 | 用户阻塞在 `SYS_READ_KEY` 时注入按键 | 唤醒并回显，证明 TSS `rsp0` 生效 |
| 高频读键不丢字 | 50ms 间隔连打 140 键（不含 q） | 140/140 完全一致 |
| 退出 | 打 `q` → `SYS_EXIT` | 打印 `user: bye`，之后日志零增长 |
| 代码页只读 | 用户写 0x400000 | `user page fault at 400000` → 任务被杀 |
| 内核页不可读 | 用户读 0x100000 | `user page fault at 100000` → 任务被杀 |
| 坏指针 syscall | `SYS_WRITE(1, 0x100000, 16)` | 返回 -1，不写串口 |
| 非法地址外写 | 用户写 0x900000（>0x800000 且未映射） | `#PF` → 杀任务，不触发内核自动补页 |
| 空闲 CPU | 用户阻塞后测 `/proc/<pid>/stat` | 6 秒 11 tick ≈ **1.8%**（与纯内核 shell 时代一致） |
| 调度器仍记账 | 临时在 `SYS_READ_KEY` 打点打印 `pillar_height` | 逐键 10→15，配额封顶 5 级，与 ring0 时完全一致 |
| 冷启动 | 连续两次完整冷启动 | 均干净进 ring3，无 `Int:`/`#GP` |

## 三、踩到的坑

**`.incbin` 的搜索路径把旧二进制打进了内核。** `make` 的规则把 `user_init.bin` 生成在项目根，而 `user_blob.S` 里写 `.incbin "user_init.bin"` 且编译时带了 `-I users/public`，汇编器先命中当前目录、再命中 `-I`，于是读的是 `users/public/user_init.bin`（另一次实验留在那里的旧文件）。症状极隐蔽：`kernel.elf` 一直是 61776 字节、`strings` 里搜不到新程序里的字符串。修法是**只保留根目录一份 `user_init.bin`，去掉 `-I`**，让 `.incbin` 只有一个候选。

**别用名字对不上的输出判定。** 第一版 `_start` 排在 `syscall3` 后面，`.text` 起点是 `syscall3`，`rip=0x400000` 会直接跳进一个 `endbr64; push rbp` 的函数中段。加 `-ffunction-sections` 并在链接脚本里把 `*(.text._start)` 排到最前才对齐。

## 四、现在的内存与权限格局

| 区域 | 虚拟地址 | 权限 | 说明 |
|---|---|---|---|
| 内核代码/数据 | 0x100000 起 | U=0、W=1 | 恒等映射，用户不可读写 |
| 用户代码 | 0x400000 | U=1、W=0 | 只读可执行，写即 #PF |
| 用户栈 | 0x7FC000–0x800000 | U=1、W=1 | 4 页，向下增长 |
| 用户可见上限 | < 0x800000 | — | `user_range_ok` 与 syscall 都按这条线卡 |

## 五、仍然没做（下一步的候选）

1. **独立地址空间**：目前用户和内核共用 `pml4_table`，隔离靠 U 位。要做真进程隔离得给每个任务一份 PML4 + 切换 CR3，并把内核搬到高半区（用户已拍板"内核先别搬"，所以这一条排在后面）。
2. **把 shell 搬进 ring3**：`users/public/shell.c` 现在是编进内核跑在 ring0 的旧版，搬过去要把 `ef -v`/`help`/`\h` 全改成 syscall，并给 `SYS_WRITE` 加换行/格式化辅助。
3. **任务槽回收**：`SYS_EXIT` 只把状态置 DEAD，槽位与页不回收，反复起停会耗尽 16 个槽。
4. **fd 概念**：现在 `SYS_WRITE` 硬编码 fd==1 走串口，没抽象。
5. **用户代码 RX 已做**，但用户栈没有 guard page（越界会写进相邻页而不是立刻炸）。

## 六、代码地图

```
kernel/arch/x86_64/idt.c        GDT 16 项 + TSS + ltr + tss_set_rsp0
kernel/arch/x86_64/irq_handler.c  CPL3 异常杀任务 / CPL0 原逻辑
kernel/mm/paging/paging.c       mark_user_path + mmu_map_user
kernel/ki/user_image.c          用户镜像与栈的加载
kernel/ki/main.c                user_image_load + create_user_task
kernel/td/sched.c               create_user_task + schedule 里设 rsp0
kernel/td/syscall.c             write/read_key/exit 新 ABI + user_range_ok
users/public/user_init.c        最小用户程序（打印 cs、回显、q 退出）
users/public/user.ld            0x400000 起、_start 第一的链接脚本
users/public/user_blob.S        .incbin 内嵌
Makefile                        user_init.bin → user_blob.o → kernel.elf
```

---

# v2：把 shell 整体搬进 ring3

最小程序验证通过后，按既定第二步把 shell 搬到用户态。内核里不再创建 ring0 的 `shell` 任务，`create_task("shell", shell_task)` 从 `main.c` 移除，唯一任务变成 `create_user_task("ushell", ...)`。

## 做法

用户态没有 libc，也不能 `serial_write`，全部走 syscall：

```c
static long sys3(long n, long a, long b, long c) {
    long r;
    __asm__ volatile ("int $0x80" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c) : "memory");
    return r;
}
```

- 输出：`write_str()` → `SYS_WRITE(1, s, len)`；单字符回显复用同一个 syscall，长度传 1。
- 输入：`read_char()` 循环 `SYS_READ_KEY`，返回 0 表示"这一轮没键"，内核那边已经把任务阻塞掉，所以实际不会空转。
- 退出：`exit` 命令 → `SYS_EXIT`。

**关键约束：用户程序里不能有静态变量。** `.bss` 没有实际内容，`objcopy -O binary` 出来的扁平二进制不包含它；加载器只映射 blob 覆盖的页，一旦写了 `.bss` 里的地址就是 `#PF`。所以原来 shell 的 `static int prompt_visible` 被去掉，改成"每轮循环开头打一次 `ef> `"，状态全放栈上（`char cmd[128]` 就在栈里，16KB 用户栈够用）。

## 顺带修的一个驱动缺口

`drivers/keyboard/keyboard.c` 的扫描码表里没有 `0x2B`，反斜杠根本打不出来，`\h` 这个别名在 ring0 时代也从未真正可用。补上：

```c
case 0x2B: return '\\';
```

## 检验

| 项 | 结果 |
|---|---|
| 提示符来自 ring3 | `Eternal Firmament shell (ring3)` + `ef> `，内核不再有 `ef> ` 以外的打印 |
| `help` / `\h` | 均输出完整命令表 |
| `ef -v` | `Eternal Firmament OS v0.1 (ring3)` |
| 未知命令 | `Unknown command.` 一次，不重复 |
| 空回车 | 只换行重发提示符 |
| 退格 | `\b \b` 正确擦除，行缓冲同步回退 |
| 长行 | 140 键输入被截到 127 字符上限，无越界、无崩溃 |
| 105 键 50ms 连打 | 回显与输入逐字符完全一致（105/105） |
| `exit` | 打印 `bye`，任务 DEAD，日志冻结，CPU 回落到 2% |
| 空闲 CPU | 阻塞在 `SYS_READ_KEY` 时 6 秒 13 tick ≈ **2.2%** |
| 冷启动 ×2 | 均干净，无 `Int:` / `#GP` / `user fault` |

## 现在的任务拓扑

```
idle (ring0, sti;hlt)
ushell (ring3, 唯一前台任务)
```

系统调用是用户态唯一入口；`exit` 之后只剩 idle，机器安静停在 2% CPU。

---

# v3：任务槽与内核栈回收

`exit` 之后原本只把任务标成 `DEAD`，槽位靠"表项置空"勉强复用，但 `task_t` 和它 4KB 内核栈这两页**从来没还给 PMM**。

## 挖出来的事实

原来的 `task_set_state(DEAD)` 里藏着这段：

```c
for (int i = 0; i < MAX_TASKS; i++)
    if (task_table[i] == task) task_table[i] = NULL;
while (task_count > 0 && task_table[task_count - 1] == NULL) task_count--;
if (current_task == task) current_task = NULL;
```

表项提前摘掉 → 我第一版"在 `schedule()` 开头扫描 `DEAD` 任务"的 reaper **永远看不到它**（日志里 `REAP` 计数为 0，但 40 次创建一次都没失败，正是这个矛盾暴露了问题）。而页没人释放，压测量出来是**每个任务精确漏 2 页（8KB）**。

## 改法

1. `task_set_state()` 的 `DEAD` 分支**只置状态，不再动表**。表项保留，让调度器看得见。
2. `schedule()` 开头调用 `reap_dead_tasks()`：扫全表，跳过 `is_idle` 和 `current_task`，其余 `DEAD` 的全部 `pmm_free_page(stack_base)` + `pmm_free_page(task)`，再置 `task_table[i] = NULL`。
3. 跳过 `current_task` 是硬约束——`SYS_EXIT` 里调 `schedule()` 时正踩在这个任务自己的栈上，当场释放等于自杀。等下一次从别的任务栈上调度时才真正回收。
4. `SYS_EXIT` 顺手清 `kbd_waiter`，避免键盘中断去唤醒一个即将被释放的任务。

## 检验（churn 压力测试）

临时任务循环 40 次"创建一个子任务 → 子任务立刻 `SYS_EXIT`"，每轮读 `pmm_used_memory()`：

```
CHURN ok=8  used=000000000013B000
CHURN ok=16 used=000000000013B000
CHURN ok=24 used=000000000013B000
CHURN ok=32 used=000000000013B000
CHURN ok=40 used=000000000013B000
REAP 次数 = 40          槽位分布 = 40 次全落在 slot 3
```

内存零增长、槽位每次都被同一个位置复用。单轮明细也印证了时序：创建后 `0x13D000`（+2 页），退出并回收后回到 `0x13B000`。

正式构建回归：`help` / `ef -v` 正常，`exit` 后日志冻结、继续敲键无任何输出也无崩溃、CPU 2%。

## 仍未回收的

用户代码页与用户栈页是**全局加载一次、所有用户任务共享**的，不在任务槽的账上。等做了"每任务独立地址空间 + 切 CR3"之后，这两块才跟着进程一起回收。
