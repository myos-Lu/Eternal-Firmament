#include "registry.h"
#include "vfs.h"
#include "sched.h"

#define REG_FILE "/sys/reg.dat"

static struct reg_view ents[REG_MAX];
static int ent_count;
static int loaded;

static int slen_(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void copy_(char *dst, const char *src, int cap) {
    int i = 0;
    while (i < cap - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}

static int eq_(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return *a == *b;
}

static int find_(const char *path, const char *name) {
    for (int i = 0; i < ent_count; i++)
        if (eq_(ents[i].path, path) && eq_(ents[i].name, name)) return i;
    return -1;
}

static int slot_(const char *path, const char *name) {
    int i = find_(path, name);
    if (i >= 0) return i;
    if (ent_count >= REG_MAX) return -1;
    i = ent_count++;
    copy_(ents[i].path, path, REG_PLEN);
    copy_(ents[i].name, name, REG_NLEN);
    ents[i].type = REG_TYPE_NONE;
    ents[i].num = 0;
    ents[i].str[0] = 0;
    return i;
}

int reg_type(const char *path, const char *name) {
    int i = find_(path, name);
    return i >= 0 ? ents[i].type : REG_TYPE_NONE;
}

int reg_get_int(const char *path, const char *name, int def) {
    int i = find_(path, name);
    if (i < 0 || ents[i].type != REG_TYPE_INT) return def;
    return ents[i].num;
}

const char *reg_get_str(const char *path, const char *name, const char *def) {
    int i = find_(path, name);
    if (i < 0 || ents[i].type != REG_TYPE_STR) return def;
    return ents[i].str;
}

int reg_set_int(const char *path, const char *name, int v) {
    int i = slot_(path, name);
    if (i < 0) return -1;
    ents[i].type = REG_TYPE_INT;
    ents[i].num = v;
    ents[i].str[0] = 0;
    return 0;
}

int reg_set_str(const char *path, const char *name, const char *v) {
    int i = slot_(path, name);
    if (i < 0) return -1;
    ents[i].type = REG_TYPE_STR;
    copy_(ents[i].str, v, REG_SLEN);
    ents[i].num = 0;
    return 0;
}

int reg_del(const char *path, const char *name) {
    int i = find_(path, name);
    if (i < 0) return -1;
    for (int k = i; k < ent_count - 1; k++) ents[k] = ents[k + 1];
    ent_count--;
    return 0;
}

int reg_count(void) { return ent_count; }

int reg_view_at(int i, struct reg_view *out) {
    if (i < 0 || i >= ent_count || !out) return -1;
    *out = ents[i];
    return 0;
}

static void put_int_str(char *buf, int *n, int v) {
    char tmp[12];
    int k = 0;
    if (v < 0) { buf[(*n)++] = '-'; v = -v; }
    if (v == 0) tmp[k++] = '0';
    while (v > 0) { tmp[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0) buf[(*n)++] = tmp[--k];
}

int reg_save(void) {
    static char buf[4096];
    int n = 0;
    task_t *t = sched_get_current();
    for (int i = 0; i < ent_count; i++) {
        const char *p = ents[i].path;
        while (*p && n < 4000) buf[n++] = *p++;
        buf[n++] = '|';
        p = ents[i].name;
        while (*p && n < 4000) buf[n++] = *p++;
        buf[n++] = '|';
        buf[n++] = (char)('0' + ents[i].type);
        buf[n++] = '|';
        if (ents[i].type == REG_TYPE_INT) {
            put_int_str(buf, &n, ents[i].num);
        } else {
            p = ents[i].str;
            while (*p && n < 4000) buf[n++] = *p++;
        }
        buf[n++] = '\n';
    }

    vfs_mkdir(t, "/sys");
    int fd = 0;
    if (vfs_open(t, REG_FILE, VFS_O_WRITE | VFS_O_CREATE | VFS_O_TRUNC, &fd) != 0) return -1;
    if (n > 0) vfs_write(t, fd, buf, (uint32_t)n);
    vfs_close(t, fd);
    vfs_sync();
    return n;
}

int reg_load(void) {
    static char buf[4096];
    task_t *t = sched_get_current();
    int fd = 0;
    if (vfs_open(t, REG_FILE, 0, &fd) != 0) return -1;
    uint32_t done = 0;
    int total = 0;
    while (total < 4000) {
        if (vfs_read(t, fd, buf + total, (uint32_t)(4000 - total), &done) != 0) break;
        if (done == 0) break;
        total += (int)done;
    }
    vfs_close(t, fd);
    if (total <= 0) return 0;

    int i = 0;
    while (i < total) {
        int start = i;
        while (i < total && buf[i] != '\n') i++;
        int end = i;
        if (i < total) i++;
        if (end <= start) continue;

        char path[REG_PLEN] = {0};
        char name[REG_NLEN] = {0};
        char val[REG_SLEN] = {0};
        int f = 0, k = 0;
        int seg = 0;
        for (int j = start; j < end; j++) {
            char c = buf[j];
            if (c == '|' && seg < 3) { seg++; k = 0; continue; }
            if (seg == 0 && k < REG_PLEN - 1) path[k++] = c;
            else if (seg == 1 && k < REG_NLEN - 1) name[k++] = c;
            else if (seg == 3 && k < REG_SLEN - 1) val[k++] = c;
            else if (seg == 2) { /* type digit, handled below */ }
        }
        int type = REG_TYPE_STR;
        {
            int seg2_start = 0;
            int seen = 0;
            for (int j = start; j < end; j++) {
                if (buf[j] == '|') { seen++; if (seen == 2) { seg2_start = j + 1; break; } }
            }
            if (seen == 2 && seg2_start < end) type = buf[seg2_start] - '0';
        }
        if (seg < 3) continue;
        if (type == REG_TYPE_INT) {
            int v = 0, neg = 0, p = 0;
            if (val[0] == '-') { neg = 1; p = 1; }
            for (; val[p]; p++) {
                if (val[p] < '0' || val[p] > '9') break;
                v = v * 10 + (val[p] - '0');
            }
            reg_set_int(path, name, neg ? -v : v);
        } else {
            reg_set_str(path, name, val);
        }
    }
    return 0;
}

int reg_init(void) {
    if (loaded) return 0;
    loaded = 1;
    ent_count = 0;

    reg_set_str("HKLM\\System", "Product", "Eternal Firmament OS");
    reg_set_str("HKLM\\System", "Version", "1.1");
    reg_set_str("HKLM\\System", "Build", "2026-12-05");
    reg_set_int("HKLM\\System", "Refresh", 60);
    reg_set_str("HKLM\\System", "Theme", "Aurora");
    reg_set_str("HKLM\\System", "Font", "8x16 builtin");

    reg_set_str("HKCU\\Shell", "Prompt", "ef> ");
    reg_set_int("HKCU\\Shell", "HistoryMax", 10);
    reg_set_int("HKCU\\Shell", "LineMax", 1024);

    reg_set_int("HKLM\\Software\\Toolbox", "Page", 0);
    reg_set_int("HKLM\\Software\\Toolbox", "Refresh", 1);

    reg_set_int("HKLM\\Software\\Launcher", "Count", 6);
    reg_set_str("HKLM\\Software\\Launcher", "Items",
                "TERM|SYSTEM|TOOLBOX|REG|GAME|POWER");
    reg_set_int("HKLM\\Software\\Launcher", "Dock", 1);

    reg_set_str("HKLM\\Software\\Game", "Name", "Firmament Pong");
    reg_set_int("HKLM\\Software\\Game", "Speed", 3);
    reg_set_int("HKLM\\Software\\Game", "HighScore", 0);

    reg_set_int("HKLM\\Hardware\\Display", "Width", (int)fb_width());
    reg_set_int("HKLM\\Hardware\\Display", "Height", (int)fb_height());
    reg_set_str("HKLM\\Hardware\\Input", "Keyboard", "PS/2 set 1");
    reg_set_str("HKLM\\Hardware\\Input", "Mouse", "PS/2 3-button");

    reg_load();
    return ent_count;
}