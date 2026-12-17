# Eternal Firmament OS

作者：陆梓阳

邮箱：jssntsbczmfczmfc2622@qq.com

一个从零手写的 x86_64 UEFI 操作系统。没有借 Linux 的任何代码，核心全部自己实现：引导、物理内存、分页、中断、调度器、系统调用、用户态。

现在的状态：**shell 已经整体跑在 ring3**。内核留在 ring0，用户态通过 `int $0x80` 读键盘、写串口、退出；页级隔离、特权指令拦截、异常杀任务均已实测。

## 构建

依赖：`gcc`、`x86_64-w64-mingw32-gcc`、`ld`、`objcopy`、`mkfs.fat`、`mmd`、`mcopy`、`qemu-system-x86_64`、OVMF。

```sh
make          # 产出 bootloader.efi / kernel.elf / disk.img (64M FAT32)
```

`make` 的流水线：

1. `bootloader.c` → `bootloader.efi`（`-Wl,--subsystem,10` 的 PE，UEFI 直接加载）；
2. 内核各 `.o` → `kernel.elf`（`ld -T kernel/ki/kernel.ld -e _start`）；
3. `users/public/user_init.c` → `user.ld`（0x400000 起、`_start` 排第一）→ `objcopy -O binary` → `user_blob.S` 用 `.incbin` 内嵌；
4. 造 64M FAT32 `disk.img`，把 `BOOTX64.EFI` 与 `kernel.elf` 拷进去。

## 运行

```sh
qemu-system-x86_64 -machine q35 -m 256M \
  -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd \
  -drive if=pflash,format=raw,file=./OVMF_VARS.fd \
  -drive file=disk.img,format=raw,if=ide,file.locking=off
```

串口日志用 `-serial file:out.log` 抓。看到 `user: entered ring3, cs=0x1b` 即成功。

## 结构

```
boot/            UEFI 引导器（LoadImage + StartImage 跳内核）
kernel/ki/       入口、main、链接脚本、用户镜像加载
kernel/arch/     GDT/TSS、IDT、ISR 汇编、异常与 IRQ 派发
kernel/mm/       物理内存（位图）、4KB 分页、用户页映射
kernel/td/       调度器（光柱优先级 + 配额账本）、syscall
drivers/         键盘（扫描码 + 环形缓冲 + 等待者唤醒）
users/public/    用户态 shell（ring3）、最小探针程序与构建脚本
*.md             设计文档与实测报告（SECURITY.md 为安全策略）
public-key.asc   安全报告用的 PGP 公钥
```

## 界面语言

首次启动会弹出语言选择界面（默认中文，15 秒超时自动沿用当前选中项），
选择存入注册表 `HKLM\System\Lang`。中文走 16×16 点阵字形表（`tools/mkfont_cjk.py`
从 unifont 生成，只打包用到的字），`fb_text` 直接吃 UTF-8；ASCII 仍是原来的 8×16 字模。
系统名 `Eternal Firmament OS` 是专有名词，两种语言下都不翻译。
桌面标题、SYSTEM 面板、TOOLBOX 七页标题、Dock 五项、终端欢迎语与 `help` 全部中英双语。

首次进入 shell 时控制台会按所选语言打印欢迎块，并提示输入 `help` 或 `\h`。
`help` 是完整的功能说明：系统定位、桌面怎么用（窗口/面板/工具箱/注册表/游戏）、
文件/进程/计算/网络/加密各类命令、36 条命令的中英对照表、快捷键，以及代码量
（构建时由 `tools/count_code.py` 统计写入 `kernel/include/build_info.h`，
当前 1.1 万行 / 61 个源文件）。说明超过一屏，按 20 行分页，回显 `-- 更多，按任意键继续 --`。

## 内核要点

- **启动**：UEFI 拿内存图 → 位图分配器 → 建自己的 GDT/IDT → 4KB 恒等映射 0–4GB → 装 CR3 → 跳内核。
- **调度器**：每个任务有一根"光柱"（`pillar_height`，基准 10、范围 0–20）。升级来源有配额桶（回应 5 / 公平 4 / 睡眠 1），用 `grant_stack` 记来源标签、LIFO 回收，`10 - dip_levels + Σstanding == height` 是硬不变量；降级只有一条路径，升级后有 100 滴答保护期。
- **用户态**：GDT 16 项含 `0x1B/0x23/0x28(TSS)`；用户代码 0x400000 只读、栈 0x7FC000–0x800000 可写；syscall 走 `int $0x80`（`1 write` / `31 read_key` / `60 exit`，另有 dns/udp/http/time/gui 等）；异常按 `cs & 3` 分流，CPL3 一律杀任务。
- **ring3 shell**：36 条命令（`help` / `ef [option]` / 文件与工具命令），行编辑、历史、Tab 补全，全部经 syscall 完成；用户程序内无静态变量（`.bss` 不在扁平二进制里）。
- **网络**：PCI 枚举 + RTL8139 驱动（IO BAR、DMA 收发环），ARP 与 ICMP 数据面；内核 `net_ping` 经 syscall 暴露为 `ping`，`net` 显示 MAC/IP/链路。
- **磁盘**：ATA PIO（pc / PIIX）与 AHCI（q35 / SATA，DMA 块读写）双路径；EF-FS 在两种机器形态上都能挂载、读写，`df` 均为 16384 块。
- **AST 安全层**：`astping` 把 ASTS 帧装进 ICMP 回显载荷真实往返网关，解码后过级别守卫；ASTS 12 字节大端帧头（v1 / S / Lvl / R / Trace / Length）编解码、敏感级别单调守卫（只升不降）、按 CPU 负载 / RTT / 丢包率选择 AES-256-GCM、CHACHA20-POLY1305、AES-128-GCM；TLS 1.3 / eBPF / TPM / SmartNIC 不在本内核覆盖范围内（详见 `AST-NOTES.md`）。
- **阻塞读键**：缓冲区空就登记等待者并 `task_block`，键盘中断压字符后唤醒——空闲时 CPU 约 2%。
- **任务回收**：`DEAD` 任务保留表项，由下一次调度从别的栈上 `reap`，把 `task_t` 与 4KB 内核栈两页还给 PMM，槽位随之复用（40 轮压测内存零增长）。

## 系统工具箱

桌面右下角常驻一个原生 GUI 窗口 `TOOLBOX`（`kernel/gfx/toolbox.c`，纯内核态绘制，不跑 HTML、不跑脚本）。左栏 58px 竖排页签，鼠标点一下就换页：

| 页 | 内容 |
| --- | --- |
| PERF | CPU / 内存 / 磁盘占用条，网络实时速率，任务数 |
| TASK | 进程表（ID / 名称 / CPU% / 内存），点一行选中，再点结束；`idle` 与 `ushell` 标记为系统任务不可杀 |
| DISK | EF-FS 卷统计（块、索引、挂载次数、dirty）+ 块设备读写 ops / 字节 / 速率 |
| NET | 链路、MAC、IP、网关 + 收发累计与速率 + 协议栈状态 |
| SYS | CPUID 品牌串、核心数、内存、分辨率、uptime、页数、任务数 |
| TIME | 大号时钟 + 日期 + 星期 + uptime + 秒表（START / RESET / RESTART） |
| CALC | 4×4 虚拟计算器，整数四则 |

支撑它的是内核侧新增的记账：`sched` 每任务 `cpu_ticks` / `mem_pages` 与 `sched_proc_list/kill`，`pmm` 按任务记页，`ata`/`ahci` 块设备计数，`net` 收发计数，`efs` 卷统计；窗口系统补了客户区点击回调、可见性与遮挡裁剪。

## 文档

- `FIXES.md` — 早期三个 bug（抢占丢现场、光柱衰减到 0、固件遗留向量）的取证与修法
- `SCHED.md` / `SCHED-DESIGN-NOTES.md` / `SCHED-VERIFY.md` — 调度器条款、配额账本设计、完整检验报告
- `USER-MODE-DESIGN.md` / `USER-MODE-IMPL.md` — ring3 的六条硬前提、内存布局、落地与实测
- `SECURITY.md` — 安全报告流程、PGP 指纹、加密邮件上报方式（公钥在根目录 `public-key.asc`）

## 许可

GNU Affero General Public License v3.0（AGPL-3.0），全文见 [LICENSE](LICENSE)，与作者另一个项目 qingzhou 使用同一协议。

你可以在遵守 AGPL-3.0 的前提下自由使用、修改、分发本项目；如果你把它作为网络服务对外提供，也必须以同一协议公开对应的源码。

## 安全策略

安全报告流程、PGP 公钥与联系方式见独立文件 [SECURITY.md](SECURITY.md)。

## 未做

独立地址空间（每任务 PML4 + 切 CR3）、fd 抽象、图形、TLS 1.3 握手栈。
