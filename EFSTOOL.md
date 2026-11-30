# efstool — 在宿主侧读写 EF-FS 镜像

EF-FS 是自研格式，Linux 的 `mount` 认不出来。`tools/efstool.py` 直接按内核的布局规则读写镜像，所以可以**在启动之前**把文件塞进去，或者把镜像里的文件取出来。

## 用法

```sh
python3 tools/efstool.py format fs.img 64        # 造一块 64 MiB 的空盘（与内核 format 等价）
python3 tools/efstool.py info   fs.img           # superblock：块数、inode 数、空闲计数
python3 tools/efstool.py ls     fs.img /
python3 tools/efstool.py ls     fs.img /docs
python3 tools/efstool.py mkdir  fs.img /docs
python3 tools/efstool.py put    fs.img ./note.txt /docs/note.txt
python3 tools/efstool.py get    fs.img /docs/note.txt ./copy.txt
python3 tools/efstool.py rm     fs.img /docs/note.txt
```

## 它按什么规则写

- 块 0 是 superblock，块 1/2 是 inode 位图与块位图，块 3–66 是 inode 表（2048 × 128 B），块 67 起是数据。
- 数据块映射：`direct[12]` → 一级间接（1024 指针）→ 二级间接（1024 × 1024）。
- 目录项 32 字节：`inode(4) type(1) name_len(1) pad(2) name[24]`；`mkdir` 会补 `.` 与 `..`。
- 写文件会同步维护 `size`、`blocks`、`free_blocks`、`free_inodes` 和 superblock 校验和。

superblock 的偏移有个坑：15 个 `uint32` 之后是 `uint64 last_mount_tick`，C 结构体按 8 字节对齐，所以 tick 在 **64**、checksum 在 **72**，而不是 60/68。

## 注意事项

- **必须先停 qemu**：内核把镜像当块设备读写，同时改会互相踩。
- 工具退出时把 `dirty` 置 0，下次挂载不做孤儿块回收；如果你保留了内核残留的 dirty=1，工具也不会误清。
- `rm` 只删文件，目录要内核那边以后支持；这与内核当前行为一致。
- 镜像大小固定 64 MiB（`format` 可改），块 4096 B。

## 已验证

- 宿主侧 `put` 一个 81053 字节文件 → 内核 `ls` 显示 `81053 B` → 内核 `cat` 串口输出与源文件逐字节相同（走了间接块）。
- 宿主侧 `mkdir /docs` + `put /docs/copy.txt` → 内核 `ls /docs` 正确列出。
