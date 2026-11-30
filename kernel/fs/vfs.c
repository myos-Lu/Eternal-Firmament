#include "vfs.h"
#include "efs.h"

struct vfs_ctx {
    task_t  *owner;
    uint32_t cwd;
    char     path[128];
};

struct vfs_file {
    task_t  *owner;
    uint32_t ino;
    uint32_t off;
    uint8_t  flags;
    uint8_t  is_dir;
    uint8_t  used;
};

static struct vfs_ctx ctxs[VFS_MAX_TASK];
static struct vfs_file files[16];

static struct vfs_ctx *ctx_of(task_t *t) {
    for (int i = 0; i < VFS_MAX_TASK; i++) {
        if (ctxs[i].owner == t) return &ctxs[i];
    }
    for (int i = 0; i < VFS_MAX_TASK; i++) {
        if (!ctxs[i].owner) {
            ctxs[i].owner = t;
            ctxs[i].cwd = EFS_ROOT_INO;
            ctxs[i].path[0] = '/';
            ctxs[i].path[1] = 0;
            return &ctxs[i];
        }
    }
    return NULL;
}

static struct vfs_file *file_of(task_t *t, int fd) {
    if (fd < 3 || fd >= 16) return NULL;
    if (files[fd].used && files[fd].owner == t) return &files[fd];
    return NULL;
}

static int seg_len(const char *s) {
    int n = 0;
    while (s[n] && s[n] != '/') n++;
    return n;
}

static int walk(task_t *t, const char *path, uint32_t start_at_root, uint32_t *out, uint8_t *type) {
    uint32_t cur = path[0] == '/' ? EFS_ROOT_INO : (start_at_root ? EFS_ROOT_INO : ctx_of(t)->cwd);
    if (type) *type = EFS_MODE_DIR;

    int i = path[0] == '/' ? 1 : 0;
    int depth = 0;

    while (path[i]) {
        while (path[i] == '/') i++;
        int n = seg_len(path + i);
        if (n == 0) break;
        if (n > EFS_NAME_MAX) return -6;
        if (++depth > EFS_MAX_DEPTH) return -6;

        char name[EFS_NAME_MAX + 1];
        for (int k = 0; k < n; k++) name[k] = path[i + k];
        name[n] = 0;

        uint32_t next = 0;
        uint8_t t2 = 0;
        int r;
        if (name[0] == '.' && n == 1) {
            next = cur;
            t2 = EFS_MODE_DIR;
            r = 0;
        } else if (name[0] == '.' && name[1] == '.' && n == 2) {
            if (cur == EFS_ROOT_INO) { next = EFS_ROOT_INO; t2 = EFS_MODE_DIR; r = 0; }
            else r = efs_lookup(cur, "..", &next, &t2);
        } else {
            r = efs_lookup(cur, name, &next, &t2);
        }
        if (r != 0) return r;

        i += n;
        cur = next;
        if (type) *type = t2;
    }

    *out = cur;
    return 0;
}

static int split_last(task_t *t, const char *path, uint32_t *parent, char *leaf) {
    int len = 0;
    while (path[len]) len++;
    while (len > 1 && path[len - 1] == '/') len--;
    if (len == 0 || (len == 1 && path[0] == '/')) return -6;

    int cut = -1;
    for (int i = len - 1; i >= 0; i--) {
        if (path[i] == '/') { cut = i; break; }
    }

    int n = len - cut - 1;
    if (n <= 0 || n > EFS_NAME_MAX) return -6;
    for (int i = 0; i < n; i++) leaf[i] = path[cut + 1 + i];
    leaf[n] = 0;

    char dirpath[128];
    if (cut <= 0) {
        if (path[0] == '/') {
            dirpath[0] = '/';
            dirpath[1] = 0;
        } else {
            dirpath[0] = '.';
            dirpath[1] = 0;
        }
    } else {
        for (int i = 0; i < cut; i++) dirpath[i] = path[i];
        dirpath[cut] = 0;
    }
    return walk(t, dirpath, path[0] == '/', parent, NULL);
}

int vfs_init(void) {
    return efs_init();
}

int vfs_open(task_t *t, const char *path, int flags, int *fd) {
    uint32_t ino = 0;
    uint8_t type = 0;
    int r = walk(t, path, 0, &ino, &type);

    if (r != 0) {
        if (!(flags & VFS_O_CREATE)) return r;
        uint32_t parent = 0;
        char leaf[EFS_NAME_MAX + 2];
        r = split_last(t, path, &parent, leaf);
        if (r != 0) return r;
        r = efs_create(parent, leaf, EFS_MODE_FILE, &ino);
        if (r != 0) return r;
        type = EFS_MODE_FILE;
    }

    int slot = -1;
    for (int i = 3; i < 16; i++) {
        if (!files[i].used) { slot = i; break; }
    }
    if (slot < 0) return -4;

    if (flags & VFS_O_TRUNC) {
        struct efs_inode in;
        if (efs_ino_read(ino, &in) == 0) {
            in.size = 0;
            efs_ino_write(ino, &in);
        }
    }

    files[slot].owner = t;
    files[slot].ino = ino;
    files[slot].off = 0;
    files[slot].flags = (uint8_t)flags;
    files[slot].is_dir = (type == EFS_MODE_DIR);
    files[slot].used = 1;
    *fd = slot;
    return 0;
}

int vfs_close(task_t *t, int fd) {
    struct vfs_file *f = file_of(t, fd);
    if (!f) return -1;
    f->used = 0;
    f->owner = NULL;
    return 0;
}

int vfs_read(task_t *t, int fd, void *buf, uint32_t len, uint32_t *done) {
    struct vfs_file *f = file_of(t, fd);
    if (!f) return -1;
    if (f->is_dir) return -1;
    uint32_t n = 0;
    int r = efs_read(f->ino, f->off, buf, len, &n);
    if (r != 0) return r;
    f->off += n;
    *done = n;
    return 0;
}


int vfs_rename(task_t *t, const char *oldp, const char *newp) {
    uint32_t od = 0, nd = 0;
    char ol[EFS_NAME_MAX + 2], nl[EFS_NAME_MAX + 2];
    int r = split_last(t, oldp, &od, ol);
    if (r != 0) return r;
    r = split_last(t, newp, &nd, nl);
    if (r != 0) return r;
    return efs_rename(od, ol, nd, nl);
}

int vfs_rmdir(task_t *t, const char *path) {
    uint32_t dir = 0;
    char leaf[EFS_NAME_MAX + 2];
    int r = split_last(t, path, &dir, leaf);
    if (r != 0) return r;
    return efs_rmdir(dir, leaf);
}

int vfs_write(task_t *t, int fd, const void *buf, uint32_t len) {
    struct vfs_file *f = file_of(t, fd);
    if (!f) return -1;
    if (!(f->flags & VFS_O_WRITE)) return -5;
    int r = efs_write(f->ino, f->off, buf, len);
    if (r != 0) return r;
    f->off += len;
    return 0;
}

int vfs_lseek(task_t *t, int fd, long off, int whence) {
    struct vfs_file *f = file_of(t, fd);
    if (!f) return -1;
    struct efs_inode in;
    if (efs_ino_read(f->ino, &in) != 0) return -1;

    long base = 0;
    if (whence == 1) base = (long)f->off;
    else if (whence == 2) base = (long)in.size;

    long np = base + off;
    if (np < 0) np = 0;
    f->off = (uint32_t)np;
    return (int)f->off;
}

int vfs_readdir(task_t *t, int fd, struct efs_dirent *out, int max) {
    struct vfs_file *f = file_of(t, fd);
    if (!f || !f->is_dir) return -1;

    struct efs_inode in;
    if (efs_ino_read(f->ino, &in) != 0) return -1;

    int count = 0;
    while (count < max && f->off + sizeof(struct efs_dirent) <= in.size) {
        uint32_t n = 0;
        if (efs_read(f->ino, f->off, &out[count], sizeof(struct efs_dirent), &n) != 0) return -1;
        if (n != sizeof(struct efs_dirent)) break;
        f->off += sizeof(struct efs_dirent);
        if (out[count].inode != 0) count++;
    }
    return count;
}

int vfs_stat_path(task_t *t, const char *path, struct efs_stat *st) {
    uint32_t ino = 0;
    uint8_t type = 0;
    int r = walk(t, path, 0, &ino, &type);
    if (r != 0) return r;

    struct efs_inode in;
    if (efs_ino_read(ino, &in) != 0) return -1;

    st->inode = ino;
    st->size = in.size;
    st->blocks = in.blocks;
    st->mtime = in.mtime;
    st->type = in.mode;
    st->nlink = in.nlink;
    return 0;
}

int vfs_mkdir(task_t *t, const char *path) {
    uint32_t parent = 0;
    char leaf[EFS_NAME_MAX + 2];
    int r = split_last(t, path, &parent, leaf);
    if (r != 0) return r;
    return efs_create(parent, leaf, EFS_MODE_DIR, NULL);
}

int vfs_unlink(task_t *t, const char *path) {
    uint32_t parent = 0;
    char leaf[EFS_NAME_MAX + 2];
    int r = split_last(t, path, &parent, leaf);
    if (r != 0) return r;
    return efs_remove(parent, leaf);
}

static void join_path(const char *base, const char *rel, char *out) {
    char comb[192];
    int n = 0;

    if (rel[0] == '/') {
        for (int i = 0; rel[i] && n < 191; i++) comb[n++] = rel[i];
    } else {
        for (int i = 0; base[i] && n < 120; i++) comb[n++] = base[i];
        comb[n++] = '/';
        for (int i = 0; rel[i] && n < 191; i++) comb[n++] = rel[i];
    }
    comb[n] = 0;

    char comps[16][EFS_NAME_MAX + 1];
    int nc = 0;

    for (int i = 0; ; ) {
        while (comb[i] == '/') i++;
        if (!comb[i]) break;
        int k = 0;
        while (comb[i] && comb[i] != '/' && k < EFS_NAME_MAX) comps[nc][k++] = comb[i++];
        while (comb[i] && comb[i] != '/') i++;
        comps[nc][k] = 0;
        if (k == 1 && comps[nc][0] == '.') continue;
        if (k == 2 && comps[nc][0] == '.' && comps[nc][1] == '.') { if (nc > 0) nc--; continue; }
        if (nc < 15) nc++;
    }

    n = 0;
    out[n++] = '/';
    for (int i = 0; i < nc; i++) {
        int k = 0;
        while (comps[i][k]) out[n++] = comps[i][k++];
        if (i + 1 < nc) out[n++] = '/';
    }
    out[n] = 0;
}

int vfs_chdir(task_t *t, const char *path) {
    uint32_t ino = 0;
    uint8_t type = 0;
    int r = walk(t, path, 0, &ino, &type);
    if (r != 0) return r;
    if (type != EFS_MODE_DIR) return -1;

    struct vfs_ctx *c = ctx_of(t);
    if (!c) return -1;

    char np[128];
    join_path(c->path, path, np);
    c->cwd = ino;
    for (int i = 0; i < 128; i++) c->path[i] = np[i];
    return 0;
}

int vfs_getcwd(task_t *t, char *buf, int len) {
    struct vfs_ctx *c = ctx_of(t);
    if (!c) return -1;
    int n = 0;
    while (c->path[n] && n < len - 1) { buf[n] = c->path[n]; n++; }
    buf[n] = 0;
    return n;
}

int vfs_sync(void) {
    return efs_sync();
}
