# EF-FS 设计（v1 草案）

Eternal Firmament 自己造的文件系统。EFFS 是名字，v1 是这一版的范围。

## 一、目标与非目标

**目标**

1. 能挂载、能列目录、能读写普通文件，能建目录与删除。
2. 结构简单到可以在一份文档里讲清楚，不抄 ext2 的复杂度。
3. 崩溃后能判断"上次没干净卸载"，并且不会因为掉电留下指向已释放块的 inode。
4. 全部代码自己写，不借 Linux 任何实现。

**非目标（v1 明确不做）**

- 日志 / 事务。掉电允许泄漏块（orphan blocks），不允许数据被错指。
- 权限、属主、时间之外的元数据、符号链接、硬链接多级、稀疏文件。
- 并发安全到多核级别。现在单核，用一把全局锁串行化即可。
- 与 FAT32 兼容。引导盘仍是 FAT32，由 UEFI 读；EFFS 只认自己的盘。

## 二、盘放哪里

现在 `disk.img` 是**整盘 FAT32**（没有分区表，`mkfs.fat` 直接格式化 64 MiB），
`bootloader.efi` 与 `kernel.elf` 都在它的根目录里。EFFS 不能塞进这块盘的空闲区：
FAT32 认为那些簇是空闲的，任何一次 FAT 写入都可能覆盖掉。

所以 EFFS 用**第二块盘**：`fs.img`，64 MiB，挂 IDE 从盘（secondary master）。
引导盘保持只读用途，数据盘独立格式化。这样两套文件系统互不干扰，格式化也不会砸掉引导。

代价是 `run.sh` 与 Makefile 要多传一个 `-drive`；收益是任何一块盘都能单独替换。

## 三、分层

```
ring3 shell  (ls / cat / write / mkdir / rm / cd / pwd / df)
      │  syscall 10..20
kernel VFS   (路径解析、fd 表、stat 组装)
      │
EF-FS        (superblock / inode / 目录项 / 位图分配 / 一致性检查)
      │
block cache  (8 × 4 KiB，写回)
      │
ATA PIO      (LBA28，读 8 扇区拼一个块)
      │
fs.img
```

每层只认下一层的接口。VFS 不知道扇区，ATA 不知道 inode。

## 四、块设备层：ATA PIO

先用 PIO，不碰 DMA。参数：

- 主盘通道 `0x1F0`–`0x1F7`，控制 `0x3F6`；从盘通道 `0x170`–`0x177`，控制 `0x376`。
- LBA28：`0x1F6` 写 `0xE0 | ((lba >> 24) & 0x0F)`（从盘用 `0xB0` 起）。
- 读：`0x1F2` 扇区数、`0x1F3..0x1F5` LBA 低 24 位、`0x1F7 = 0x20`；每次读状态前先连读四次
  状态寄存器凑 400ns 延时，再等 `BSY` 清、`DRQ` 置，`insw` 读 256 个字。
- 写：同上但命令 `0x30`，写完发 `0xE7`（FLUSH CACHE）再等 `BSY` 清。
- 错误：`ERR` 置位就返回 `-EIO`，不做重试（QEMU 上不会出，真机上以后再加）。

一个 4 KiB 块 = 连续 8 个扇区。读块函数内部循环 8 次，对外只暴露
`blk_read(u32 block, void *buf)` / `blk_write(u32 block, const void *buf)`。

## 五、块缓存

- 8 个槽，每槽 4 KiB，静态数组放内核 `.bss`（32 KiB，不占堆）。
- 键是块号（单盘，不需要 dev 字段）。
- 命中直接拷；未命中取最久未用槽，脏就先写回。
- 写只改缓存并置脏，`sync()` 或换出时才落盘。
- 不做预读。目录扫描靠"一次读一块"就够。

## 六、磁盘布局（64 MiB，块 4 KiB，共 16384 块）

| 块号 | 内容 | 大小 |
| --- | --- | --- |
| 0 | superblock | 1 块 |
| 1 | inode 位图（2048 位） | 1 块 |
| 2 | 块位图（16384 位） | 1 块 |
| 3–66 | inode 表（2048 个 × 128 B） | 64 块 |
| 67–16383 | 数据区 | 16317 块（约 63.7 MiB） |

格式化时就把根目录的数据块分配好，根 inode 固定为 **1**，根目录里放 `.` 与 `..` 两项。

inode 编号 0 永远表示"空"，所以 2048 个 inode 里可用 2047 个。

## 七、数据结构

### superblock（块 0 起始）

```c
struct efs_super {
    u32 magic;          /* 'EFFS' = 0x45464653 */
    u32 version;        /* 1 */
    u32 block_size;     /* 4096 */
    u32 total_blocks;   /* 16384 */
    u32 inode_count;    /* 2048 */
    u32 inode_size;     /* 128 */
    u32 inode_table;    /* 3 */
    u32 inode_bitmap;   /* 1 */
    u32 block_bitmap;   /* 2 */
    u32 first_data;     /* 67 */
    u32 root_inode;     /* 1 */
    u32 free_blocks;
    u32 free_inodes;
    u32 mount_count;
    u32 dirty;          /* 1 = 上次没干净卸载 */
    u64 last_mount_tick;
    u32 checksum;       /* 前 60 字节的简单累加校验 */
    u8  pad[4096 - 64];
};
```

`dirty` 是唯一的崩溃证据。挂载时若已经是 1，说明上回掉电，打印警告并要求显式
`fsck` 才能继续写；只读挂载不受影响。

### inode（128 B）

```c
struct efs_inode {
    u16 mode;           /* 0 空闲, 1 普通文件, 2 目录 */
    u16 nlink;
    u32 size;           /* 字节数 */
    u32 blocks;         /* 占用的数据块数 */
    u32 atime, mtime;   /* PIT 滴答 */
    u32 direct[12];
    u32 indirect;       /* 一块 1024 个块号 */
    u32 dindirect;      /* 一级间接的间接 */
    u32 reserved[13];   /* 凑满 128 B */
};
```

最大文件 = (12 + 1024 + 1024²) × 4 KiB，远超 64 MiB 盘，够用。

### 目录项（32 B，每块 128 项）

```c
struct efs_dirent {
    u32 inode;          /* 0 = 空项 */
    u8  type;           /* 1 文件, 2 目录 */
    u8  name_len;       /* 1..30 */
    u8  pad[2];
    char name[24];      /* 不存结尾 0 */
};
```

名字最长 24 字节，比较区分大小写，目录项不排序，线性扫描。删文件把 `inode` 置 0，
不做空位压缩；目录大了以后再加一级哈希索引。

## 八、分配与空闲管理

- 块位图一位一块，inode 位图一位一个 inode，首次适配，从头扫。
- 分配顺序固定：**先写数据块 → 再写 inode → 最后置位图**。反过来会出现
  "位图说占用、inode 没指向"的泄漏；按这个顺序最多泄漏块，不会出现野指针。
- 释放顺序反过来：先清位图，再清 inode 指针。
- 目录项写入与删除都在文件数据块内完成，同样走块缓存。

## 九、崩溃一致性（v1 的承诺边界）

保证：

1. 任何时刻 inode 里出现的块号，都在位图里被标记占用（顺序保证）。
2. superblock 的 `dirty` 在挂载时立刻置 1 并落盘，卸载时清 0。
3. 掉电后不会出现"两个 inode 指向同一块"（分配只在位图空闲时发生）。

不保证：文件内容完整、目录项不丢、空闲块不泄漏。这些要靠后续 `fsck` 或日志。

## 十、VFS 与文件描述符

- 每个任务一张 fd 表，8 项。0/1/2 保留（现在是 syscall 直写，不接文件）。
- `struct file { u32 inode; u32 off; u8 flags; u8 used; }`，flags 为 `O_RDONLY / O_WRONLY / O_RDWR / O_CREAT`。
- 路径解析：从 `/` 或当前目录开始，逐段查目录项；支持 `.` 与 `..`；最大深度 16；绝对路径以 `/` 开头。
- 打开的 inode 记 `nlink`，删除时 `nlink--`，归零才真正释放数据块。
- 一个全局 `fs_lock`：进入任何 EF-FS 操作前关中断并置标志，退出恢复。单核下够用，也挡住 syscall 中途被调度器切走。

## 十一、系统调用（延续现有编号）

| 号 | 名字 | 参数 | 返回 |
| --- | --- | --- | --- |
| 10 | `SYS_OPEN` | rdi=路径, rsi=flags | fd 或负错误码 |
| 11 | `SYS_CLOSE` | rdi=fd | 0 / 负 |
| 12 | `SYS_READ` | rdi=fd, rsi=buf, rdx=len | 读到的字节数 |
| 13 | `SYS_WRITE_FILE` | rdi=fd, rsi=buf, rdx=len | 写入字节数 |
| 14 | `SYS_LSEEK` | rdi=fd, rsi=offset, rdx=whence | 新偏移 |
| 15 | `SYS_STAT` | rdi=路径, rsi=`struct efs_stat*` | 0 / 负 |
| 16 | `SYS_READDIR` | rdi=fd, rsi=buf, rdx=max | 写入的项数 |
| 17 | `SYS_MKDIR` | rdi=路径 | 0 / 负 |
| 18 | `SYS_UNLINK` | rdi=路径 | 0 / 负 |
| 19 | `SYS_SYNC` | — | 0 |

全部沿用 `user_range_ok` 校验用户缓冲区；`SYS_WRITE_FILE` 单独编号是为了不破坏
已有的 `SYS_WRITE`（fd 1 直写串口/屏幕）。

## 十二、shell 命令（M4 接入）

| 命令 | 说明 |
| --- | --- |
| `ls [path]` | 列目录，显示类型、大小、名字 |
| `cat <file>` | 输出文件内容 |
| `write <file> <text>` | 覆盖写入一行文本 |
| `mkdir <path>` | 建目录 |
| `rm <path>` | 删文件 |
| `cd <path>` / `pwd` | 切目录与显示当前路径 |
| `df` | 块与 inode 使用率 |

## 十三、分阶段与验收

| 阶段 | 内容 | 验收标准 |
| --- | --- | --- |
| M1 | ATA PIO 读一块；打印 superblock；校验 magic | 冷启动两次，日志里 magic/块数/inode 数与格式化参数一致 |
| M2 | 只读 FS：路径解析、`ls`、`cat` | 预置的文件能被列出并完整读出，字节数与 `dd` 造盘时一致 |
| M3 | 写路径：创建、写入、追加、`mkdir`、`rm`、分配与释放 | 写 1 KiB/4 KiB/跨块文件，读回校验；删后 `df` 空闲块回到原值 |
| M4 | shell 集成 + `dirty` 标记 + 只读检查 | 写后 `kill -9` qemu，重启显示 dirty 警告；再干净卸载后警告消失 |
| M5（可选） | `fsck`、双间接、目录哈希、日志 | 按需 |

## 十四、测试办法

1. `fs.img` 由 Makefile 用 `dd` 造 64 MiB 零盘，首次挂载发现 magic 不对就格式化并打印布局。
2. 验证写入：shell `write` 之后用 `dd` 从 `fs.img` 的对应块 dump，和预期字节比对。
3. 掉电测试：`write` 后立刻 `pkill -9 qemu`，重启看 `dirty=1` 警告。
4. 回归：现有的 ring3 命令全部仍要可用（FS 加进来后 `mem`、`ps` 读数会变，属正常）。

## 十五、风险与取舍

- **没有日志**：掉电可能丢刚写的文件或泄漏块，但不会把盘指坏。这是 v1 用简单换安全的取舍。
- **全局锁**：单核够用；多核要换成自旋锁并拆分粒度。
- **块缓存写回**：进程退出不等于落盘，必须 `sync` 或卸载。shell 的 `write` 命令末尾会调 `SYS_SYNC`。
- **无权限模型**：任何任务可读写整盘。等有多个用户任务时再补。
- **inode 固定 2048**：64 MiB 盘上够用；要扩容得改布局，v1 不做在线扩。

## 十六、需要你拍板的三件事

1. **数据盘独立**（`fs.img`，推荐）还是塞进 `disk.img` 尾部？独立更干净，代价是多传一个 `-drive`。
2. **块大小 4 KiB**（推荐，和页大小一致，缓存与页对齐都省事）还是 1 KiB（碎片少但间接层更早触发）？
3. **`cd` / `pwd` 要不要**？路径解析本来就按段走，支持当前目录只多存一个字符串，推荐要。
