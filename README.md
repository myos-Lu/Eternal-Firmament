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
*.md             设计文档与实测报告
```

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

## 许可

GNU Affero General Public License v3.0（AGPL-3.0），全文见 [LICENSE](LICENSE)，与作者另一个项目 qingzhou 使用同一协议。

你可以在遵守 AGPL-3.0 的前提下自由使用、修改、分发本项目；如果你把它作为网络服务对外提供，也必须以同一协议公开对应的源码。

## 安全策略

安全问题的公开讨论会放大风险，所以这个项目**只接受私下报告**：发现漏洞、越权、内存破坏、可被利用的内核缺陷，请不要开 issue、不要发公开帖子，直接按下面的方式发邮件。

### 联系方式

- 安全报告邮箱：**jssntsbczmfzfc2622@foxmail.com**（与本仓库 PGP 公钥的 UID 一致）
- 日常联系邮箱：jssntsbczmfzfc2622@qq.com（仓库顶部公示地址，同一人）
- 仓库：<https://github.com/myos-Lu/Eternal-Firmament>

### PGP 公钥

| 项 | 值 |
| --- | --- |
| UID | Lu Ziyang `jssntsbczmfzfc2622@foxmail.com` |
| 指纹 | `6026 7A39 BF35 51CE 3CEB  2670 41AB AF67 5659 819E` |
| 无空格指纹 | `60267A39BF3551CE3CEB267041ABAF675659819E` |
| 主钥 | RSA 4096 [SC]（签名 / 认证） |
| 子钥 | RSA 4096 [E]（加密） |
| 有效期 | 2026-07-22 至 2027-07-22 |

```
-----BEGIN PGP PUBLIC KEY BLOCK-----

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
dNacb/ZkoH0ePX465Jc/rX0194Y1zT9rgQQ8
=GTYA
-----END PGP PUBLIC KEY BLOCK-----
```

### 报告安全问题时如何加密邮件

1. 先导入并核对公钥。**指纹必须逐位对上**，对不上就不要用这把钥：

   ```
   gpg --import public-key.asc
   gpg --fingerprint jssntsbczmfzfc2622@foxmail.com
   ```

   期望输出里有 `6026 7A39 BF35 51CE 3CEB 2670 41AB AF67 5659 819E`。

2. 把报告写成文件再加密（不要把正文直接贴进 `--encrypt` 的 stdin，容易把换行吃掉）：

   ```
   gpg --output report.txt.asc --encrypt --armor \
       --recipient jssntsbczmfzfc2622@foxmail.com report.txt
   ```

   加密后的 `report.txt.asc` 是纯 ASCII，可以直接贴进邮件正文或作为附件。

3. 邮件本身这样组织：
   - 主题：`[SECURITY] <一句话标题>`，不要写具体漏洞细节；
   - 正文：可以明文的只有三样——受影响的版本或提交号（如 `0272b4f`）、影响面的一句话概括（如「用户态可越权读内核内存」）、以及你希望怎么署名；
   - 附件：`report.txt.asc`，复现步骤、PoC、崩溃现场的寄存器与栈、gdb 输出全放在加密内容里；
   - 如果这次报告**不能**加密（比如手上没有可用的 gpg 环境），请先只发主题和一句话概括，说明「需要明文或其它渠道沟通」，再约定下一步，不要直接把利用代码明文发出来。

4. 我不会索要私钥、不会要求你把 PoC 上传到第三方平台，也不会用非上表邮箱回复安全报告。收到不符合上述形式的邮件，会先回信确认身份再继续。

5. 确认收到后会尽快回复并同步修复进度；修复提交里可以按你的要求署名或匿名致谢。

本仓库的 PGP 公钥与作者另一个项目 [qingzhou](https://github.com/myos-Lu/qingzhou) 的 `SECURITY.md` 公布的是同一把钥，指纹可以交叉验证。

## 未做

独立地址空间（每任务 PML4 + 切 CR3）、fd 抽象、图形、TLS 1.3 握手栈。
