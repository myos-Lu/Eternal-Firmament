typedef unsigned long u64;
typedef unsigned int u32;

#define SYS_WRITE    1
#define SYS_TICKS    5
#define SYS_MEMINFO  6
#define SYS_PS       7
#define SYS_REBOOT   8
#define SYS_STAT     9
#define SYS_SLEEP    4
#define SYS_READ_KEY 31
#define SYS_EXIT     60

#define LINE_MAX   128
#define ARG_MAX    12
#define HIST_MAX   10
#define PS_MAX     12

struct shell_ctx {
    char hist[HIST_MAX][LINE_MAX];
    int hcount;
    int hnext;
};

struct ti {
    u64 id;
    u64 state;
    u64 pillar;
    u64 dip;
    char name[16];
} __attribute__((packed));

struct ts {
    u64 id;
    u64 strength;
    u64 dip;
    u64 standing[4];
    u64 guard_left;
    u64 run_ticks;
    char name[16];
} __attribute__((packed));

static long sys3(long n, long a, long b, long c) {
    long r;
    __asm__ volatile ("int $0x80" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c) : "memory");
    return r;
}

static long slen(const char *s) { long n = 0; while (s[n]) n++; return n; }

static void write_str(const char *s) { if (*s) sys3(SYS_WRITE, 1, (long)s, slen(s)); }

static void write_char(char c) {
    char b[2];
    b[0] = c;
    b[1] = 0;
    sys3(SYS_WRITE, 1, (long)b, 1);
}

static char read_char(void) {
    long c;
    do { c = sys3(SYS_READ_KEY, 0, 0, 0); } while (c == 0);
    return (char)c;
}

static int str_eq(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return *a == *b;
}

static int atoi_(const char *s) {
    int neg = 0, v = 0;
    while (*s == ' ') s++;
    if (*s == '-') { neg = 1; s++; }
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    return neg ? -v : v;
}

static void write_num(long v) {
    char b[24];
    int n = 0;
    u64 x;
    if (v < 0) { write_char('-'); x = (u64)(-v); } else x = (u64)v;
    if (x == 0) b[n++] = '0';
    while (x > 0) { b[n++] = '0' + (char)(x % 10); x /= 10; }
    while (n > 0) write_char(b[--n]);
}

static void write_pad(const char *s, int col) {
    write_str(s);
    int n = 0;
    while (s[n]) n++;
    while (n < col) { write_char(' '); n++; }
}

static int tokenize(char *s, char **argv, int max) {
    int argc = 0;
    while (*s) {
        while (*s == ' ' || *s == '\t') s++;
        if (!*s) break;
        if (argc >= max) break;
        argv[argc++] = s;
        while (*s && *s != ' ' && *s != '\t') s++;
        if (*s) { *s = 0; s++; }
    }
    return argc;
}

static u64 rdtsc_now(void) {
    u32 lo, hi;
    __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    return ((u64)hi << 32) | (u64)lo;
}

static void cpuid_(u32 leaf, u32 *a, u32 *b, u32 *c, u32 *d) {
    __asm__ volatile ("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf));
}

static void cmd_help(void) {
    write_str("Eternal Firmament OS shell (ring3)\r\n");
    write_str("\r\n");
    write_pad("  help", 22);      write_str("Show this help\r\n");
    write_pad("  \\h", 22);       write_str("Same as help\r\n");
    write_pad("  ef -v", 22);     write_str("Show system version\r\n");
    write_pad("  exit", 22);      write_str("Leave user mode\r\n");
    write_str("\r\n");
    write_pad("  ps", 22);        write_str("List tasks and pillar heights\r\n");
    write_pad("  mem", 22);       write_str("Show physical memory usage\r\n");
    write_pad("  uptime", 22);    write_str("Show ticks since boot\r\n");
    write_pad("  stat", 22);      write_str("Show current task's pillar state\r\n");
    write_pad("  sleep <ms>", 22);write_str("Sleep for the given milliseconds\r\n");
    write_pad("  reboot", 22);    write_str("Restart the machine\r\n");
    write_str("\r\n");
    write_pad("  calc <expr>", 22);    write_str("Integer arithmetic, e.g. calc 1+2*3\r\n");
    write_pad("  echo <text>", 22);    write_str("Print the given text\r\n");
    write_pad("  repeat <n> <cmd>", 22); write_str("Run a command n times\r\n");
    write_pad("  history", 22);       write_str("Show last 10 commands\r\n");
    write_pad("  cpu", 22);           write_str("Show CPU vendor and features\r\n");
    write_pad("  bench", 22);         write_str("Time a fixed loop with rdtsc\r\n");
    write_pad("  rand [max]", 22);    write_str("Print a pseudo random number\r\n");
}

static void cmd_ef(int argc, char **argv) {
    if (argc < 2) { write_str("usage: ef -v\r\n"); return; }
    if (str_eq(argv[1], "-v")) {
        write_str("Eternal Firmament OS v0.1 (ring3)\r\n");
        return;
    }
    write_str("ef: unknown option ");
    write_str(argv[1]);
    write_str("\r\n");
}

static void cmd_ps(void) {
    struct ti list[PS_MAX];
    int n = (int)sys3(SYS_PS, (long)list, PS_MAX, 0);
    if (n < 0) { write_str("ps: failed\r\n"); return; }

    write_str("id  name      state     pillar\r\n");
    for (int i = 0; i < n; i++) {
        if (list[i].id < 10) write_char(' ');
        write_num((long)list[i].id);
        write_str("  ");
        write_pad(list[i].name, 10);

        const char *st = "?";
        if (list[i].state == 0) st = "running";
        else if (list[i].state == 1) st = "ready";
        else if (list[i].state == 2) st = "blocked";
        else if (list[i].state == 3) st = "dead";
        write_pad(st, 10);

        write_char('|');
        for (int k = 0; k < 20; k++) write_char(k < (int)list[i].pillar ? '=' : ' ');
        write_char('|');
        write_char(' ');
        write_num((long)list[i].pillar);
        write_str("\r\n");
    }
}

static void cmd_mem(void) {
    u64 buf[3];
    long rc = sys3(SYS_MEMINFO, (long)buf, 0, 0);
    if (rc < 0) { write_str("mem: failed\r\n"); return; }

    write_str("total ");
    write_num((long)buf[0]);
    write_str(" pages, used ");
    write_num((long)buf[1]);
    write_str(", free ");
    write_num((long)buf[2]);
    write_str("\r\n");

    long tenth = 0;
    if (buf[0]) tenth = (long)(buf[1] * 1000 / buf[0]);
    write_str("usage ");
    write_num(tenth / 10);
    write_str(".");
    write_num(tenth % 10);
    write_str("% of ");
    write_num((long)(buf[0] * 4));
    write_str(" KiB\r\n");
}

static void cmd_uptime(void) {
    long t = (long)sys3(SYS_TICKS, 0, 0, 0);
    long ticks = t;
    long sec = ticks / 100;
    long ms = (ticks % 100) * 10;

    write_str("up ");
    write_num(sec);
    write_char('.');
    if (ms < 10) write_char('0');
    if (ms < 100) { write_char('0'); }
    write_num(ms);
    write_str(" s (");
    write_num(ticks);
    write_str(" ticks)\r\n");
}

static void cmd_stat(void) {
    struct ts st;
    long rc = sys3(SYS_STAT, (long)&st, 0, 0);
    if (rc < 0) { write_str("stat: failed\r\n"); return; }

    write_str("task ");
    write_str(st.name);
    write_str(" id=");
    write_num((long)st.id);
    write_str("\r\n  height  ");
    write_num((long)st.strength);
    write_str("  (base 10, dip ");
    write_num((long)st.dip);
    write_str(")\r\n");

    write_str("  stand   resp ");
    write_num((long)st.standing[0]);
    write_str(" / fair ");
    write_num((long)st.standing[1]);
    write_str(" / sleep ");
    write_num((long)st.standing[2]);
    write_str(" / manual ");
    write_num((long)st.standing[3]);
    write_str("\r\n");

    write_str("  quota   5 / 4 / 1 / 0\r\n");
    write_str("  guard   ");
    write_num((long)st.guard_left);
    write_str(" ticks left\r\n");
    write_str("  run     ");
    write_num((long)st.run_ticks);
    write_str(" ticks\r\n");
}

static void cmd_sleep(int argc, char **argv) {
    if (argc < 2) { write_str("usage: sleep <ms>\r\n"); return; }
    long ms = atoi_(argv[1]);
    if (ms <= 0) { write_str("sleep: bad value\r\n"); return; }

    long ticks = ms / 10;
    if (ticks < 1) ticks = 1;
    sys3(SYS_SLEEP, ticks, 0, 0);

    write_str("awake after ");
    write_num(ms);
    write_str(" ms\r\n");
}

static void cmd_reboot(void) {
    write_str("rebooting...\r\n");
    sys3(SYS_REBOOT, 0, 0, 0);
    while (1) { }
}

static long parse_expr(char **p, int *err);

static long parse_factor(char **p, int *err) {
    while (**p == ' ') (*p)++;
    if (**p == '(') {
        (*p)++;
        long v = parse_expr(p, err);
        while (**p == ' ') (*p)++;
        if (**p == ')') (*p)++; else *err = 1;
        return v;
    }
    if (**p == '-') { (*p)++; return -parse_factor(p, err); }
    if (**p == '+') { (*p)++; return parse_factor(p, err); }

    long v = 0;
    int any = 0;
    while (**p >= '0' && **p <= '9') { v = v * 10 + (**p - '0'); (*p)++; any = 1; }
    if (!any) { *err = 1; return 0; }
    return v;
}

static long parse_term(char **p, int *err) {
    long v = parse_factor(p, err);
    while (1) {
        while (**p == ' ') (*p)++;
        char c = **p;
        if (c == '*') { (*p)++; v *= parse_factor(p, err); }
        else if (c == '/') {
            (*p)++;
            long d = parse_factor(p, err);
            if (d == 0) { *err = 2; return 0; }
            v /= d;
        } else break;
    }
    return v;
}

static long parse_expr(char **p, int *err) {
    long v = parse_term(p, err);
    while (1) {
        while (**p == ' ') (*p)++;
        char c = **p;
        if (c == '+') { (*p)++; v += parse_term(p, err); }
        else if (c == '-') { (*p)++; v -= parse_term(p, err); }
        else break;
    }
    return v;
}

static void cmd_calc(int argc, char **argv) {
    if (argc < 2) { write_str("usage: calc <expr>\r\n"); return; }

    char expr[LINE_MAX];
    int n = 0;
    for (int i = 1; i < argc; i++) {
        if (i > 1 && n < LINE_MAX - 1) expr[n++] = ' ';
        const char *s = argv[i];
        while (*s && n < LINE_MAX - 1) expr[n++] = *s++;
    }
    expr[n] = 0;

    char *p = expr;
    int err = 0;
    long v = parse_expr(&p, &err);
    while (*p == ' ') p++;
    if (*p) err = 1;

    if (err == 2) { write_str("calc: divide by zero\r\n"); return; }
    if (err) { write_str("calc: syntax error\r\n"); return; }
    write_num(v);
    write_str("\r\n");
}

static void cmd_echo(int argc, char **argv) {
    if (argc < 2) { write_str("\r\n"); return; }
    for (int i = 1; i < argc; i++) {
        if (i > 1) write_char(' ');
        write_str(argv[i]);
    }
    write_str("\r\n");
}

static void cmd_history(struct shell_ctx *ctx) {
    int total = ctx->hcount < HIST_MAX ? ctx->hcount : HIST_MAX;
    if (total == 0) { write_str("history: empty\r\n"); return; }

    int start = ctx->hnext - total;
    if (start < 0) start += HIST_MAX;

    for (int i = 0; i < total; i++) {
        int idx = (start + i) % HIST_MAX;
        write_num((long)(i + 1));
        write_str("  ");
        write_str(ctx->hist[idx]);
        write_str("\r\n");
    }
}

static void cmd_cpu(void) {
    u32 a, b, c, d;
    cpuid_(0, &a, &b, &c, &d);

    char vendor[13];
    vendor[0] = (char)(b & 0xFF);
    vendor[1] = (char)((b >> 8) & 0xFF);
    vendor[2] = (char)((b >> 16) & 0xFF);
    vendor[3] = (char)((b >> 24) & 0xFF);
    vendor[4] = (char)(d & 0xFF);
    vendor[5] = (char)((d >> 8) & 0xFF);
    vendor[6] = (char)((d >> 16) & 0xFF);
    vendor[7] = (char)((d >> 24) & 0xFF);
    vendor[8] = (char)(c & 0xFF);
    vendor[9] = (char)((c >> 8) & 0xFF);
    vendor[10] = (char)((c >> 16) & 0xFF);
    vendor[11] = (char)((c >> 24) & 0xFF);
    vendor[12] = 0;

    write_str("vendor  ");
    write_str(vendor);
    write_str("\r\n");

    cpuid_(1, &a, &b, &c, &d);
    u32 family = (a >> 8) & 0xF;
    u32 model = (a >> 4) & 0xF;
    u32 stepping = a & 0xF;

    write_str("family  ");
    write_num((long)family);
    write_str("  model ");
    write_num((long)model);
    write_str("  stepping ");
    write_num((long)stepping);
    write_str("\r\n");

    write_str("flags   ");
    if (d & (1u << 5)) write_str("msr ");
    if (c & (1u << 9)) write_str("apic ");
    if (c & (1u << 25)) write_str("sse ");
    if (c & (1u << 26)) write_str("sse2 ");
    u32 la, lb, lc, ld;
    cpuid_(0x80000001u, &la, &lb, &lc, &ld);
    if (ld & (1u << 29)) write_str("longmode ");
    write_str("\r\n");
}

static void cmd_bench(void) {
    write_str("bench: running 5000000 iterations\r\n");
    u64 t0 = rdtsc_now();
    volatile u64 acc = 0;
    for (u64 i = 0; i < 5000000ULL; i++) acc += i;
    u64 t1 = rdtsc_now();

    write_str("cycles  ");
    write_num((long)(t1 - t0));
    write_str("  (acc ");
    write_num((long)acc);
    write_str(")\r\n");
}

static void cmd_rand(int argc, char **argv) {
    u64 x = rdtsc_now() ^ 0x5DEECE66DULL;
    x = x * 6364136223846793005ULL + 1442695040888963407ULL;

    long max = 32767;
    if (argc >= 2) {
        max = atoi_(argv[1]);
        if (max <= 0) { write_str("rand: bad range\r\n"); return; }
    }

    u64 v = (x >> 33) % (u64)(max + 1);
    write_num((long)v);
    write_str("\r\n");
}

static void cmd_unknown(const char *name) {
    write_str("Unknown command: ");
    write_str(name);
    write_str("\r\n");
}

static void dispatch(struct shell_ctx *ctx, int argc, char **argv) {
    if (argc == 0) return;
    const char *n = argv[0];

    if (str_eq(n, "help") || str_eq(n, "\\h")) { cmd_help(); return; }
    if (str_eq(n, "ef")) { cmd_ef(argc, argv); return; }
    if (str_eq(n, "exit")) { write_str("bye\r\n"); sys3(SYS_EXIT, 0, 0, 0); return; }
    if (str_eq(n, "ps")) { cmd_ps(); return; }
    if (str_eq(n, "mem")) { cmd_mem(); return; }
    if (str_eq(n, "uptime")) { cmd_uptime(); return; }
    if (str_eq(n, "stat")) { cmd_stat(); return; }
    if (str_eq(n, "sleep")) { cmd_sleep(argc, argv); return; }
    if (str_eq(n, "reboot")) { cmd_reboot(); return; }
    if (str_eq(n, "calc")) { cmd_calc(argc, argv); return; }
    if (str_eq(n, "echo")) { cmd_echo(argc, argv); return; }
    if (str_eq(n, "history")) { cmd_history(ctx); return; }
    if (str_eq(n, "cpu")) { cmd_cpu(); return; }
    if (str_eq(n, "bench")) { cmd_bench(); return; }
    if (str_eq(n, "rand")) { cmd_rand(argc, argv); return; }
    if (str_eq(n, "repeat")) {
        if (argc < 3) { write_str("usage: repeat <n> <cmd>\r\n"); return; }
        int times = atoi_(argv[1]);
        if (times <= 0) { write_str("repeat: bad count\r\n"); return; }
        if (times > 50) times = 50;
        for (int i = 0; i < times; i++) dispatch(ctx, argc - 2, argv + 2);
        return;
    }
    cmd_unknown(n);
}

void _start(void) {
    struct shell_ctx ctx;
    ctx.hcount = 0;
    ctx.hnext = 0;

    char cmd[LINE_MAX];
    char *argv[ARG_MAX];

    write_str("Eternal Firmament OS shell (ring3)\r\n");

    while (1) {
        int pos = 0;
        write_str("ef> ");

        while (1) {
            char c = read_char();

            if (c == '\r' || c == '\n') {
                write_str("\r\n");
                if (pos > 0) {
                    cmd[pos] = 0;

                    int hi = ctx.hnext;
                    int k = 0;
                    while (cmd[k] && k < LINE_MAX - 1) { ctx.hist[hi][k] = cmd[k]; k++; }
                    ctx.hist[hi][k] = 0;
                    ctx.hnext = (hi + 1) % HIST_MAX;
                    if (ctx.hcount < HIST_MAX) ctx.hcount++;

                    int argc = tokenize(cmd, argv, ARG_MAX);
                    dispatch(&ctx, argc, argv);
                }
                break;
            } else if (c == '\b' || c == 0x7F) {
                if (pos > 0) {
                    pos--;
                    write_str("\b \b");
                }
            } else if (pos < LINE_MAX - 1) {
                cmd[pos++] = c;
                write_char(c);
            }
        }
    }
}
