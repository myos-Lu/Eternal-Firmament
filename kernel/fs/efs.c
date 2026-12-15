#include "efs.h"
#include "ata.h"
#include "sched.h"

#define BC_SLOTS 8
#define EFS_INODES_PER_BLOCK (EFS_BLOCK_SIZE / EFS_INODE_SIZE)
#define EFS_DIR_PER_BLOCK    (EFS_BLOCK_SIZE / sizeof(struct efs_dirent))
#define EFS_PTRS_PER_BLOCK   (EFS_BLOCK_SIZE / sizeof(uint32_t))
#define EFS_DIRECT           12
#define EFS_IND_NUM          1024

#define E_NOSPC   (-4)
#define E_NOENT   (-2)
#define E_EXIST   (-3)
#define E_RO      (-5)
#define E_INVAL   (-6)
#define E_IO      (-1)

struct bc_slot {
    uint32_t blk;
    uint8_t  used;
    uint8_t  dirty;
    uint64_t stamp;
    uint8_t  data[EFS_BLOCK_SIZE];
};

static struct bc_slot bc[BC_SLOTS];
static uint64_t bc_clock;
static struct efs_super g_sb;
static int g_mounted;

void efs_stats(struct efs_volume_stat *out) {
    if (!out) return;
    out->mounted = g_mounted;
    out->total_blocks = g_sb.total_blocks;
    out->free_blocks = g_sb.free_blocks;
    out->block_size = g_sb.block_size;
    out->inodes = g_sb.inode_count;
    out->free_inodes = g_sb.free_inodes;
    out->mount_count = g_sb.mount_count;
    out->dirty = g_sb.dirty;
}
static int g_ro;

static uint32_t g_used_map[EFS_BLOCK_SIZE / 4];

static uint8_t g_ibit[EFS_BLOCK_SIZE];
static uint8_t g_bbit[EFS_BLOCK_SIZE];
static int g_ibit_dirty;
static int g_bbit_dirty;

static uint8_t *bit_buf(uint32_t blk) {
    if (blk == g_sb.inode_bitmap) return g_ibit;
    if (blk == g_sb.block_bitmap) return g_bbit;
    return NULL;
}

static unsigned long irq_save(void) {
    unsigned long flags;
    __asm__ volatile ("pushfq; popq %0; cli" : "=r"(flags) :: "memory");
    return flags;
}

static void irq_restore(unsigned long flags) {
    if (flags & 0x200) __asm__ volatile ("sti" :: : "memory");
}

static uint32_t sb_checksum(const struct efs_super *s) {
    const uint32_t *p = (const uint32_t *)s;
    uint32_t sum = 0;
    for (int i = 0; i < 15; i++) sum += p[i];
    return sum;
}

static void bc_mark_dirty(uint32_t blk) {
    for (int i = 0; i < BC_SLOTS; i++)
        if (bc[i].used && bc[i].blk == blk) {
            if (ata_write_block(blk, bc[i].data) != 0) bc[i].dirty = 1;
            else bc[i].dirty = 0;
            return;
        }
}

static uint8_t *bc_get(uint32_t blk) {
    for (int i = 0; i < BC_SLOTS; i++) {
        if (bc[i].used && bc[i].blk == blk) {
            bc[i].stamp = ++bc_clock;
            return bc[i].data;
        }
    }

    int victim = -1;
    uint64_t oldest = ~0ULL;
    for (int i = 0; i < BC_SLOTS; i++) {
        if (!bc[i].used) { victim = i; break; }
        if (bc[i].stamp < oldest) { oldest = bc[i].stamp; victim = i; }
    }

    if (bc[victim].used && bc[victim].dirty) {
        if (ata_write_block(bc[victim].blk, bc[victim].data) != 0) return NULL;
        bc[victim].dirty = 0;
    }

    if (ata_read_block(blk, bc[victim].data) != 0) {
        bc[victim].used = 0;
        return NULL;
    }
    bc[victim].blk = blk;
    bc[victim].used = 1;
    bc[victim].dirty = 0;
    bc[victim].stamp = ++bc_clock;
    return bc[victim].data;
}

static void bc_zero(uint32_t blk) {
    uint8_t *p = bc_get(blk);
    if (!p) return;
    for (int i = 0; i < EFS_BLOCK_SIZE; i++) p[i] = 0;
    bc_mark_dirty(blk);
}

static int flush_all(void) {
    int ok = 1;
    if (g_ibit_dirty) {
        if (ata_write_block(g_sb.inode_bitmap, g_ibit) != 0) ok = 0;
        else g_ibit_dirty = 0;
    }
    if (g_bbit_dirty) {
        if (ata_write_block(g_sb.block_bitmap, g_bbit) != 0) ok = 0;
        else g_bbit_dirty = 0;
    }
    for (int i = 0; i < BC_SLOTS; i++) {
        if (bc[i].used && bc[i].dirty) {
            if (ata_write_block(bc[i].blk, bc[i].data) != 0) ok = 0;
            bc[i].dirty = 0;
        }
    }
    if (ata_flush() != 0) ok = 0;
    return ok ? 0 : E_IO;
}

static void sb_store(void) {
    uint8_t *p = bc_get(0);
    if (!p) return;
    g_sb.checksum = sb_checksum(&g_sb);
    for (int i = 0; i < (int)sizeof(struct efs_super); i++) p[i] = ((uint8_t *)&g_sb)[i];
    bc_mark_dirty(0);
}

static int bit_test(uint32_t blk, uint32_t bit) {
    uint8_t *p = bit_buf(blk);
    if (!p) p = bc_get(blk);
    if (!p) return 1;
    return (p[bit / 8] >> (bit % 8)) & 1;
}

static int bit_set(uint32_t blk, uint32_t bit, int val) {
    uint8_t *p = bit_buf(blk);
    if (!p) p = bc_get(blk);
    if (!p) return E_IO;
    if (val) p[bit / 8] |= (uint8_t)(1 << (bit % 8));
    else p[bit / 8] &= (uint8_t)~(1 << (bit % 8));
    if (p == g_ibit) g_ibit_dirty = 1;
    else if (p == g_bbit) g_bbit_dirty = 1;
    else bc_mark_dirty(blk);
    return 0;
}

static uint32_t alloc_block(uint32_t near) {
    uint32_t total = g_sb.total_blocks;
    uint32_t start = near >= g_sb.first_data && near < total ? near : g_sb.first_data;

    for (uint32_t pass = 0; pass < 2; pass++) {
        uint32_t begin = pass == 0 ? start : g_sb.first_data;
        uint32_t end = pass == 0 ? total : start;
        for (uint32_t b = begin; b < end; b++) {
            if (bit_test(g_sb.block_bitmap, b)) continue;
            if (bit_set(g_sb.block_bitmap, b, 1) != 0) return 0;
            bc_zero(b);
            g_sb.free_blocks--;
            sb_store();
            return b;
        }
    }
    return 0;
}

static int free_block(uint32_t b) {
    if (b < g_sb.first_data || b >= g_sb.total_blocks) return E_INVAL;
    if (!bit_test(g_sb.block_bitmap, b)) return 0;
    bit_set(g_sb.block_bitmap, b, 0);
    g_sb.free_blocks++;
    sb_store();
    return 0;
}

static uint32_t alloc_inode(uint8_t mode) {
    for (uint32_t i = EFS_ROOT_INO + 1; i < g_sb.inode_count; i++) {
        if (bit_test(g_sb.inode_bitmap, i)) continue;
        bit_set(g_sb.inode_bitmap, i, 1);
        g_sb.free_inodes--;
        sb_store();
        struct efs_inode in;
        for (int k = 0; k < (int)sizeof(in); k++) ((uint8_t *)&in)[k] = 0;
        in.mode = mode;
        in.nlink = 1;
        in.atime = in.mtime = (uint32_t)sched_ticks();
        efs_ino_write(i, &in);
        return i;
    }
    return 0;
}

static int free_inode(uint32_t ino) {
    if (ino < EFS_ROOT_INO || ino >= g_sb.inode_count) return E_INVAL;
    bit_set(g_sb.inode_bitmap, ino, 0);
    g_sb.free_inodes++;
    sb_store();
    return 0;
}

static uint32_t inode_block(uint32_t ino) {
    return g_sb.inode_table + (uint32_t)((ino * EFS_INODE_SIZE) / EFS_BLOCK_SIZE);
}

static uint32_t inode_off(uint32_t ino) {
    return (uint32_t)((ino * EFS_INODE_SIZE) % EFS_BLOCK_SIZE);
}

int efs_ino_read(uint32_t ino, struct efs_inode *out) {
    if (ino == 0 || ino >= g_sb.inode_count) return E_INVAL;
    uint8_t *p = bc_get(inode_block(ino));
    if (!p) return E_IO;
    uint8_t *src = p + inode_off(ino);
    for (int i = 0; i < (int)sizeof(struct efs_inode); i++) ((uint8_t *)out)[i] = src[i];
    return 0;
}

int efs_ino_write(uint32_t ino, const struct efs_inode *in) {
    if (ino == 0 || ino >= g_sb.inode_count) return E_INVAL;
    uint32_t blk = inode_block(ino);
    uint8_t *p = bc_get(blk);
    if (!p) return E_IO;
    uint8_t *dst = p + inode_off(ino);
    for (int i = 0; i < (int)sizeof(struct efs_inode); i++) dst[i] = ((const uint8_t *)in)[i];
    bc_mark_dirty(blk);
    return 0;
}

static uint32_t map_block(struct efs_inode *in, uint32_t lbn, int alloc) {
    if (lbn < EFS_DIRECT) {
        if (in->direct[lbn] == 0 && alloc) {
            uint32_t b = alloc_block((in->direct[lbn > 0 ? lbn - 1 : 0] + 1));
            if (!b) return 0;
            in->direct[lbn] = b;
            in->blocks++;
        }
        return in->direct[lbn];
    }

    uint32_t idx = lbn - EFS_DIRECT;

    if (idx < EFS_IND_NUM) {
        if (in->indirect == 0) {
            if (!alloc) return 0;
            uint32_t b = alloc_block(in->direct[EFS_DIRECT - 1] + 1);
            if (!b) return 0;
            in->indirect = b;
            in->blocks++;
        }
        uint8_t *p = bc_get(in->indirect);
        if (!p) return 0;
        uint32_t *ptr = (uint32_t *)p;
        if (ptr[idx] == 0 && alloc) {
            uint32_t b = alloc_block(in->indirect + 1);
            if (!b) return 0;
            ptr[idx] = b;
            in->blocks++;
            bc_mark_dirty(in->indirect);
        }
        return ptr[idx];
    }

    idx -= EFS_IND_NUM;
    if (in->dindirect == 0) {
        if (!alloc) return 0;
        uint32_t b = alloc_block(in->indirect + 1);
        if (!b) return 0;
        in->dindirect = b;
        in->blocks++;
    }

    uint8_t *p = bc_get(in->dindirect);
    if (!p) return 0;
    uint32_t *top = (uint32_t *)p;
    uint32_t hi = idx / EFS_PTRS_PER_BLOCK;
    uint32_t lo = idx % EFS_PTRS_PER_BLOCK;
    if (hi >= EFS_PTRS_PER_BLOCK) return 0;

    if (top[hi] == 0) {
        if (!alloc) return 0;
        uint32_t b = alloc_block(in->dindirect + 1);
        if (!b) return 0;
        top[hi] = b;
        in->blocks++;
        bc_mark_dirty(in->dindirect);
    }

    uint8_t *q = bc_get(top[hi]);
    if (!q) return 0;
    uint32_t *mid = (uint32_t *)q;
    if (mid[lo] == 0 && alloc) {
        uint32_t b = alloc_block(top[hi] + 1);
        if (!b) return 0;
        mid[lo] = b;
        in->blocks++;
        bc_mark_dirty(top[hi]);
    }
    return mid[lo];
}

static void inode_wipe(struct efs_inode *in) {
    for (int i = 0; i < EFS_DIRECT; i++) {
        if (in->direct[i]) { free_block(in->direct[i]); in->direct[i] = 0; }
    }
    if (in->indirect) {
        uint8_t *p = bc_get(in->indirect);
        if (p) {
            uint32_t *ptr = (uint32_t *)p;
            for (int i = 0; i < EFS_IND_NUM; i++) if (ptr[i]) free_block(ptr[i]);
        }
        free_block(in->indirect);
        in->indirect = 0;
    }
    if (in->dindirect) {
        uint8_t *p = bc_get(in->dindirect);
        if (p) {
            uint32_t *top = (uint32_t *)p;
            for (int i = 0; i < EFS_PTRS_PER_BLOCK; i++) {
                if (!top[i]) continue;
                uint8_t *q = bc_get(top[i]);
                if (q) {
                    uint32_t *mid = (uint32_t *)q;
                    for (int k = 0; k < EFS_PTRS_PER_BLOCK; k++) if (mid[k]) free_block(mid[k]);
                }
                free_block(top[i]);
            }
        }
        free_block(in->dindirect);
        in->dindirect = 0;
    }
    in->blocks = 0;
    in->size = 0;
}

static int read_raw(uint32_t ino, uint32_t off, void *buf, uint32_t len, uint32_t *done) {
    struct efs_inode in;
    if (efs_ino_read(ino, &in) != 0) return E_IO;
    if (off >= in.size) { *done = 0; return 0; }
    if (off + len > in.size) len = in.size - off;

    uint32_t n = 0;
    uint8_t *out = (uint8_t *)buf;
    while (n < len) {
        uint32_t lbn = (off + n) / EFS_BLOCK_SIZE;
        uint32_t bo = (off + n) % EFS_BLOCK_SIZE;
        uint32_t chunk = EFS_BLOCK_SIZE - bo;
        if (chunk > len - n) chunk = len - n;

        uint32_t b = map_block(&in, lbn, 0);
        if (!b) {
            for (uint32_t i = 0; i < chunk; i++) out[n + i] = 0;
        } else {
            uint8_t *p = bc_get(b);
            if (!p) return E_IO;
            for (uint32_t i = 0; i < chunk; i++) out[n + i] = p[bo + i];
        }
        n += chunk;
    }
    *done = n;
    return 0;
}

static int write_raw(uint32_t ino, uint32_t off, const void *buf, uint32_t len) {
    struct efs_inode in;
    if (efs_ino_read(ino, &in) != 0) return E_IO;

    uint32_t n = 0;
    const uint8_t *src = (const uint8_t *)buf;
    while (n < len) {
        uint32_t lbn = (off + n) / EFS_BLOCK_SIZE;
        uint32_t bo = (off + n) % EFS_BLOCK_SIZE;
        uint32_t chunk = EFS_BLOCK_SIZE - bo;
        if (chunk > len - n) chunk = len - n;

        uint32_t b = map_block(&in, lbn, 1);
        if (!b) {
            efs_ino_write(ino, &in);
            return E_NOSPC;
        }
        uint8_t *p = bc_get(b);
        if (!p) return E_IO;
        for (uint32_t i = 0; i < chunk; i++) p[bo + i] = src[n + i];
        bc_mark_dirty(b);
        n += chunk;
    }

    if (off + len > in.size) in.size = off + len;
    in.mtime = (uint32_t)sched_ticks();
    return efs_ino_write(ino, &in);
}

static int dir_lookup_i(uint32_t dir, const char *name, uint32_t *out, uint8_t *type) {
    struct efs_inode din;
    if (efs_ino_read(dir, &din) != 0) return E_IO;
    if (din.mode != EFS_MODE_DIR) return E_INVAL;

    struct efs_dirent de;
    for (uint32_t off = 0; off + sizeof(de) <= din.size; off += sizeof(de)) {
        uint32_t n = 0;
        if (read_raw(dir, off, &de, sizeof(de), &n) != 0 || n != sizeof(de)) return E_IO;
        if (de.inode == 0) continue;
        int k = 0;
        while (k < EFS_NAME_MAX && k < (int)de.name_len && name[k] && de.name[k] == name[k]) k++;
        if (k == (int)de.name_len && name[k] == 0) {
            if (out) *out = de.inode;
            if (type) *type = de.type;
            return 0;
        }
    }
    return E_NOENT;
}

static int dir_add_i(uint32_t dir, const char *name, uint32_t ino, uint8_t type) {
    if (!name[0]) return E_INVAL;
    int nlen = 0;
    while (name[nlen]) nlen++;
    if (nlen > EFS_NAME_MAX) return E_INVAL;

    struct efs_inode din;
    if (efs_ino_read(dir, &din) != 0) return E_IO;

    struct efs_dirent de;
    uint32_t off = 0;
    int slot = 0;
    while (off + sizeof(de) <= din.size) {
        uint32_t n = 0;
        if (read_raw(dir, off, &de, sizeof(de), &n) != 0) return E_IO;
        if (de.inode == 0) { slot = 1; break; }
        off += sizeof(de);
    }
    if (!slot) off = din.size;

    for (int i = 0; i < (int)sizeof(de); i++) ((uint8_t *)&de)[i] = 0;
    de.inode = ino;
    de.type = type;
    de.name_len = (uint8_t)nlen;
    for (int i = 0; i < nlen; i++) de.name[i] = name[i];

    return write_raw(dir, off, &de, sizeof(de));
}

static int dir_remove_i(uint32_t dir, const char *name, uint32_t *found) {
    struct efs_inode din;
    if (efs_ino_read(dir, &din) != 0) return E_IO;

    struct efs_dirent de;
    for (uint32_t off = 0; off + sizeof(de) <= din.size; off += sizeof(de)) {
        uint32_t n = 0;
        if (read_raw(dir, off, &de, sizeof(de), &n) != 0) return E_IO;
        if (de.inode == 0) continue;
        int k = 0;
        while (k < EFS_NAME_MAX && k < (int)de.name_len && name[k] && de.name[k] == name[k]) k++;
        if (k == (int)de.name_len && name[k] == 0) {
            *found = de.inode;
            for (int i = 0; i < (int)sizeof(de); i++) ((uint8_t *)&de)[i] = 0;
            return write_raw(dir, off, &de, sizeof(de));
        }
    }
    return E_NOENT;
}

int efs_lookup(uint32_t dir, const char *name, uint32_t *out, uint8_t *type) {
    unsigned long f = irq_save();
    int r = dir_lookup_i(dir, name, out, type);
    irq_restore(f);
    return r;
}

int efs_create(uint32_t dir, const char *name, uint8_t type, uint32_t *out) {
    unsigned long f = irq_save();
    uint32_t exist = 0;
    int r = dir_lookup_i(dir, name, &exist, NULL);
    if (r == 0) { irq_restore(f); return E_EXIST; }
    if (r != E_NOENT) { irq_restore(f); return r; }

    uint32_t ino = alloc_inode(type);
    if (!ino) { irq_restore(f); return E_NOSPC; }

    r = dir_add_i(dir, name, ino, type);
    if (r != 0) { free_inode(ino); irq_restore(f); return r; }

    if (type == EFS_MODE_DIR) {
        r = dir_add_i(ino, ".", ino, EFS_MODE_DIR);
        if (r == 0) r = dir_add_i(ino, "..", dir, EFS_MODE_DIR);
    }

    if (out) *out = ino;
    irq_restore(f);
    return r;
}


int efs_rename(uint32_t sdir, const char *sname, uint32_t ddir, const char *dname) {
    unsigned long f = irq_save();
    uint32_t ino = 0;
    uint8_t type = 0;
    int r = dir_lookup_i(sdir, sname, &ino, &type);
    if (r != 0) { irq_restore(f); return r; }

    uint32_t ex = 0;
    if (dir_lookup_i(ddir, dname, &ex, NULL) == 0) { irq_restore(f); return E_EXIST; }

    r = dir_add_i(ddir, dname, ino, type);
    if (r != 0) { irq_restore(f); return r; }

    uint32_t got = 0;
    r = dir_remove_i(sdir, sname, &got);
    if (r != 0) { irq_restore(f); return r; }

    if (type == EFS_MODE_DIR && sdir != ddir) {
        dir_remove_i(ino, "..", &got);
        dir_add_i(ino, "..", ddir, EFS_MODE_DIR);
    }
    irq_restore(f);
    return 0;
}

int efs_rmdir(uint32_t dir, const char *name) {
    unsigned long f = irq_save();
    uint32_t ino = 0;
    uint8_t type = 0;
    int r = dir_lookup_i(dir, name, &ino, &type);
    if (r != 0) { irq_restore(f); return r; }
    if (type != EFS_MODE_DIR) { irq_restore(f); return E_INVAL; }

    struct efs_inode in;
    if (efs_ino_read(ino, &in) != 0) { irq_restore(f); return E_IO; }

    uint32_t off = 0;
    while (off < in.size) {
        struct efs_dirent de;
        uint32_t n = 0;
        if (read_raw(ino, off, &de, sizeof(de), &n) != 0 || n != sizeof(de)) {
            irq_restore(f);
            return E_IO;
        }
        if (de.inode != 0) {
            int dot1 = de.name_len == 1 && de.name[0] == '.';
            int dot2 = de.name_len == 2 && de.name[0] == '.' && de.name[1] == '.';
            if (!dot1 && !dot2) { irq_restore(f); return E_INVAL; }
        }
        off += sizeof(de);
    }

    uint32_t got = 0;
    r = dir_remove_i(dir, name, &got);
    if (r != 0) { irq_restore(f); return r; }

    inode_wipe(&in);
    efs_ino_write(ino, &in);
    free_inode(ino);
    irq_restore(f);
    return 0;
}

int efs_remove(uint32_t dir, const char *name) {
    unsigned long f = irq_save();
    uint32_t ino = 0;
    uint8_t type = 0;
    int r = dir_lookup_i(dir, name, &ino, &type);
    if (r != 0) { irq_restore(f); return r; }
    if (type == EFS_MODE_DIR) { irq_restore(f); return E_INVAL; }

    r = dir_remove_i(dir, name, &ino);
    if (r != 0) { irq_restore(f); return r; }

    struct efs_inode in;
    if (efs_ino_read(ino, &in) != 0) { irq_restore(f); return E_IO; }
    if (in.nlink > 0) in.nlink--;
    if (in.nlink == 0) {
        inode_wipe(&in);
        efs_ino_write(ino, &in);
        free_inode(ino);
    } else {
        efs_ino_write(ino, &in);
    }
    irq_restore(f);
    return 0;
}

int efs_read(uint32_t ino, uint32_t off, void *buf, uint32_t len, uint32_t *done) {
    unsigned long f = irq_save();
    int r = read_raw(ino, off, buf, len, done);
    irq_restore(f);
    return r;
}

int efs_write(uint32_t ino, uint32_t off, const void *buf, uint32_t len) {
    unsigned long f = irq_save();
    int r = write_raw(ino, off, buf, len);
    irq_restore(f);
    return r;
}

static int reclaim(void) {
    uint32_t total = g_sb.total_blocks;
    for (uint32_t i = 0; i < EFS_BLOCK_SIZE / 4; i++) g_used_map[i] = 0;

    struct efs_inode in;
    for (uint32_t ino = EFS_ROOT_INO; ino < g_sb.inode_count; ino++) {
        if (efs_ino_read(ino, &in) != 0) continue;
        if (in.mode == EFS_MODE_FREE) continue;
        for (int i = 0; i < EFS_DIRECT; i++)
            if (in.direct[i]) g_used_map[in.direct[i] / 32] |= (1u << (in.direct[i] % 32));
        if (in.indirect) {
            g_used_map[in.indirect / 32] |= (1u << (in.indirect % 32));
            uint8_t *p = bc_get(in.indirect);
            if (p) {
                uint32_t *ptr = (uint32_t *)p;
                for (int i = 0; i < EFS_IND_NUM; i++)
                    if (ptr[i]) g_used_map[ptr[i] / 32] |= (1u << (ptr[i] % 32));
            }
        }
        if (in.dindirect) {
            g_used_map[in.dindirect / 32] |= (1u << (in.dindirect % 32));
            uint8_t *p = bc_get(in.dindirect);
            if (p) {
                uint32_t *top = (uint32_t *)p;
                for (int i = 0; i < EFS_PTRS_PER_BLOCK; i++) {
                    if (!top[i]) continue;
                    g_used_map[top[i] / 32] |= (1u << (top[i] % 32));
                    uint8_t *q = bc_get(top[i]);
                    if (q) {
                        uint32_t *mid = (uint32_t *)q;
                        for (int k = 0; k < EFS_PTRS_PER_BLOCK; k++)
                            if (mid[k]) g_used_map[mid[k] / 32] |= (1u << (mid[k] % 32));
                    }
                }
            }
        }
    }

    uint32_t freed = 0;
    for (uint32_t b = g_sb.first_data; b < total; b++) {
        if (!bit_test(g_sb.block_bitmap, b)) continue;
        if (g_used_map[b / 32] & (1u << (b % 32))) continue;
        bit_set(g_sb.block_bitmap, b, 0);
        g_sb.free_blocks++;
        freed++;
    }
    if (freed) sb_store();
    return (int)freed;
}

int efs_format(void) {
    serial_write("EF-FS: formatting data disk\r\n");

    for (int i = 0; i < BC_SLOTS; i++) { bc[i].used = 0; bc[i].dirty = 0; }

    g_sb.magic = EFS_MAGIC;
    g_sb.version = EFS_VERSION;
    g_sb.block_size = EFS_BLOCK_SIZE;
    g_sb.total_blocks = 64 * 1024 * 1024 / EFS_BLOCK_SIZE;
    g_sb.inode_count = 2048;
    g_sb.inode_size = EFS_INODE_SIZE;
    g_sb.inode_bitmap = 1;
    g_sb.block_bitmap = 2;
    g_sb.inode_table = 3;
    g_sb.first_data = 3 + (g_sb.inode_count * EFS_INODE_SIZE) / EFS_BLOCK_SIZE;
    g_sb.root_inode = EFS_ROOT_INO;
    g_sb.free_blocks = g_sb.total_blocks - g_sb.first_data;
    g_sb.free_inodes = g_sb.inode_count - 2;
    g_sb.mount_count = 0;
    g_sb.dirty = 0;
    g_sb.last_mount_tick = 0;

    uint8_t *p = bc_get(0);
    if (!p) return E_IO;
    for (int i = 0; i < EFS_BLOCK_SIZE; i++) p[i] = 0;

    for (int i = 0; i < EFS_BLOCK_SIZE; i++) { g_ibit[i] = 0; g_bbit[i] = 0; }
    g_ibit_dirty = 1;
    g_bbit_dirty = 1;

    for (uint32_t b = g_sb.inode_table; b < g_sb.first_data; b++) bc_zero(b);

    uint32_t root_block = alloc_block(g_sb.first_data);
    if (!root_block) return E_NOSPC;

    bit_set(g_sb.inode_bitmap, EFS_ROOT_INO, 1);

    struct efs_inode root;
    for (int i = 0; i < (int)sizeof(root); i++) ((uint8_t *)&root)[i] = 0;
    root.mode = EFS_MODE_DIR;
    root.nlink = 1;
    root.size = 0;
    root.direct[0] = root_block;
    root.blocks = 1;
    efs_ino_write(EFS_ROOT_INO, &root);

    struct efs_dirent de;
    for (int i = 0; i < (int)sizeof(de); i++) ((uint8_t *)&de)[i] = 0;
    de.inode = EFS_ROOT_INO;
    de.type = EFS_MODE_DIR;
    de.name_len = 1;
    de.name[0] = '.';
    write_raw(EFS_ROOT_INO, 0, &de, sizeof(de));

    for (int i = 0; i < (int)sizeof(de); i++) ((uint8_t *)&de)[i] = 0;
    de.inode = EFS_ROOT_INO;
    de.type = EFS_MODE_DIR;
    de.name_len = 2;
    de.name[0] = '.';
    de.name[1] = '.';
    write_raw(EFS_ROOT_INO, sizeof(de), &de, sizeof(de));

    g_sb.mount_count = 1;
    g_sb.dirty = 1;
    sb_store();

    g_mounted = 1;
    g_ro = 0;
    int fr = flush_all();
    return fr;
}

int efs_init(void) {
    unsigned long f = irq_save();

    if (ata_init() != 0) {
        if (ata_ram_enable(64 * 1024 * 1024 / ATA_BLOCK_SIZE) == 0) {
            serial_write("EF-FS: live mode, RAM disk mounted\r\n");
            irq_restore(f);
            return efs_format();
        }
        serial_write("EF-FS: no ATA disk found\r\n");
        irq_restore(f);
        return E_IO;
    }

    for (int i = 0; i < BC_SLOTS; i++) { bc[i].used = 0; bc[i].dirty = 0; }

    int chosen = -1;
    int fallback = -1;
    int n = ata_count();

    for (int i = 0; i < n; i++) {
        ata_select(i);
        if (ata_read_block(0, bc[0].data) != 0) continue;
        struct efs_super *probe = (struct efs_super *)bc[0].data;
        if (probe->magic == EFS_MAGIC && probe->checksum == sb_checksum(probe) &&
            probe->block_size == EFS_BLOCK_SIZE && probe->total_blocks != 0) {
            chosen = i;
            break;
        }
        if (i > 0 && fallback < 0) fallback = i;
    }

    if (chosen < 0) {
        if (fallback >= 1) {
            ata_select(fallback);
            serial_write("EF-FS: no valid superblock, formatting disk ");
            serial_print_hex((uint64_t)fallback);
            serial_write("\r\n");
            irq_restore(f);
            if (efs_format() == 0) return 0;
            f = irq_save();
            serial_write("EF-FS: disk not writable, live mode fallback\r\n");
        }
        if (ata_ram_enable(64 * 1024 * 1024 / ATA_BLOCK_SIZE) == 0) {
            serial_write("EF-FS: live mode, RAM disk mounted\r\n");
            irq_restore(f);
            return efs_format();
        }
        serial_write("EF-FS: no data disk, mounting aborted\r\n");
        irq_restore(f);
        return E_IO;
    }

    ata_select(chosen);
    serial_write("EF-FS: data disk index ");
    serial_print_hex((uint64_t)chosen);
    serial_write("\r\n");

    bc[0].blk = 0;
    bc[0].used = 1;
    bc[0].dirty = 0;
    bc[0].stamp = ++bc_clock;

    struct efs_super *s = (struct efs_super *)bc[0].data;

    for (int i = 0; i < (int)sizeof(g_sb); i++) ((uint8_t *)&g_sb)[i] = ((uint8_t *)s)[i];

    if (ata_read_block(g_sb.inode_bitmap, g_ibit) != 0 ||
        ata_read_block(g_sb.block_bitmap, g_bbit) != 0) {
        serial_write("EF-FS: bitmap read failed\r\n");
        irq_restore(f);
        return E_IO;
    }
    g_ibit_dirty = 0;
    g_bbit_dirty = 0;

    serial_write("EF-FS: mounted, blocks ");
    serial_print_hex(g_sb.total_blocks);
    serial_write(", inodes ");
    serial_print_hex(g_sb.inode_count);
    serial_write(", free blocks ");
    serial_print_hex(g_sb.free_blocks);
    serial_write("\r\n");

    if (g_sb.dirty) {
        serial_write("EF-FS: dirty flag set, reclaiming orphan blocks\r\n");
        int freed = reclaim();
        serial_write("EF-FS: reclaimed ");
        serial_print_hex((uint64_t)freed);
        serial_write(" blocks\r\n");
    }

    g_sb.dirty = 1;
    g_sb.mount_count++;
    g_sb.last_mount_tick = sched_ticks();
    sb_store();

    g_mounted = 1;
    g_ro = 0;

    int r = flush_all();
    irq_restore(f);
    return r;
}

int efs_sync(void) {
    unsigned long f = irq_save();
    g_sb.dirty = 0;
    sb_store();
    int r = flush_all();
    irq_restore(f);
    return r;
}

int efs_fsinfo(struct efs_fsinfo *out) {
    out->total_blocks = g_sb.total_blocks;
    out->free_blocks = g_sb.free_blocks;
    out->inode_count = g_sb.inode_count;
    out->free_inodes = g_sb.free_inodes;
    return 0;
}

int efs_checked_ro(void) {
    return g_ro;
}

uint32_t efs_root_ino(void) {
    return EFS_ROOT_INO;
}
