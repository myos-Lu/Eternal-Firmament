# 用户态（ring3）设计草案

状态：只设计，不落代码。目标是把 shell 从 ring0 搬到 ring3，让"内核 / 用户"边界第一次真实存在。

## 一、目标与非目标

目标（按顺序）：
1. 能从 ring3 跑起来、执行指令、访问自己的栈；
2. 通过 `int 0x80` 把字符打到串口；
3. 键盘输入阻塞在 ring3 任务里，由中断唤醒；
4. 用户态越界/非法指令只杀自己，内核不死。

非目标（先不做）：独立地址空间（每进程一个 PML4）、fork/exec、文件系统、COW、SMAP/SMEP 严格化。

## 二、现状盘点（对着当前代码）

| 现状 | 结论 |
|---|---|
| GDT 只有 8 项，只有内核代码段 0x08 / 数据段 0x10 | 必须扩表：加用户代码 0x18(0x1B)、用户数据 0x20(0x23)、TSS |
| 无 TSS | 必须有，否则 ring3→ring0 没有栈可切 |
| `kernel_pml4[0]` 恒等映射 0~4GB，全部 `KERNEL_PML_ACCESS` | 用户页要逐级打 U 位；内核页保持 U=0 |
| `mmu_page_fault_handler` 缺页就自动补一页 | 用户态绝对不能这样：任何越界都会"自动变合法"，必须按 CPL 分流 |
| `int 0x80` 门 flags=0xEE（DPL3） | 已经可用，不用改 |
| 异常门 flags=0x8E | 正确，保持 DPL0 |
| `struct regs` 已修正，含 ss/rsp/cs/rflags | iretq 到 ring3 的帧结构已具备 |
| shell 直接调 `serial_write` / `keyboard_getchar` | ring3 不能链接内核符号，必须改成 syscall |
| 每任务 4KB 内核栈 + `hlt` 启动首任务 | 用户任务需要**内核栈**与**用户栈**两套 |

## 三、硬件与内核前提（六件事）

1. **GDT 扩到 16 项**：0 空、1 内核代码、2 内核数据、3 用户代码（`0xFA`）、4 用户数据（`0xF2`）、5/6 给 TSS（x86_64 的 TSS 描述符占 16 字节，拆两个 8 字节槽）。
2. **TSS**：只需要 `rsp0` 字段有用（ring3 进内核时切栈），其余字段清零。`ltr` 装载后，每次任务切换到用户任务时把 `tss.rsp0 = 该任务内核栈顶`。
3. **用户段选择子**：代码 `0x1B`（0x18|RPL3），数据 `0x23`（0x20|RPL3）。
4. **页表**：用户代码页、用户栈页逐级（PML4→PDP→PD→PT）都要 `user=1, present=1, writable=1`（栈可写，代码只读更好）。
5. **IOPL=0**：`rflags` 保存为 `0x202`，用户态 `cli/sti/in/out` 一律 `#GP`。
6. **时钟中断发生在 CPL3**：栈切换靠 TSS，中断帧落在任务的内核栈上；`saved_context` 必须始终指向这块内核栈，切换任务只换 `rsp0` 和 CR3（后者阶段 3 才需要）。

## 四、内存布局（阶段 1，单一地址空间）

```
0x00100000  内核镜像（U=0，用户不可见）
0x00400000  用户代码页（shell，U=1，RX）
0x007FF000  用户栈底（4 页，U=1，RW，向下增长）
0x007FFFF0  用户栈顶（初始 rsp）
```

内核仍留在低地址恒等映射里（阶段 1 接受"用户拿不到但物理上同址"的现实）；阶段 3 再把内核搬到高半区 `0xFFFF800000000000` 并给每进程独立 PML4。

## 五、任务结构扩展

```
struct task_struct {
    ... 现有字段 ...
    int is_user;
    uint64_t user_stack_top;   // 初始 rsp
    uint64_t user_entry;       // 用户代码入口
    uint64_t kernel_rsp0;      // 进内核时的栈顶（= 现有 stack）
    // 阶段 3：
    uint64_t aspace_phys;      // 该任务 PML4 物理地址
}
```

`create_user_task(name, entry, stack_top)` 首次构造帧：
`rip=entry, cs=0x1B, rflags=0x202, rsp=stack_top, ss=0x23`，其余 0。

## 六、系统调用 ABI

| 号 | 名称 | 参数 | 返回 |
|---|---|---|---|
| 1 | `write` | rdi=fd(1 串口), rsi=buf, rdx=len | 写入字节数 / -1 |
| 31 | `read_key` | 无 | 字符 / 0（阻塞后重试） |
| 60 | `exit` | rdi=code | 不返回 |

约定：`rax` 号与返回值，`rdi/rsi/rdx/r10/r8/r9` 参数，其余寄存器由内核保存恢复（现有 `struct regs` 已覆盖）。

**内核侧三条铁律**：
1. 用户传来的任何指针都要先 `user_range_ok(ptr, len)`：`0 < ptr`、`ptr + len` 不溢出、且落在用户可访问区间（阶段 1 就是 `< 0x00800000` 且页表 U=1）。
2. 一律 `copy_from_user` / `copy_to_user` 逐页拷贝，不直接把用户指针传进 `serial_write`。
3. 校验失败返回 -1，不打印、不 panic。

## 七、异常策略（用户态与内核态必须分开）

`isr_handler` 里按 `r->cs & 3` 分流：

- CPL=3 的 `#PF/#GP/#UD/#DE`：打印一次「task <name> killed, vector/int」→ `task_set_state(TASK_DEAD)` → `schedule(r)` 切走。**内核继续跑。**
- CPL=0 的同类异常：仍是内核 bug，打印寄存器后 `hlt`。
- 现有 `mmu_page_fault_handler` 的"缺页自动补页"改为：只在 CPL=0 时补，且只允许内核自己声明的区域；CPL=3 直接杀进程。

## 八、分四步落地，每步都能独立验收

**步骤 1：ring3 回环**
GDT 加用户段 + TSS + `ltr`；建一个空的用户任务（代码就是 `jmp $`）；`iretq` 进去后靠时钟中断能切回来。
验收：串口打出「ring3 entered, cs=0x1b」，且系统不掉死、能继续切回内核 idle。

**步骤 2：用户栈与 syscall 打印**
映射用户代码页 + 栈页（U=1）；`SYS_WRITE` 实现 `copy_from_user` + 串口输出。
验收：ring3 打出「hello from user」，参数越界（buf=0x900000）返回 -1 且不崩。

**步骤 3：阻塞读键搬到用户态**
用户 shell 主循环：`read_key` 空 → 内核里 `task_block(r,0)` + `kbd_waiter` → 中断 `task_wake_now`（这条链路现在已验证，直接复用）。
验收：用户态 shell 能执行 `help` / `ef -v`；空闲时 CPU 仍只有底噪。

**步骤 4：进程隔离**
每任务独立 PML4：内核高半区共享映射、用户区各自私有；`schedule()` 里切 CR3；`create_user_task` 分配新地址空间。
验收：两个用户任务写同一个虚拟地址互不影响；一个任务野指针只杀自己。

## 九、这个项目特有的坑

1. **TSS 描述符是 16 字节**，现有 `gdt_set_gate` 只支持 8 字节，需要单独写一个 `gdt_set_tss()`。
2. **`sti; hlt` 在 ring3 会 #GP**，idle 必须留在 ring0；用户任务的"空闲"只能靠阻塞。
3. **shell 现在直接链接内核符号**（`serial_write`、`keyboard_getchar`），ring3 下这些调用会跳进 U=0 的页直接 #PF——必须全部换成 syscall 封装。
4. **4KB 内核栈**：中断帧 ~176B + syscall 里的拷贝循环，够用；但不要在 syscall 里再套深调用链，尤其别在栈上开大数组。
5. **不要把内核 text 页简单打 U 位**来"让用户能跑 shell"，那等于把整个内核暴露给用户态；用独立 flat binary + 固定 VA 加载。
6. **现有缺页自动补页**是最大的隐患：用户态随便访问一块地址就会被"合法化"，必须在步骤 2 之前就按 CPL 分流改掉。
7. **首次进入 ring3 的帧要手工构造**，不能复用 `hlt 借中断帧` 那套——那套是 CPL0 之间的切换。

## 十、待你拍板

1. 用户代码怎么进内存：①`objcopy` 出 flat binary 内嵌进内核镜像，启动拷到 0x400000；②先放 FAT32 盘里，等有文件系统再读。建议 ①。
2. shell 是否现在就整体搬过去，还是先写一个"最小用户程序"验证链路，shell 最后搬。建议后者。
3. 阶段 3 的内核高半区搬迁是否现在规划（会影响所有指针与链接脚本），还是留到有多进程需求时再做。建议留后。
