# 命令系统（v4）

## 一、从"字符串比对"到"真命令行"

v3 的 shell 只有一句 `str_eq(line, "ef -v")`，整行必须一字不差才认。v4 换成标准的
三步：**切分 → 查表 → 带参执行**。

1. `tokenize()` 按空格与制表符把输入切进 `argv[]`（`ARG_MAX = 12`），`argc` 为实际个数；
   连续空格、行首空格都被吞掉，空行直接回到提示符。
2. `dispatch()` 拿 `argv[0]` 逐个 `str_eq` 比较，命中即调用对应 `cmd_*`，未命中打印
   `Unknown command: <name>`。
3. 每个命令自己看 `argc` / `argv[i]`，参数错就自己报 usage，不再靠整串匹配。

命令名与用量、描述、分组四张表都是二维 `const char` 数组，落在 `.rodata` 里，
没有指针重定位；派发用 `cmd_lookup()` 求出下标，再 `switch (index)` 调函数。
不用函数指针表的原因：函数指针数组会落进 `.data.rel.ro`，链接脚本没收录这一节，
objcopy 出来的扁平二进制里它会跑到已映射页之外，一调用就是 `#PF`。
字符串表加下标分派没有这个问题，而且命令清单只有一处定义，`help` 屏和补全都读它。

历史命令存 `struct shell_ctx { char hist[10][1024]; int hcount, hnext; }`（v10 起每槽 1024 B，
整块约 10 KiB），整块放在 `main()` 的栈上。原因同 v2：扁平二进制里没有 `.bss`，
任何静态可写变量都不存在。

## 二、可输入的命令

| 命令 | 语法 | 作用 |
| --- | --- | --- |
| `help` | `help` | 打印命令表 |
| `\h` | `\h` | 同 `help`，单独一行 |
| `ef` | `ef [option]` | 系统信息入口：版本、总览、任务、内存、CPU、文件系统；详见 `ef -h` |
| `exit` | `exit` | 退出用户态 |
| `ps` | `ps` | 列出任务：id / 名称 / 状态 / 光柱高度与 20 格条 |
| `mem` | `mem` | 物理页总数、已用、空闲与占用百分比 |
| `uptime` | `uptime` | 开机以来的滴答数与秒数 |
| `stat` | `stat` | 当前任务的光柱明细：高度、凹陷、四来源配额、保护、已运行 |
| `sleep` | `sleep <ms>` | 按毫秒睡眠，醒来打印实际时长 |
| `reboot` | `reboot` | 重启机器（走 8042 复位） |
| `calc` | `calc <expr>` | 整数四则运算，支持 `+ - * / ( )` 与一元正负 |
| `echo` | `echo <text>` | 原样打印参数，多参数以单空格拼回 |
| `repeat` | `repeat <n> <cmd...>` | 把后面的命令重复 n 次（上限 50） |
| `history` | `history` | 最近 10 条命令，带序号 |
| `cpu` | `cpu` | `cpuid` 读厂商串、家族/型号/步进、关键标志 |
| `bench` | `bench` | `rdtsc` 计时 500 万次空转，给出周期与累加和 |
| `rand` | `rand [max]` | `rdtsc` 播种的线性同余，给 max 则取模 |
| `ls` | `ls [path]` | 列目录 |
| `cat` | `cat <file>` | 打印文件内容 |
| `write` | `write [-a] <file> <text>` | 写文件，默认覆盖；`-a` 追加到文件尾 |
| `mkdir` | `mkdir <dir>` | 建目录 |
| `rm` | `rm <file>` | 删文件 |
| `cd` | `cd <dir>` | 切目录 |
| `pwd` | `pwd` | 打印当前路径 |
| `df` | `df` | 块与 inode 用量 |

`help` 屏按四组分段（基础 / 调度器 / 工具 / 文件系统），每条命令单独一行，
不在同一行用逗号或斜杠并列——有人会照着把逗号一起敲进去。

`help <cmd>` 给单条命令的详情，只打两行：`usage:` 与一句描述。

## 二点一、`ef` 与报错口径

`ef` 不再只认一句 `ef -v`，而是一个单选项解析器：短写（`-v`）和长写（`--version`）都认，
也接受不带横线的词（`version`）。不给选项时打印它自己的用法表，而不是一行版本号。

| 选项 | 长写 | 作用 |
| --- | --- | --- |
| `-v` | `--version` | 版本字符串，仍然是 `Eternal Firmament OS v0.1 (ring3)` |
| `-h` | `--help` | `ef` 自己的用法表 |
| `-i` | `--info` | 一屏总览：os / tasks / mem / fs / uptime |
| `-u` | `--uptime` | 复用 `uptime` 的输出 |
| `-m` | `--mem` | 复用 `mem` |
| `-t` | `--task` | 复用 `ps` 的柱状表 |
| `-c` | `--cpu` | 复用 `cpu` |
| `-f` | `--fs` | 复用 `df` |
| `-a` | `--all` | 总览 + 任务表 + 文件系统三块 |

`ef -i` 只走已有系统调用（`SYS_PS` / `SYS_MEMINFO` / `SYS_FSINFO` / `SYS_TICKS`），
没有为它新增 syscall；输出固定五行，标签对齐到第 8 列：

```
os      Eternal Firmament OS v0.1 (ring3)
tasks   2
mem     364 / 65208 pages (0.5%)
fs      69 / 16384 blocks, 2045 inodes free
uptime  4 s (468 ticks)
```

报错分成两处，但共用一种口吻：都以 `ef: ` 开头，第二行给下一步动作。

未知选项（`ef -z`）：

```
ef: unknown option '-z'
ef: try 'ef -h' for options
```

未知命令（`dispatch` 的兜底分支）与 `help <不存在的命令>` 走同一个 `no_such_cmd()`：
先按编辑距离在 25 条命令里找最近的一条，距离 ≤2（或 ≤ 输入长度的三分之一）就给出建议，
否则只留提示。

```
ef: unknown command 'lst'
ef: did you mean 'ls'?
ef: type 'help' for 25 commands
```

`xyzzy` 这类离所有命令都远的输入不会硬凑建议：

```
ef: unknown command 'xyzzy'
ef: type 'help' for 25 commands
```

## 二点二、把 128 B 换成 4 KiB

这一步只动 shell，不动 FS：`LINE_MAX 128 → 1024`，`write` 增加 `-a` 走
`SYS_LSEEK(fd, 0, SEEK_END)` 后接 `SYS_WRITE_FILE`。`efs.c` 的 `write_raw` 本来就按
逻辑块号循环 `map_block`，多块写不需要改内核。

实测（`/tmp/w.log`，70 次追加 × 59 B）：

```
ef> df                      → blocks used 68
ef> write -a big.txt L00 …  → 70 行追加，每行 59 B
ef> df                      → blocks used 70（+2 块：4130 B 占两块）
ef> write s.txt hello
ef> write s.txt world       → cat s.txt 只剩 world（覆盖生效）
```

镜像侧核对：

```
$ efstool get t.img /big.txt out.txt   → 4130 bytes
$ md5sum big_src.txt out.txt            → 997167d6…，两文件相同
```

覆盖写、追加写、冷启动持久化（重启后 `cat big.txt` 与源文件逐字节一致）均通过；
`df` 的 inode 只随文件数增加，块数按 ⌈size/4096⌉ 增长。

两个副作用要知道：历史环从 10×128 变成 10×1024，`shell_ctx` 涨到约 10 KiB，仍在
64 KiB 用户栈内；单行 1 KiB 在 40 列终端里会折成二十多行，回显很吵，折行/滚动策略
留到编辑器阶段一起做。

## 二点五、行编辑

- **Tab 补全**：按命令名前缀匹配。唯一命中就补成完整名字并跟一个空格；多个命中就把候选
  逐个列出来（每行一个），再重画本行；零命中原样不动。
- **上下键翻历史**：上键往回翻，下键往回走，走到最新一条之外就清空回到空白行。
  重画用 `\r` 加 `\x1b[K` 清行，再补提示符与已输入内容。
- **行内光标**：左右键移动，Home / End 跳到行首与行尾，Delete 删光标处的字符，
  退格删光标前一个字符，中间插入字符把后半行右移。行尾插入只追加一个字符，
  其余情况整行重画。
- 重画的做法：`\r` + `\x1b[K` 清掉本行，重打提示符与整行，再按 `len - cur`
  发 `\x1b[nD` 把光标退回到插入点。
- 方向键靠键盘驱动的扩展码：驱动记住 `0xE0` 前缀，把 `0x48/0x50/0x4B/0x4D/0x47/0x4F/0x53`
  翻成 `ESC [ A/B/D/C/H/F` 与 `ESC [ 3 ~` 塞进键缓冲；shell 读到 `ESC` 就再读后续字节判断。
- Tab 键 `0x0F` 也补进了映射表。

**Ctrl 修饰与 Emacs 键位**：驱动加了 `ctrl_down`（左 Ctrl `0x1D`，右 Ctrl 是 `E0 1D`），
按住 Ctrl 打字母时把 `a`–`z` 翻成 `0x01`–`0x1A` 再进缓冲。shell 收到这些控制码就执行对应动作：

| 键 | 动作 |
| --- | --- |
| `Ctrl-A` / `Ctrl-E` | 光标到行首 / 行尾 |
| `Ctrl-B` / `Ctrl-F` | 左移 / 右移一格 |
| `Ctrl-D` | 删光标处字符（行空时不动） |
| `Ctrl-K` | 删光标到行尾 |
| `Ctrl-U` | 删整行 |
| `Ctrl-W` | 删光标前一个词（先跳空格再跳非空格） |
| `Ctrl-T` | 交换光标前的两个字符（在行尾时交换最后两个） |
| `Ctrl-L` | 清屏（`ESC[2J ESC[H`）后重画本行 |
| `Ctrl-C` | 打 `^C` 丢掉当前行，重新给提示符 |
| `Ctrl-P` / `Ctrl-N` | 历史回退 / 前进，等同上下键 |
| `Ctrl-Y` | 粘回最近一次 kill 的内容；再按一次换成更早的一条（yank-pop） |

**kill 环**：`Ctrl-K` / `Ctrl-U` / `Ctrl-W` 删掉的文本不再直接丢弃，而是压进一个
6 槽的环，每槽最多 64 字符，写在 `shell_ctx` 里（同样在栈上）。`Ctrl-Y` 先插入最新一条；
如果上一次操作就是 `Ctrl-Y`，再按一次会先把刚才插进去的那段删掉，换成环里更早的一条，
转完一圈回到最新。按下任何其他键就结束这一轮 yank。

命令名大小写敏感：`Echo` 不是 `echo`，会走到 `Unknown command`。

## 三、支撑这些命令的五个新系统调用

| 号 | 名称 | 参数 | 返回 |
| --- | --- | --- | --- |
| 5 | `SYS_TICKS` | — | 开机滴答数 |
| 6 | `SYS_MEMINFO` | `rdi` = 3 个 u64 的缓冲区 | 0 / 负错误码 |
| 7 | `SYS_PS` | `rdi` 缓冲, `rsi` 容量 | 写入的任务条数 |
| 8 | `SYS_REBOOT` | — | 不返回 |
| 9 | `SYS_STAT` | `rdi` = `struct task_stat` | 0 / 负错误码 |

`SYS_SLEEP` 的参数位置从 `rbx` 统一改成 `rdi`，与其余调用保持同一套 ABI。
内核侧新增 `copy_out()`：先用 `user_range_ok()` 逐页校验目标区间属于用户空间
（上限 `0x800000`），再 `memcpy`，避免用户传内核地址把数据写进内核。

## 四、键盘补 Shift 与符号

v3 的驱动对 `scancode & 0x80` 一律 `return`，没有 Shift 状态，斜杠 `0x35` 也没映射，
所以 `calc` 实际打不出 `+ * / ( )`。v4 补上：

- `shift_down` 状态，`0x2A` / `0x36` 按下置 1，松开（`0xAA` / `0xB6`）清 0；
- 字母、数字、`- = / [ ] \ ; ' , .` 全部走 `shifted(base, with_shift)`；
- 于是 Shift 组合得到 `A-Z`、`! @ # $ % ^ & * ( ) _ + ? { } | : " < >`。

注意：QEMU 监视器的 `sendkey shift-8` 不会真正按住 Shift（实测出来是裸 `8`），
验证 Shift 必须用 QMP 的 `input-send-event` 分别发按下与抬起。

## 五、实测（`/tmp/C5.log`，冷启动一次跑完）

```
ef> calc 1+2*3
7
ef> calc (1+2)*3-4/2
7
ef> calc 2*(3+4
calc: syntax error
ef> calc 1/0
calc: divide by zero
ef> ps
id  name      state     pillar
 0  idle      ready     |                    | 0
 1  ushell    running   |===============     | 15
ef> stat
task ushell id=1
  height  15  (base 10, dip 0)
  stand   resp 5 / fair 0 / sleep 0 / manual 0
  quota   5 / 4 / 1 / 0
  run     0 ticks
ef> mem
total 65230 pages, used 317, free 64913
usage 0.4% of 260920 KiB
ef> history
1  calc 1/0
2  Echo MixedCase Test
3  repeat 3 ef -v
4  history
```

`ps` 里 shell 的光柱是 15：基数 10 加按键回应挣来的 5 点，配额正好用满 `回应 5`。
`stat` 的 `resp 5` 与 `quota 5` 对得上，说明快照读的就是调度器的真实账本，
不是另抄一份。

参数校验也都验过：`sleep` 无参打 usage、`sleep abc` 打 `bad value`、
`repeat 0` 与 `repeat abc` 都打 `bad count`、`ps extra` 忽略多余参数照常执行。

`reboot` 实走 8042 复位，日志里出现第二次 `Kernel started (UEFI)`，冷启动一遍完整回来。

## 五点五、行编辑实测（`/tmp/C6.log`）

```
ef> he<TAB>
ef> help calc
usage: calc <expr>
Integer arithmetic, e.g. calc 1+2*3
ef> e<TAB>
  ef
  exit
  echo
ef> help nosuch
help: no such command nosuch
```

Emacs 键位（`/tmp/D1.log`、`/tmp/D2.log`）：

```
ef> pxs      Left, Ctrl-D   → ef> px
ef> helpmeow Ctrl-W         → 整词删掉，行清空
ef> ps  uptime  Ctrl-W      → ef> ps  （尾空格与单词一起删）
ef> calc 2*3 Ctrl-L         → 清屏后重画，回车得 6
ef> ech      Ctrl-T         → ef> ehc（交换末两字符）
ef> ps  Ctrl-A, x, Ctrl-E, y → ef> xpsy
ef> calc 1+  Ctrl-C         → ^C 丢弃本行
ef> Ctrl-P / Ctrl-N         → 历史回放再退回空白行
ef> echo abcdef  Ctrl-W, Ctrl-Y   → ef> echo abcdef，回车打出 abcdef
ef> aaa Ctrl-U; bbb Ctrl-U; Ctrl-Y Ctrl-Y → 先 bbb 再换成 aaa（yank-pop）
```

行内光标（`/tmp/C8.log`）：

```
ef> elp          Home, 再敲 h       → ef> help，回车后打出整屏帮助
ef> abcd         Home, Delete×2     → ef> cd，回车执行
ef> xyz          Left, 退格         → ef> xz，回车执行
ef> echo helo    Left, 敲 l         → ef> echo hello
ef> ps           Home 再 End        → 光标回行尾，回车正常执行
```

历史翻页：先敲 `ps` 再敲 `mem`，连按两次上键回放 `ps` 前面那条，再按下键回到最新一条。
Tab 显示候选时按表的定义顺序排（`ef` / `exit` / `echo`），不是字母序。

## 五点六、用户态页数

v6 之前代码区按 blob 实际大小动态映射（当时 4 页），栈 4 页；每加一段功能都在逼近上限。
v7 改成两个固定预算：

| 区域 | 页数 | 地址 |
| --- | --- | --- |
| 代码区 | 16 页（64 KiB） | `0x400000` 起 |
| 用户栈 | 16 页（64 KiB） | `0x800000` 往下 |

代码区按 `max(blob 大小, 16 页)` 映射，多出来的页零填充且只读，留给后续长个子的
`.text` / `.rodata`；栈扩到 64 KiB，`shell_ctx`（历史 10 KiB + kill 环 384 字节）
和 `repeat` 的递归调用都宽裕了。

顺带补了**退出回收**：`reap_dead_tasks()` 遇到 `is_user` 的任务先调
`user_image_unload()`，把代码区与栈的每一页 `mmu_virt_to_phys` 找到物理页、
`mmu_unmap_page` 拆映射、`pmm_free_page` 还回去。以前这两块从不回收，
4 页栈时漏得不多，16 页就会明显。

实测（`/tmp/E3.log`，临时给 `reap` 加了 `serial_print_hex(pmm_used_memory())` 打点）：
`mem` 报 `used 344`，`exit` 之后打点值是 `0x138000`，正好是 `312 × 4096`，
差值 32 页 = 代码 16 + 栈 16，一页不差。打点验证完已撤掉，`/tmp/E4.log` 里没有多余输出。

## 七、文件系统命令（v9）

数据盘是独立的 `fs.img`（64 MiB，IDE 第二块盘），块大小 4 KiB，布局与 `FS-DESIGN.md` 一致：
super 在第 0 块、inode 位图 1、块位图 2、inode 表 3 起、数据区 67 起（16384 块 / 2048 inode）。
`fs.img` 全零时首次启动自动格式化，之后直接挂载。

| 命令 | 作用 |
| --- | --- |
| `ls [path]` | 列目录，缺省列当前目录 |
| `cat <file>` | 打印文件内容 |
| `write [-a] <file> <text>` | 写入（覆盖）或追加（`-a`），自动补换行；单次受行缓冲 1024 B 约束 |
| `mkdir <dir>` | 建目录 |
| `rm <file>` | 删文件（目录拒绝） |
| `cd <dir>` | 切目录，支持 `.` `..` 与绝对路径 |
| `pwd` | 打印当前路径 |
| `df` | 块与 inode 用量 |

路径解析：`/` 开头从根走，否则从当前目录走；`.` `..` 逐段归一化，`pwd` 永远输出不带尾斜杠的绝对路径。

新增系统调用（用户态只能通过它们碰盘）：

| 号 | 名字 | 号 | 名字 |
| --- | --- | --- | --- |
| 10 | open | 17 | mkdir |
| 11 | close | 18 | unlink |
| 12 | read | 19 | sync |
| 13 | write_file | 20 | chdir |
| 14 | lseek | 21 | getcwd |
| 15 | fstat | 22 | fsinfo |
| 16 | readdir | | |

### 七点一、盘怎么被认出来的

`ata_init` 扫四个组合（主/次通道 × 主/从盘位），每个位置发 IDENTIFY `0xEC`，能读到 256 字
才登记；随后逐个盘读第 0 块看魔数 `EF-SS`，命中的挂载，都没有魔数就挑非启动盘格式化，
所以不会把 FAT 启动盘当数据盘格式化。

读写一律按单扇区发命令（8 个扇区一次发会在 PIIX 上静默丢命令，状态停在 `0x50` 无 DRQ），
每扇区等 DRQ、写完读回校验，失败重试三次。压测 40 轮写读，失败 0 次。

### 七点二、写穿缓存

块缓存 8 槽，但**改完立即落盘**（`bc_mark_dirty` 直接 `ata_write_block`），不再是写回。
位图单独占两块缓冲（`g_ibit` / `g_bbit`），不走缓存，避免被槽位淘汰顺手丢掉。
挂载顺序必须是"先拷 superblock 到全局，再读两块位图"，反过来会把 superblock 当位图读进来，
后果是分配器把已用的块再分一次。

### 七点三、实测

```
ef> ls                 d  .    d  ..    d  dir1
ef> mkdir dir1         （无输出）
ef> cd dir1            ef> pwd  →  /dir1
ef> write note.txt ef-fs works   wrote 12 bytes to note.txt
ef> cat note.txt       ef-fs works
ef> cd ..              ef> pwd  →  /
ef> cat /dir1/note.txt ef-fs works
ef> rm /dir1/note.txt  ef> df  →  used 69  free 16315 / inodes free 2045
```

一致性：格式化后 `used 68 / inode free 2046`，`mkdir` 加 1 块 1 inode，写文件再加 1 块 1 inode，
`rm` 两块都退回去；两次硬关机重启后 `cat` 仍能读出内容，说明写穿 + FLUSH 落地。

### 七点四、机器

q35 的第二块 `-drive if=ide` 落在 `ich9-ahci` 的 SATA 端口（设备路径 `Sata(0x1)`），
`0x1F0/0x170` 这套 legacy PIO 端口在 q35 上探不到盘；当前 `run` 目标固定 `-machine pc`（PIIX4
真 IDE）。要在 q35 上跑得补 AHCI 驱动，属于后续工作。

## 八、目前没有的（命令层）

- 引号与转义：`echo "a  b"` 会被切成两个参数；
- 管道、重定向、`&&`；
- Tab 只补命令名，参数位置（比如路径）没有补全；
- 没有多行缓冲区与横向滚动区：单行上限 1024 B，超出就截断；
- kill 环只有 6 槽、每槽 64 字符，超出就截断；
- 没有正则式搜索历史（`Ctrl-R` 那类）。

## 五、网络与安全层

| 命令 | 说明 |
| --- | --- |
| `net` | 显示网卡 MAC、链路状态、本机 IP 与网关 |
| `ping <a.b.c.d>` | ARP 解析网关后发 ICMP Echo，打印往返周期数 |
| `ast` | 显示 AST 安全层状态：帧编解码、级别守卫、当前套件 |
| `astping [a.b.c.d]` | 把 ASTS 帧装进 ICMP 回显载荷发往网关，回收后解码并过级别守卫 |
