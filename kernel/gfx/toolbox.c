#include "efk.h"
#include "fb.h"
#include "wm.h"
#include "sched.h"
#include "rtc.h"
#include "efs.h"
#include "ata.h"
#include "net.h"
#include "keycode.h"
#include "registry.h"
#include "toolbox.h"
#include "i18n.h"

extern size_t pmm_total_memory(void);
extern size_t pmm_used_memory(void);
extern uint64_t sched_ticks(void);
extern uint64_t sched_active_ticks(void);

#define PG_PERF 0
#define PG_TASK 1
#define PG_DISK 2
#define PG_NET  3
#define PG_SYS  4
#define PG_TIME 5
#define PG_CALC 6
#define PG_MAX  7

#define RAIL 58
#define MAXP 8

#define C_TXT   0xC7DCEB
#define C_DIM   0x7F9AB2
#define C_HEAD  0xF2FBFF
#define C_ACC   0x63D0FF
#define C_GREEN 0x7CF2B0
#define C_YEL   0xF6D58A
#define C_RED   0xFF6B6B
#define C_BARBG 0x16283A
#define C_PANEL 0x0E1A26
#define C_RAIL  0x122436

static int page = PG_PERF;
static int task_sel = -1;
static void set_page(int p);

static struct kproc procs[MAXP];
static int nproc;

static uint64_t pcpu_last[16];
static uint64_t pt_last;
static uint64_t net_rx_last, net_tx_last;
static uint64_t io_r_last, io_w_last;
static int snap_valid;

static uint64_t sw_base;
static uint64_t sw_start;
static int sw_run;

static long calc_val;
static long calc_acc;
static char calc_op;
static int calc_fresh = 1;
static int calc_err;

static char brand[49];

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }

static char *app(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }

static char *appu(char *p, uint64_t v) {
    char t[24];
    int n = 0;
    if (!v) t[n++] = '0';
    while (v) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n) *p++ = t[--n];
    *p = 0;
    return p;
}

static char *app2(char *p, uint64_t x10) {
    p = appu(p, x10 / 10);
    *p++ = '.';
    *p++ = (char)('0' + (x10 % 10));
    *p = 0;
    return p;
}

static char *appsize(char *p, uint64_t bytes) {
    if (bytes >= 1024ull * 1024ull * 1024ull) {
        p = app2(p, bytes / (1024ull * 1024ull * 1024ull / 10));
        return app(p, "G");
    }
    if (bytes >= 1024ull * 1024ull) {
        p = app2(p, bytes / (1024ull * 1024ull / 10));
        return app(p, "M");
    }
    if (bytes >= 1024ull) {
        p = appu(p, bytes / 1024ull);
        return app(p, "K");
    }
    p = appu(p, bytes);
    return app(p, "B");
}

static void txt_r(int xr, int y, const char *s, uint32_t c) {
    fb_text(xr - 2 - slen(s) * 8, y, s, c, 1);
}

static void bar(int x, int y, int w, int h, int pct, uint32_t c) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    fb_rect(x, y, w, h, 0x23425A);
    int fw = (w * pct) / 100;
    if (fw > 0) fb_rect(x, y, fw, h, c);
    fb_rect(x, y, w, 1, 0x2A4A63);
    fb_rect(x, y + h - 1, w, 1, 0x0A1420);
}

static void button(int x, int y, int w, int h, const char *s, int hot) {
    fb_rect(x, y, w, h, hot ? 0x1F4964 : 0x16283A);
    fb_rect(x, y, w, 1, hot ? C_ACC : 0x24405A);
    fb_text(x + (w - slen(s) * 8) / 2, y + (h - 16) / 2, s, hot ? C_HEAD : C_TXT, 1);
}

static void kv(int x, int xr, int y, const char *k, const char *v, uint32_t vc) {
    fb_text(x, y, k, C_DIM, 1);
    txt_r(xr, y, v, vc);
}

static void cpu_brand(void) {
    uint32_t a, b, c, d;
    __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000000u));
    if (a < 0x80000004u) {
        const char *fallback = "x86_64 CPU";
        int i = 0;
        while (fallback[i]) { brand[i] = fallback[i]; i++; }
        brand[i] = 0;
        return;
    }
    int k = 0;
    for (uint32_t leaf = 0x80000002u; leaf <= 0x80000004u; leaf++) {
        __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(leaf));
        uint32_t v[4];
        v[0] = a; v[1] = b; v[2] = c; v[3] = d;
        for (int i = 0; i < 4; i++) {
            for (int j = 0; j < 4; j++) {
                char ch = (char)((v[i] >> (j * 8)) & 0xFF);
                if (ch >= 0x20 && ch <= 0x7E && k < 48) brand[k++] = ch;
            }
        }
    }
    brand[k] = 0;
    while (k > 0 && brand[k - 1] == ' ') brand[--k] = 0;
    int lead = 0;
    while (brand[lead] == ' ') lead++;
    if (lead) {
        int i = 0;
        while (brand[lead + i]) { brand[i] = brand[lead + i]; i++; }
        brand[i] = 0;
    }
}

static int cpu_cores(void) {
    uint32_t a, b, c, d;
    __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    int n = (int)((b >> 16) & 0xFF);
    return n > 0 ? n : 1;
}

static int pct_of(uint64_t part, uint64_t whole) {
    if (!whole) return 0;
    uint64_t v = (part * 100ull) / whole;
    return v > 100 ? 100 : (int)v;
}

static uint64_t dt_ticks = 60;

static int proc_pct(int i) {
    if (!snap_valid || dt_ticks == 0) return 0;
    uint64_t id = procs[i].id;
    if (id >= 16) return 0;
    uint64_t now = procs[i].cpu_ticks;
    uint64_t prev = pcpu_last[id];
    if (now < prev) return 0;
    return pct_of(now - prev, dt_ticks);
}

static void snapshot(void) {
    uint64_t t = sched_ticks();
    struct net_stat ns;
    net_stats(&ns);

    uint64_t dt = t - pt_last;
    if (dt == 0) dt = 1;
    dt_ticks = dt;

    for (int i = 0; i < nproc; i++) {
        uint64_t id = procs[i].id;
        if (id < 16) pcpu_last[id] = procs[i].cpu_ticks;
    }
    net_rx_last = ns.rx_bytes;
    net_tx_last = ns.tx_bytes;

    uint64_t r = 0, w = 0;
    blk_stats(&r, &w, 0, 0);
    io_r_last = r;
    io_w_last = w;

    pt_last = t;
    snap_valid = 1;
}

static void draw_perf(int x, int y, int w, int h, int lx) {
    char b[64];
    char *p;
    int xr = x + w;

    int cpu_pct = 0;
    {
        static uint64_t act_last;
        uint64_t act = sched_active_ticks();
        if (snap_valid && act >= act_last) cpu_pct = pct_of(act - act_last, dt_ticks);
        act_last = act;
    }

    fb_text(x, y, tr(I_P_PERF), C_HEAD, 1);

    size_t mt = pmm_total_memory();
    size_t mu = pmm_used_memory();
    int mem_pct = pct_of((uint64_t)mu, (uint64_t)mt);

    struct efs_volume_stat vs;
    efs_stats(&vs);
    int disk_pct = 0;
    if (vs.mounted && vs.total_blocks)
        disk_pct = pct_of((uint64_t)(vs.total_blocks - vs.free_blocks), (uint64_t)vs.total_blocks);

    int cpu_disp = cpu_pct;

    int yy = y + 22;
    p = b; p = app(p, "CPU ");
    p = appu(p, (uint64_t)cpu_disp); p = app(p, "%");
    fb_text(x, yy, b, C_TXT, 1);
    bar(x, yy + 18, w, 12, cpu_disp, cpu_disp > 85 ? C_RED : C_ACC);

    yy += 42;
    p = b; p = app(p, "MEM ");
    p = appu(p, (uint64_t)mu / (1024 * 1024)); p = app(p, "/");
    p = appu(p, (uint64_t)mt / (1024 * 1024)); p = app(p, " MB");
    if (mu && mem_pct == 0) p = app(p, "  <1%");
    else { p = app(p, "  "); p = appu(p, (uint64_t)mem_pct); p = app(p, "%"); }
    fb_text(x, yy, b, C_TXT, 1);
    bar(x, yy + 18, w, 12, mem_pct, mem_pct > 85 ? C_RED : C_GREEN);

    yy += 42;
    p = b; p = app(p, "DISK ");
    p = appu(p, (uint64_t)(vs.mounted ? vs.total_blocks - vs.free_blocks : 0));
    p = app(p, "/");
    p = appu(p, (uint64_t)vs.total_blocks);
    p = app(p, " blk  ");
    if (vs.total_blocks - vs.free_blocks && disk_pct == 0) p = app(p, "<1%");
    else { p = appu(p, (uint64_t)disk_pct); p = app(p, "%"); }
    fb_text(x, yy, b, C_TXT, 1);
    bar(x, yy + 18, w, 12, disk_pct, C_YEL);

    yy += 42;
    struct net_stat ns;
    net_stats(&ns);
    uint64_t rxr = 0, txr = 0;
    if (snap_valid && ns.rx_bytes >= net_rx_last && ns.tx_bytes >= net_tx_last) {
        rxr = (ns.rx_bytes - net_rx_last) * 100ull / dt_ticks;
        txr = (ns.tx_bytes - net_tx_last) * 100ull / dt_ticks;
    }
    fb_text(x, yy, "NET", C_TXT, 1);
    p = b; p = app(p, "rx "); p = appsize(p, rxr); p = app(p, "/s   tx "); p = appsize(p, txr); p = app(p, "/s");
    fb_text(x, yy + 18, b, C_GREEN, 1);

    yy += 44;
    p = b; p = app(p, "TASKS "); p = appu(p, (uint64_t)nproc);
    fb_text(x, yy, b, C_DIM, 1);
    txt_r(xr, yy, "100 Hz tick", C_DIM);

    (void)h; (void)lx;
}

static const char *state_name(int st) {
    if (st == 0) return "run";
    if (st == 1) return "rdy";
    if (st == 2) return "blk";
    return "dead";
}

static int proc_locked(int i) {
    if (i < 0 || i >= nproc) return 1;
    if (procs[i].is_idle) return 1;
    const char *n = procs[i].name;
    return n[0] == 'u' && n[1] == 's' && n[2] == 'h';
}

static void draw_task(int x, int y, int w, int h, int lx) {
    char b[64];
    char *p;
    fb_text(x, y, tr(I_P_TASK), C_HEAD, 1);
    p = b; p = appu(p, (uint64_t)nproc); p = app(p, " proc");
    txt_r(x + w, y, b, C_DIM);

    fb_text(x, y + 20, "ID NAME      CPU  MEM", C_DIM, 1);
    fb_rect(x, y + 36, w, 1, 0x1E3446);

    for (int i = 0; i < nproc && i < MAXP; i++) {
        int ry = y + 40 + i * 18;
        if (i == task_sel) {
            fb_rect(x - 2, ry - 2, w + 4, 17, 0x3A1E24);
            fb_rect(x - 2, ry - 2, 2, 17, C_RED);
        }
        p = b; p = appu(p, procs[i].id);
        fb_text(x, ry, b, procs[i].is_idle ? C_DIM : C_TXT, 1);
        fb_text(x + 18, ry, procs[i].name, procs[i].is_user ? C_GREEN : C_TXT, 1);

        if (procs[i].is_idle) {
            txt_r(x + 134, ry, "-", C_DIM);
        } else {
            p = b; p = appu(p, (uint64_t)proc_pct(i)); p = app(p, "%");
            txt_r(x + 134, ry, b, proc_pct(i) > 50 ? C_RED : C_YEL);
        }

        p = b; p = appu(p, procs[i].mem_pages * 4); p = app(p, "K");
        txt_r(x + w, ry, b, C_DIM);

    }

    int fy = y + h - 16;
    if (task_sel >= 0 && task_sel < nproc && proc_locked(task_sel)) {
        fb_text(x, fy, "system task, locked", C_DIM, 1);
    } else if (task_sel >= 0 && task_sel < nproc) {
        fb_text(x, fy, "click again to kill", C_RED, 1);
    } else {
        fb_text(x, fy, "click a row to select", C_DIM, 1);
    }
    (void)lx;
}

static void draw_disk(int x, int y, int w, int h, int lx) {
    char b[64];
    char *p;
    struct efs_volume_stat vs;
    efs_stats(&vs);

    fb_text(x, y, tr(I_P_DISK), C_HEAD, 1);
    fb_text(x, y + 20, vs.mounted ? "EF-FS v1 mounted" : "no volume", vs.mounted ? C_GREEN : C_RED, 1);

    int pct = vs.total_blocks ? pct_of((uint64_t)(vs.total_blocks - vs.free_blocks), (uint64_t)vs.total_blocks) : 0;
    bar(x, y + 40, w, 10, pct, C_YEL);

    int yy = y + 58;
    p = b; p = appu(p, (uint64_t)(vs.total_blocks - vs.free_blocks)); p = app(p, " / ");
    p = appu(p, (uint64_t)vs.total_blocks); p = app(p, " blk");
    kv(x, x + w, yy, "used", b, C_TXT);

    yy += 16;
    p = b; p = appu(p, (uint64_t)vs.free_blocks); p = app(p, " x ");
    p = appu(p, (uint64_t)vs.block_size / 1024); p = app(p, "K");
    kv(x, x + w, yy, "free", b, C_TXT);

    yy += 16;
    p = b; p = appu(p, (uint64_t)(vs.inodes - vs.free_inodes)); p = app(p, " / ");
    p = appu(p, (uint64_t)vs.inodes);
    kv(x, x + w, yy, "inodes", b, C_TXT);

    yy += 16;
    p = b; p = appu(p, (uint64_t)vs.mount_count);
    kv(x, x + w, yy, "mounts", b, C_DIM);

    yy += 16;
    p = b; p = appu(p, (uint64_t)vs.dirty);
    kv(x, x + w, yy, "dirty", b, vs.dirty ? C_YEL : C_GREEN);

    yy += 20;
    uint64_t rd = 0, wr = 0, rb = 0, wb = 0;
    blk_stats(&rd, &wr, &rb, &wb);
    fb_text(x, yy, "BLOCK I/O", C_HEAD, 1);

    yy += 16;
    p = b; p = appu(p, rd); p = app(p, " / "); p = appu(p, wr);
    kv(x, x + w, yy, "ops r/w", b, C_TXT);

    yy += 16;
    p = appsize(b, rb); p = app(p, " / "); p = appsize(p, wb);
    kv(x, x + w, yy, "data r/w", b, C_TXT);

    yy += 16;
    uint64_t rrate = 0;
    if (snap_valid && rd >= io_r_last) rrate = (rd - io_r_last) * 100ull / dt_ticks;
    p = b; p = appu(p, rrate); p = app(p, " op/s");
    kv(x, x + w, yy, "now", b, C_GREEN);

    (void)h; (void)lx;
}

static void draw_net(int x, int y, int w, int h, int lx) {
    char b[72];
    char *p;
    struct net_stat ns;
    net_stats(&ns);

    fb_text(x, y, tr(I_P_NET), C_HEAD, 1);

    int yy = y + 20;
    uint8_t mac[6];
    net_mac(mac);
    static const char hx[] = "0123456789abcdef";
    char ms[18];
    int k = 0;
    for (int i = 0; i < 6; i++) {
        ms[k++] = hx[mac[i] >> 4];
        ms[k++] = hx[mac[i] & 15];
        if (i != 5) ms[k++] = ':';
    }
    ms[k] = 0;

    kv(x, x + w, yy, "link", net_up() ? "up 100M" : "down", net_up() ? C_GREEN : C_RED);
    yy += 16;
    kv(x, x + w, yy, "rtl8139", ms, C_TXT);

    yy += 16;
    uint32_t ip = net_ip();
    p = b;
    p = appu(p, (uint64_t)(ip & 0xFF)); *p++ = '.'; *p = 0;
    p = appu(p, (uint64_t)((ip >> 8) & 0xFF)); *p++ = '.'; *p = 0;
    p = appu(p, (uint64_t)((ip >> 16) & 0xFF)); *p++ = '.'; *p = 0;
    p = appu(p, (uint64_t)((ip >> 24) & 0xFF));
    kv(x, x + w, yy, "ip", b, C_TXT);

    yy += 16;
    uint32_t gw = net_gateway();
    p = b;
    p = appu(p, (uint64_t)(gw & 0xFF)); *p++ = '.'; *p = 0;
    p = appu(p, (uint64_t)((gw >> 8) & 0xFF)); *p++ = '.'; *p = 0;
    p = appu(p, (uint64_t)((gw >> 16) & 0xFF)); *p++ = '.'; *p = 0;
    p = appu(p, (uint64_t)((gw >> 24) & 0xFF));
    kv(x, x + w, yy, "gateway", b, C_TXT);

    yy += 22;
    fb_text(x, yy, "TRAFFIC", C_HEAD, 1);
    yy += 16;
    p = appsize(b, ns.rx_bytes); p = app(p, "  "); p = appu(p, ns.rx_packets); p = app(p, "p");
    kv(x, x + w, yy, "rx total", b, C_TXT);

    yy += 16;
    p = appsize(b, ns.tx_bytes); p = app(p, "  "); p = appu(p, ns.tx_packets); p = app(p, "p");
    kv(x, x + w, yy, "tx total", b, C_TXT);

    yy += 16;
    uint64_t rxr = 0, txr = 0;
    if (snap_valid && ns.rx_bytes >= net_rx_last && ns.tx_bytes >= net_tx_last) {
        rxr = (ns.rx_bytes - net_rx_last) * 100ull / dt_ticks;
        txr = (ns.tx_bytes - net_tx_last) * 100ull / dt_ticks;
    }
    p = appsize(b, rxr); p = app(p, "/s");
    kv(x, x + w, yy, "rx now", b, C_GREEN);

    yy += 16;
    p = appsize(b, txr); p = app(p, "/s");
    kv(x, x + w, yy, "tx now", b, C_YEL);

    yy += 22;
    fb_text(x, yy, "ARP  DNS  UDP  TCP  HTTP", C_DIM, 1);
    yy += 14;
    fb_text(x, yy, "ASTS  AES-256-GCM", C_DIM, 1);

    (void)h; (void)lx;
}

static void draw_sys(int x, int y, int w, int h, int lx) {
    char b[64];
    char *p;
    fb_text(x, y, tr(I_P_SYS), C_HEAD, 1);

    int yy = y + 22;
    char line[26];
    int n = 0;
    for (int i = 0; brand[i] && n < 25; i++) line[n++] = brand[i];
    line[n] = 0;
    fb_text(x, yy, line, C_TXT, 1);
    yy += 14;
    n = 0;
    for (int i = 25; brand[i] && n < 25; i++) line[n++] = brand[i];
    line[n] = 0;
    fb_text(x, yy, line, C_TXT, 1);

    yy += 22;
    p = b; p = appu(p, (uint64_t)cpu_cores());
    kv(x, x + w, yy, "cores", b, C_TXT);

    yy += 16;
    p = appu(b, (uint64_t)pmm_used_memory() / (1024 * 1024)); p = app(p, " / ");
    p = appu(p, (uint64_t)pmm_total_memory() / (1024 * 1024)); p = app(p, " MB");
    kv(x, x + w, yy, "ram", b, C_TXT);

    yy += 16;
    p = appu(b, (uint64_t)fb_width()); p = app(p, " x "); p = appu(p, (uint64_t)fb_height());
    kv(x, x + w, yy, "video", b, C_TXT);

    yy += 16;
    uint64_t up = sched_ticks() / 100;
    p = appu(b, up / 3600); p = app(p, "h");
    p = appu(p, (up / 60) % 60); p = app(p, "m");
    p = appu(p, up % 60); p = app(p, "s");
    kv(x, x + w, yy, "uptime", b, C_GREEN);

    yy += 16;
    p = appu(b, sched_ticks());
    kv(x, x + w, yy, "ticks", b, C_DIM);

    yy += 16;
    p = appu(b, (uint64_t)nproc); p = app(p, " live");
    kv(x, x + w, yy, "tasks", b, C_DIM);

    yy += 16;
    p = appu(b, (uint64_t)(pmm_total_memory() / 4096)); p = app(p, " pg");
    kv(x, x + w, yy, "ram pages", b, C_DIM);

    yy += 22;
    fb_text(x, yy, "ring3 shell  EF-FS  ASTS", C_DIM, 1);

    (void)h; (void)lx;
}

static void draw_time(int x, int y, int w, int h, int lx) {
    char b[40];
    char *p;
    struct rtc_time rt;
    rtc_read(&rt);

    fb_text(x, y, "CLOCK", C_HEAD, 1);

    char ck[12];
    ck[0] = (char)('0' + (rt.hour / 10) % 10);
    ck[1] = (char)('0' + rt.hour % 10);
    ck[2] = ':';
    ck[3] = (char)('0' + (rt.min / 10) % 10);
    ck[4] = (char)('0' + rt.min % 10);
    ck[5] = ':';
    ck[6] = (char)('0' + (rt.sec / 10) % 10);
    ck[7] = (char)('0' + rt.sec % 10);
    ck[8] = 0;
    fb_text(x + (w - 8 * 8 * 2) / 2, y + 26, ck, C_HEAD, 2);

    char dt[16];
    p = appu(dt, 2000ull + rt.year); *p++ = '-'; *p = 0;
    if (rt.month < 10) { *p++ = '0'; }
    p = appu(p, rt.month); *p++ = '-'; *p = 0;
    if (rt.day < 10) { *p++ = '0'; }
    p = appu(p, rt.day);
    txt_r(x + w, y + 66, dt, C_TXT);

    static const char *wd[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    fb_text(x, y + 66, wd[rt.wday < 7 ? rt.wday : 0], C_DIM, 1);

    uint64_t up = sched_ticks() / 100;
    p = appu(b, up / 3600); p = app(p, "h");
    p = appu(p, (up / 60) % 60); p = app(p, "m");
    p = appu(p, up % 60); p = app(p, "s");
    kv(x, x + w, y + 90, "uptime", b, C_GREEN);

    uint64_t el = sw_base;
    if (sw_run) el += sched_ticks() - sw_start;
    uint64_t cs = el;
    char sw[16];
    p = appu(sw, cs / 6000); *p++ = ':'; *p = 0;
    { uint64_t r = (cs / 100) % 60; if (r < 10) *p++ = '0'; p = appu(p, r); *p++ = '.'; *p = 0; }
    { uint64_t r = cs % 100; if (r < 10) *p++ = '0'; p = appu(p, r); }

    fb_text(x, y + 116, "STOPWATCH", C_HEAD, 1);
    fb_text(x, y + 134, sw, C_YEL, 2);

    int bw = (w - 8) / 3;
    int by = y + 176;
    button(x, by, bw, 22, sw_run ? "STOP" : "START", sw_run);
    button(x + bw + 4, by, bw, 22, "RESET", 0);
    button(x + 2 * (bw + 4), by, bw, 22, "RESTART", 0);

    (void)h; (void)lx;
}

static void draw_calc(int x, int y, int w, int h, int lx) {
    char b[24];
    fb_text(x, y, tr(I_P_CALC), C_HEAD, 1);

    fb_rect(x, y + 20, w, 30, 0x091018);
    fb_rect(x, y + 20, w, 1, 0x24405A);
    char *p = b;
    if (calc_err) { p = app(p, "ERR"); }
    else if (calc_val < 0) { *p++ = '-'; p = appu(p, (uint64_t)(-calc_val)); }
    else { p = appu(p, (uint64_t)calc_val); }
    txt_r(x + w - 6, y + 27, b, calc_err ? C_RED : C_HEAD);

    static const char *keys[16] = { "7", "8", "9", "/", "4", "5", "6", "*", "1", "2", "3", "-", "0", "C", "=", "+" };
    int kw = (w - 6) / 4;
    int kh = 30;
    int ky = y + 58;
    for (int i = 0; i < 16; i++) {
        int c = i % 4, r = i / 4;
        int bx = x + c * (kw + 2);
        int by = ky + r * (kh + 4);
        const char *k = keys[i];
        int op = (k[0] == '/' || k[0] == '*' || k[0] == '-' || k[0] == '+' || k[0] == '=');
        button(bx, by, kw, kh, k, op);
    }

    (void)h; (void)lx;
}

static void draw_page(int x, int y, int w, int h, int lx) {
    switch (page) {
        case PG_PERF: draw_perf(x, y, w, h, lx); break;
        case PG_TASK: draw_task(x, y, w, h, lx); break;
        case PG_DISK: draw_disk(x, y, w, h, lx); break;
        case PG_NET:  draw_net(x, y, w, h, lx); break;
        case PG_SYS:  draw_sys(x, y, w, h, lx); break;
        case PG_TIME: draw_time(x, y, w, h, lx); break;
        case PG_CALC: draw_calc(x, y, w, h, lx); break;
        default: break;
    }
}

static void draw(int x, int y, int w, int h, void *arg) {
    (void)arg;
    static int booted;
    if (!booted) { cpu_brand(); booted = 1; }

    nproc = sched_proc_list(procs, MAXP);
    {
        uint64_t t = sched_ticks();
        uint64_t d = t - pt_last;
        dt_ticks = d ? d : 1;
    }

    fb_rect(x, y, w, h, C_PANEL);
    fb_rect(x, y, RAIL, h, C_RAIL);

    const char *names[PG_MAX] = { tr(I_P_PERF), tr(I_P_TASK), tr(I_P_DISK), tr(I_P_NET), tr(I_P_SYS), tr(I_P_TIME), tr(I_P_CALC) };
    for (int i = 0; i < PG_MAX; i++) {
        int ty = y + 6 + i * 22;
        int act = (i == page);
        fb_rect(x + 3, ty, RAIL - 6, 20, act ? 0x1F4964 : C_RAIL);
        if (act) fb_rect(x + 3, ty, 2, 20, C_ACC);
        fb_text(x + 10, ty + 2, names[i], act ? C_HEAD : 0x8FAFC6, 1);
    }

    int cx = x + RAIL + 6;
    int cw = w - RAIL - 10;
    draw_page(cx, y + 6, cw, h - 12, 0);

    snapshot();
}

static void calc_digit(int d) {
    if (calc_err) { calc_val = d; calc_err = 0; calc_fresh = 1; return; }
    if (calc_fresh) { calc_val = d; calc_fresh = 0; return; }
    if (calc_val < 0) return;
    if (calc_val > 99999999) return;
    calc_val = calc_val * 10 + d;
}

static void calc_apply(void) {
    switch (calc_op) {
        case '+': calc_acc += calc_val; break;
        case '-': calc_acc -= calc_val; break;
        case '*': calc_acc *= calc_val; break;
        case '/':
            if (calc_val == 0) { calc_err = 1; calc_val = 0; calc_acc = 0; calc_op = 0; return; }
            calc_acc /= calc_val;
            break;
        case 0: calc_acc = calc_val; break;
        default: break;
    }
    calc_val = calc_acc;
}

static void tb_click(int x, int y, int w, int h, void *arg, int mx, int my) {
    (void)arg; (void)mx; (void)my;

    if (x < RAIL) {
        int t = (y - 6) / 22;
        if (t >= 0 && t < PG_MAX) set_page(t);
        return;
    }

    int cx = x - (RAIL + 6);

    if (page == PG_TASK) {
        int ry = y - 6;
        int r = (ry - 40) / 18;
        if (ry >= 40 && r >= 0 && r < nproc) {
            if (task_sel == r) {
                if (!proc_locked(r)) sched_kill(procs[r].id);
                task_sel = -1;
            } else {
                task_sel = r;
            }
            wm_invalidate();
        }
        return;
    }

    if (page == PG_TIME) {
        int cw = w - RAIL - 10;
        int ry = y - 6;
        int bw = (cw - 8) / 3;
        int by = 176;
        if (ry >= by && ry < by + 22) {
            int col = cx / (bw + 4);
            if (col == 0) {
                if (sw_run) { sw_base += sched_ticks() - sw_start; sw_run = 0; }
                else { sw_start = sched_ticks(); sw_run = 1; }
            } else if (col == 1) {
                sw_base = 0; sw_run = 0;
            } else {
                sw_base = 0; sw_run = 0; sw_start = sched_ticks(); sw_run = 1;
            }
            wm_invalidate();
        }
        return;
    }

    if (page == PG_CALC) {
        int cw = w - RAIL - 10;
        int ky = 58;
        int kw = (cw - 6) / 4;
        int kh = 30;
        int py = y - 6;
        int ry = (py - ky) / (kh + 4);
        int rx = cx / (kw + 2);
        if (py >= ky && ry >= 0 && ry < 4 && rx >= 0 && rx < 4) {
            int idx = ry * 4 + rx;
            static const char map[16] = { '7','8','9','/','4','5','6','*','1','2','3','-','0','C','=','+' };
            char k = map[idx];
            if (k >= '0' && k <= '9') {
                calc_digit(k - '0');
            } else if (k == 'C') {
                calc_val = 0; calc_acc = 0; calc_op = 0; calc_fresh = 1; calc_err = 0;
            } else if (k == '=') {
                calc_apply();
                calc_op = 0;
                calc_fresh = 1;
            } else {
                calc_apply();
                calc_acc = calc_val;
                calc_op = k;
                calc_fresh = 1;
            }
            wm_invalidate();
        }
        return;
    }
}

static void set_page(int p) {
    if (p < 0 || p >= PG_MAX) return;
    page = p;
    reg_set_int("HKLM\\Software\\Toolbox", "Page", p);
    wm_invalidate();
}

static void calc_key(char k) {
    if (k >= '0' && k <= '9') {
        calc_digit(k - '0');
    } else if (k == 'c' || k == 'C') {
        calc_val = 0; calc_acc = 0; calc_op = 0; calc_fresh = 1; calc_err = 0;
    } else if (k == '=') {
        calc_apply();
        calc_op = 0;
        calc_fresh = 1;
    } else if (k == '+' || k == '-' || k == '*' || k == '/') {
        calc_apply();
        calc_acc = calc_val;
        calc_op = k;
        calc_fresh = 1;
    }
    wm_invalidate();
}

static int tb_key(int code, void *arg) {
    (void)arg;
    if (code == KEY_LEFT || code == KEY_PGUP) { set_page(page == 0 ? PG_MAX - 1 : page - 1); return 1; }
    if (code == KEY_RIGHT || code == KEY_PGDN) { set_page((page + 1) % PG_MAX); return 1; }
    if (code >= '1' && code <= '7') {
        if (page == PG_CALC) { calc_key((char)code); return 1; }
        set_page(code - '1');
        return 1;
    }
    if (page == PG_CALC && ((code >= '0' && code <= '9') || code == '+' || code == '-' ||
                            code == '*' || code == '/' || code == '=' ||
                            code == 'c' || code == 'C')) {
        calc_key((char)code);
        return 1;
    }
    if (page == PG_TASK) {
        if (code == KEY_UP) { if (nproc > 0) { if (task_sel > 0) task_sel--; else task_sel = 0; } return 1; }
        if (code == KEY_DOWN) { if (nproc > 0) { if (task_sel < nproc - 1) task_sel++; else task_sel = nproc - 1; } return 1; }
        if (code == KEY_ENTER) {
            if (task_sel >= 0 && task_sel < nproc && !proc_locked(task_sel)) sched_kill(procs[task_sel].id);
            task_sel = -1;
            return 1;
        }
    }
    return 0;
}

int toolbox_create(int x, int y, int w, int h) {
    cpu_brand();
    pt_last = sched_ticks();
    page = reg_get_int("HKLM\\Software\\Toolbox", "Page", 0);
    if (page < 0 || page >= PG_MAX) page = 0;
    return wm_create_cb3(tr(I_TOOLBOX), x, y, w, h, WM_KIND_BLANK, draw, 0, tb_click, tb_key, 0, 0);
}