#!/usr/bin/env python3
"""efstool - host-side reader/writer for EF-FS images.

EF-FS layout (matches kernel/fs/efs.c):
  block 0        superblock
  block 1        inode bitmap
  block 2        block bitmap
  block 3..66    inode table (2048 inodes x 128 B)
  block 67..     data

usage:
  efstool.py format <img> [size_mb]
  efstool.py info  <img>
  efstool.py ls    <img> [path]
  efstool.py put   <img> <local-file> <path-in-image>
  efstool.py get   <img> <path-in-image> <local-file>
  efstool.py mkdir <img> <path-in-image>
  efstool.py rm    <img> <path-in-image>
"""

import os
import struct
import sys

BS = 4096
MAGIC = 0x45464653
VERSION = 1
INODE_SIZE = 128
NAME_MAX = 24
DIRENT = 32
DIRECT = 12
PTRS = BS // 4

MODE_FREE, MODE_FILE, MODE_DIR = 0, 1, 2


class EfsError(Exception):
    pass


class Image:
    def __init__(self, path, writable=False):
        self.path = path
        self.f = open(path, "r+b" if writable else "rb")
        self.sb = None
        self.ibitmap = None
        self.bbitmap = None
        self.load()

    def close(self):
        if not self.f.closed:
            self.f.close()

    def load(self):
        raw = self.read_block(0)
        (magic, version, bs, total, icount, isize, itable, ibm, bbm, first_data,
         root, free_blocks, free_inodes, mounts, dirty) = struct.unpack_from("<15I", raw, 0)
        last_tick, = struct.unpack_from("<Q", raw, 64)
        checksum, = struct.unpack_from("<I", raw, 72)
        if magic != MAGIC:
            raise EfsError("not an EF-FS image (magic=%08x)" % magic)
        if bs != BS:
            raise EfsError("block size %d, expected %d" % (bs, BS))
        self.sb = dict(magic=magic, version=version, block_size=bs, total_blocks=total, inode_count=icount,
                       inode_size=isize, inode_table=itable, inode_bitmap=ibm, block_bitmap=bbm,
                       first_data=first_data, root_inode=root, free_blocks=free_blocks,
                       free_inodes=free_inodes, mount_count=mounts, dirty=dirty,
                       last_mount_tick=last_tick, checksum=checksum)
        self.ibitmap = self.read_block(ibm)
        self.bbitmap = self.read_block(bbm)

    # --- raw block io -------------------------------------------------
    def read_block(self, blk):
        self.f.seek(blk * BS)
        data = self.f.read(BS)
        if len(data) != BS:
            raise EfsError("short read at block %d" % blk)
        return bytearray(data)

    def write_block(self, blk, data):
        self.f.seek(blk * BS)
        self.f.write(bytes(data))

    def zmem(self, blk):
        self.write_block(blk, bytearray(BS))

    # --- bitmaps ------------------------------------------------------
    def bit(self, bitmap, i):
        return (bitmap[i // 8] >> (i % 8)) & 1

    def setbit(self, bitmap, i, val):
        if val:
            bitmap[i // 8] |= 1 << (i % 8)
        else:
            bitmap[i // 8] &= ~(1 << (i % 8))

    def block_used(self, b):
        return self.bit(self.bbitmap, b)

    def alloc_block(self, near=0):
        total, first = self.sb["total_blocks"], self.sb["first_data"]
        start = near if first <= near < total else first
        for pass_no in (0, 1):
            lo, hi = (start, total) if pass_no == 0 else (first, start)
            for b in range(lo, hi):
                if self.block_used(b):
                    continue
                self.setbit(self.bbitmap, b, 1)
                self.zmem(b)
                self.sb["free_blocks"] -= 1
                return b
        raise EfsError("no free block")

    def free_block(self, b):
        if b < self.sb["first_data"] or b >= self.sb["total_blocks"]:
            return
        if not self.block_used(b):
            return
        self.setbit(self.bbitmap, b, 0)
        self.sb["free_blocks"] += 1

    def alloc_inode(self, mode):
        for i in range(self.root_inode() + 1, self.sb["inode_count"]):
            if self.bit(self.ibitmap, i):
                continue
            self.setbit(self.ibitmap, i, 1)
            self.sb["free_inodes"] -= 1
            self.wr_inode(i, dict(mode=mode, nlink=1, size=0, blocks=0,
                                  atime=0, mtime=0,
                                  direct=[0] * DIRECT, indirect=0, dindirect=0))
            return i
        raise EfsError("no free inode")

    def free_inode(self, ino):
        if ino < 1 or ino >= self.sb["inode_count"]:
            return
        if not self.bit(self.ibitmap, ino):
            return
        self.setbit(self.ibitmap, ino, 0)
        self.sb["free_inodes"] += 1

    def root_inode(self):
        return self.sb["root_inode"]

    # --- inodes -------------------------------------------------------
    def ino_pos(self, ino):
        return self.sb["inode_table"] + (ino * INODE_SIZE) // BS, (ino * INODE_SIZE) % BS

    def rd_inode(self, ino):
        blk, off = self.ino_pos(ino)
        raw = self.read_block(blk)[off:off + INODE_SIZE]
        (mode, nlink, size, blocks, atime, mtime) = struct.unpack_from("<HHIIII", raw, 0)
        direct = list(struct.unpack_from("<12I", raw, 20))
        indirect, dindirect = struct.unpack_from("<II", raw, 68)
        return dict(mode=mode, nlink=nlink, size=size, blocks=blocks, atime=atime,
                    mtime=mtime, direct=direct, indirect=indirect, dindirect=dindirect)

    def wr_inode(self, ino, n):
        blk, off = self.ino_pos(ino)
        raw = self.read_block(blk)
        struct.pack_into("<HHIIII", raw, off, n["mode"], n["nlink"], n["size"], n["blocks"],
                         n["atime"], n["mtime"])
        struct.pack_into("<12I", raw, off + 20, *n["direct"])
        struct.pack_into("<II", raw, off + 68, n["indirect"], n["dindirect"])
        for i in range(76, INODE_SIZE):          # reserved / padding stays zero
            raw[off + i] = 0
        self.write_block(blk, raw)

    def inode_type(self, ino):
        return self.rd_inode(ino)["mode"]

    # --- file data ----------------------------------------------------
    def map_block(self, n, lbn, alloc):
        if lbn < DIRECT:
            if n["direct"][lbn] == 0 and alloc:
                b = self.alloc_block(n["direct"][lbn - 1] + 1 if lbn else self.sb["first_data"])
                n["direct"][lbn] = b
                n["blocks"] += 1
            return n["direct"][lbn]
        idx = lbn - DIRECT
        if idx < PTRS:
            if n["indirect"] == 0:
                if not alloc:
                    return 0
                b = self.alloc_block(n["direct"][DIRECT - 1] + 1)
                n["indirect"] = b
                n["blocks"] += 1
            ptr = self.read_block(n["indirect"])
            if ptr[idx * 4] == 0 and alloc:
                b = self.alloc_block(n["indirect"] + 1)
                struct.pack_into("<I", ptr, idx * 4, b)
                self.write_block(n["indirect"], ptr)
                n["blocks"] += 1
            return struct.unpack_from("<I", ptr, idx * 4)[0]
        idx -= PTRS
        if n["dindirect"] == 0:
            if not alloc:
                return 0
            b = self.alloc_block(n["indirect"] + 1)
            n["dindirect"] = b
            n["blocks"] += 1
        top = self.read_block(n["dindirect"])
        hi, lo = idx // PTRS, idx % PTRS
        if hi >= PTRS:
            return 0
        mid_blk = struct.unpack_from("<I", top, hi * 4)[0]
        if mid_blk == 0:
            if not alloc:
                return 0
            mid_blk = self.alloc_block(n["dindirect"] + 1)
            struct.pack_into("<I", top, hi * 4, mid_blk)
            self.write_block(n["dindirect"], top)
            n["blocks"] += 1
        mid = self.read_block(mid_blk)
        b = struct.unpack_from("<I", mid, lo * 4)[0]
        if b == 0 and alloc:
            b = self.alloc_block(mid_blk + 1)
            struct.pack_into("<I", mid, lo * 4, b)
            self.write_block(mid_blk, mid)
            n["blocks"] += 1
        return b

    def read_data(self, ino, off, length):
        n = self.rd_inode(ino)
        out = bytearray()
        pos = 0
        while pos < length:
            lbn = (off + pos) // BS
            bo = (off + pos) % BS
            chunk = min(BS - bo, length - pos)
            b = self.map_block(n, lbn, False)
            if b == 0:
                out.extend(b"\x00" * chunk)
            else:
                blk = self.read_block(b)
                if bo + chunk <= BS:
                    out.extend(blk[bo:bo + chunk])
                else:
                    out.extend(blk[bo:])
                    out.extend(blk[:(bo + chunk) - BS])
            pos += chunk
        return bytes(out)

    def write_data(self, ino, off, data):
        n = self.rd_inode(ino)
        pos = 0
        while pos < len(data):
            lbn = (off + pos) // BS
            bo = (off + pos) % BS
            chunk = min(BS - bo, len(data) - pos)
            b = self.map_block(n, lbn, True)
            blk = self.read_block(b)
            blk[bo:bo + chunk] = data[pos:pos + chunk]
            self.write_block(b, blk)
            pos += chunk
        if off + len(data) > n["size"]:
            n["size"] = off + len(data)
        self.wr_inode(ino, n)

    def truncate(self, ino):
        n = self.rd_inode(ino)
        for i in range(DIRECT):
            if n["direct"][i]:
                self.free_block(n["direct"][i])
        if n["indirect"]:
            ptr = self.read_block(n["indirect"])
            for i in range(PTRS):
                b = struct.unpack_from("<I", ptr, i * 4)[0]
                if b:
                    self.free_block(b)
            self.free_block(n["indirect"])
        if n["dindirect"]:
            top = self.read_block(n["dindirect"])
            for i in range(PTRS):
                mid_blk = struct.unpack_from("<I", top, i * 4)[0]
                if not mid_blk:
                    continue
                mid = self.read_block(mid_blk)
                for k in range(PTRS):
                    b = struct.unpack_from("<I", mid, k * 4)[0]
                    if b:
                        self.free_block(b)
                self.free_block(mid_blk)
            self.free_block(n["dindirect"])
        n.update(direct=[0] * DIRECT, indirect=0, dindirect=0, size=0, blocks=0, mtime=0)
        self.wr_inode(ino, n)

    # --- directories --------------------------------------------------
    def read_dirents(self, dirino):
        din = self.rd_inode(dirino)
        if din["mode"] != MODE_DIR:
            raise EfsError("not a directory (inode %d)" % dirino)
        out = []
        for off in range(0, din["size"] - DIRENT + 1, DIRENT):
            raw = self.read_data(dirino, off, DIRENT)
            ino, dtype, nlen = struct.unpack_from("<IBB", raw, 0)
            if ino == 0:
                continue
            name = bytes(raw[8:8 + nlen]).decode("utf-8", "replace")
            out.append((off, ino, dtype, name))
        return out

    def lookup(self, dirino, name):
        for _, ino, dtype, dname in self.read_dirents(dirino):
            if dname == name:
                return ino, dtype
        return None

    def add_dirent(self, dirino, name, ino, dtype):
        if not name or len(name) > NAME_MAX:
            raise EfsError("bad name length: %r" % name)
        din = self.rd_inode(dirino)
        slot = None
        for off in range(0, din["size"] - DIRENT + 1, DIRENT):
            raw = self.read_data(dirino, off, DIRENT)
            if struct.unpack_from("<I", raw, 0)[0] == 0:
                slot = off
                break
        if slot is None:
            slot = din["size"]
        raw = bytearray(DIRENT)
        struct.pack_into("<IBB", raw, 0, ino, dtype, len(name))
        raw[8:8 + len(name)] = name.encode("utf-8")
        self.write_data(dirino, slot, bytes(raw))

    def remove_dirent(self, dirino, name):
        for off, ino, dtype, dname in self.read_dirents(dirino):
            if dname == name:
                self.write_data(dirino, off, b"\x00" * DIRENT)
                return ino, dtype
        raise EfsError("no such entry: %s" % name)

    def walk(self, path, create_last=False, want_parent=False):
        parts = [p for p in path.split("/") if p not in ("", ".")]
        cur = self.root_inode()
        if want_parent and parts:
            parts = parts[:-1]
        for i, comp in enumerate(parts):
            if comp == "..":
                hit = self.lookup(cur, "..")
                if not hit:
                    raise EfsError("directory has no '..'")
                cur = hit[0]
                continue
            hit = self.lookup(cur, comp)
            if hit is None:
                raise EfsError("no such file or directory: /%s" % "/".join(parts[:i + 1]))
            cur = hit[0]
        return cur

    def parent_of(self, path):
        parts = [p for p in path.split("/") if p not in ("", ".")]
        if not parts:
            raise EfsError("cannot operate on root")
        name = parts[-1]
        dirino = self.walk("/".join(parts[:-1]) or "/")
        return dirino, name

    # --- high level ---------------------------------------------------
    def ls(self, path="/"):
        ino = self.walk(path)
        if self.inode_type(ino) == MODE_FILE:
            n = self.rd_inode(ino)
            print("/%-24s f  %8d bytes  inode %d" % (path.lstrip("/") or ".", n["size"], ino))
            return
        print("inode    type  size       name")
        for _, child, dtype, name in self.read_dirents(ino):
            n = self.rd_inode(child)
            t = "d" if dtype == MODE_DIR else "f"
            print("%-8d %s     %-9d  %s" % (child, t, n["size"], name))

    def put(self, local, path):
        data = open(local, "rb").read()
        dirino, name = self.parent_of(path)
        hit = self.lookup(dirino, name)
        if hit:
            ino, dtype = hit
            if dtype == MODE_DIR:
                raise EfsError("%s is a directory" % path)
            self.truncate(ino)
        else:
            ino = self.alloc_inode(MODE_FILE)
            self.add_dirent(dirino, name, ino, MODE_FILE)
        self.write_data(ino, 0, data)
        print("put %s -> %s (%d bytes, inode %d)" % (local, path, len(data), ino))

    def get(self, path, local):
        ino = self.walk(path)
        if self.inode_type(ino) != MODE_FILE:
            raise EfsError("%s is a directory" % path)
        n = self.rd_inode(ino)
        data = self.read_data(ino, 0, n["size"])
        open(local, "wb").write(data)
        print("get %s -> %s (%d bytes)" % (path, local, len(data)))

    def mkdir(self, path):
        dirino, name = self.parent_of(path)
        if self.lookup(dirino, name):
            raise EfsError("already exists: %s" % path)
        ino = self.alloc_inode(MODE_DIR)
        self.add_dirent(dirino, name, ino, MODE_DIR)
        self.add_dirent(ino, ".", ino, MODE_DIR)
        self.add_dirent(ino, "..", dirino, MODE_DIR)
        print("mkdir %s (inode %d)" % (path, ino))

    def rm(self, path):
        dirino, name = self.parent_of(path)
        hit = self.lookup(dirino, name)
        if not hit:
            raise EfsError("no such entry: %s" % path)
        ino, dtype = hit
        if dtype == MODE_DIR:
            raise EfsError("is a directory (kernel also refuses this): %s" % path)
        self.remove_dirent(dirino, name)
        n = self.rd_inode(ino)
        if n["nlink"] > 0:
            n["nlink"] -= 1
        if n["nlink"] == 0:
            self.truncate(ino)
            n = self.rd_inode(ino)
            n["mode"] = MODE_FREE
            self.wr_inode(ino, n)
            self.free_inode(ino)
        print("rm %s (inode %d)" % (path, ino))

    # --- superblock ---------------------------------------------------
    def super_bytes(self):
        s = self.sb
        raw = bytearray(BS)
        struct.pack_into("<15I", raw, 0, s["magic"], s["version"], s["block_size"], s["total_blocks"],
                         s["inode_count"], s["inode_size"], s["inode_table"], s["inode_bitmap"],
                         s["block_bitmap"], s["first_data"], s["root_inode"], s["free_blocks"],
                         s["free_inodes"], s["mount_count"], s["dirty"])
        struct.pack_into("<Q", raw, 64, s["last_mount_tick"])
        return raw

    def save(self):
        raw = self.super_bytes()
        struct.pack_into("<I", raw, 72, sum(struct.unpack_from("<15I", raw, 0)) & 0xFFFFFFFF)
        self.write_block(0, raw)
        self.write_block(self.sb["inode_bitmap"], self.ibitmap)
        self.write_block(self.sb["block_bitmap"], self.bbitmap)
        self.f.flush()
        os.fsync(self.f.fileno())


def cmd_format(img, size_mb=64):
    total = size_mb * 1024 * 1024 // BS
    icount = 2048
    first_data = 3 + icount * INODE_SIZE // BS
    with open(img, "wb") as f:
        f.truncate(size_mb * 1024 * 1024)
    im = Image.__new__(Image)
    im.path = img
    im.f = open(img, "r+b")
    im.sb = dict(magic=MAGIC, version=VERSION, block_size=BS, total_blocks=total, inode_count=icount,
                 inode_size=INODE_SIZE, inode_table=3, inode_bitmap=1, block_bitmap=2,
                 first_data=first_data, root_inode=1, free_blocks=total - first_data,
                 free_inodes=icount - 2, mount_count=1, dirty=0, last_mount_tick=0, checksum=0)
    im.ibitmap = bytearray(BS)
    im.bbitmap = bytearray(BS)
    for blk in range(3, first_data):
        im.zmem(blk)
    root_blk = im.alloc_block(first_data)
    im.setbit(im.ibitmap, 1, 1)
    im.wr_inode(1, dict(mode=MODE_DIR, nlink=1, size=0, blocks=1, atime=0, mtime=0,
                        direct=[root_blk] + [0] * (DIRECT - 1), indirect=0, dindirect=0))
    im.add_dirent(1, ".", 1, MODE_DIR)
    im.add_dirent(1, "..", 1, MODE_DIR)
    im.save()
    print("formatted %s: %d blocks, inode 1..%d, first data block %d" % (img, total, icount - 1, first_data))


def main(argv):
    if len(argv) < 3:
        print(__doc__.strip())
        return 2
    op, img = argv[1], argv[2]
    if op == "format":
        cmd_format(img, int(argv[3]) if len(argv) > 3 else 64)
        return 0

    im = Image(img, writable=op in ("put", "mkdir", "rm"))
    try:
        if op == "info":
            s = im.sb
            print("magic %08x  version %d  block %d B" % (s["magic"], s["version"], s["block_size"]))
            print("blocks total %d  free %d  first data %d" % (s["total_blocks"], s["free_blocks"], s["first_data"]))
            print("inodes total %d  free %d  table block %d" % (s["inode_count"], s["free_inodes"], s["inode_table"]))
            print("mounts %d  dirty %d" % (s["mount_count"], s["dirty"]))
        elif op == "ls":
            im.ls(argv[3] if len(argv) > 3 else "/")
        elif op == "put":
            im.put(argv[3], argv[4])
        elif op == "get":
            im.get(argv[3], argv[4])
        elif op == "mkdir":
            im.mkdir(argv[3])
        elif op == "rm":
            im.rm(argv[3])
        else:
            print("unknown command: %s" % op)
            return 2
    finally:
        if op in ("put", "mkdir", "rm"):
            im.sb["dirty"] = 0
            im.save()
        im.close()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
