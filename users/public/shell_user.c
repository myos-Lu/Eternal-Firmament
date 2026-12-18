#include "build_info.h"

typedef unsigned long u64;
typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;

#define SYS_WRITE    1
#define SYS_TICKS    5
#define SYS_MEMINFO  6
#define SYS_PS       7
#define SYS_REBOOT   8
#define SYS_STAT     9
#define SYS_SLEEP    4
#define SYS_OPEN      10
#define SYS_CLOSE     11
#define SYS_READ      12
#define SYS_WRITE_FILE 13
#define SYS_LSEEK     14
#define SYS_FSTAT     15
#define SYS_READDIR   16
#define SYS_MKDIR     17
#define SYS_UNLINK    18
#define SYS_SYNC      19
#define SYS_CHDIR     20
#define SYS_GETCWD    21
#define SYS_FSINFO    22
#define SYS_RENAME    23
#define SYS_RMDIR     24
#define SYS_NETINFO   25
#define SYS_PING      26
#define SYS_ASTINFO   27
#define SYS_ASTPING   28
#define SYS_DNS       29
#define SYS_UDP       30
#define SYS_HTTP      33
#define SYS_TIME      34
#define SYS_GUI       36
#define SYS_LANG     37
#define SYS_POWEROFF 38
#define SYS_READ_KEY 31
#define SYS_EXIT     60

#define LINE_MAX   1024
#define ARG_MAX    12
#define HIST_MAX   10
#define PS_MAX     12

#define KILL_MAX 6
#define KILL_MAX_LEN 64

struct shell_ctx {
    char hist[HIST_MAX][LINE_MAX];
    int hcount;
    int hnext;
    char kills[KILL_MAX][KILL_MAX_LEN];
    int kcount;
    int knext;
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

static long sys4(long n, long a, long b, long c, long d) {
    long r;
    register long r10 __asm__("r10") = d;
    __asm__ volatile ("int $0x80" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10) : "memory");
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

#define CMD_COUNT 38

static const char kCmdName[CMD_COUNT][10] = {
    "help", "\\h", "ef", "exit",
    "ps", "mem", "uptime", "stat", "sleep", "reboot",
    "calc", "echo", "repeat", "history", "cpu", "bench", "rand",
    "ls", "cat", "write", "mkdir", "rm", "cd", "pwd", "df", "edit", "cp", "mv",
    "net", "ping", "ast", "astping", "dns", "udp" , "http", "gui",
    "shutdown", "poweroff"
};

static const char kCmdUsage[CMD_COUNT][26] = {
    "help", "\\h", "ef [option]", "exit",
    "ps", "mem", "uptime", "stat", "sleep <ms>", "reboot",
    "calc <expr>", "echo <text>", "repeat <n> <cmd>", "history", "cpu", "bench", "rand [max]",
    "ls [path]", "cat <file>", "write [-a] <file> <text>", "mkdir <dir>", "rm [-r] <path>", "cd <dir>", "pwd", "df", "edit <file>",
    "cp <src> <dst>", "mv <src> <dst>", "net", "ping <a.b.c.d>", "ast", "astping [a.b.c.d]", "dns <name>", "udp <ip> <port> <text>", "http <host> [path]", "gui",
    "shutdown", "poweroff"
};

static const char kCmdDescZh[CMD_COUNT][72] = {
    "显示本帮助", "同 help", "系统信息，见 ef -h", "退出用户态",
    "列出任务与 pillar 强度", "查看物理内存占用",
    "显示开机以来的 tick", "查看当前任务调度状态",
    "睡眠指定毫秒", "重启机器",
    "整数四则运算，例 calc 1+2*3", "原样打印文字",
    "把一条命令重复 n 次", "最近 10 条命令历史",
    "CPU 厂商与特性", "用 rdtsc 计时固定循环",
    "打印一个伪随机数",
    "列目录", "查看文件内容", "写文件，-a 追加",
    "新建目录", "删除文件", "切换目录", "显示当前路径",
    "查看文件系统块占用", "编辑文件（^S 保存 ^Q 退出）",
    "复制文件", "改名或移动",
    "查看网卡与地址", "发 ICMP echo",
    "查看 AST 安全层状态", "通过 ICMP 跑 ASTS 帧", "UDP 解析域名",
    "发 UDP 并打印回显", "TCP/HTTP 取页面", "重绘合成桌面",
    "关闭计算机（ACPI S5）", "同 shutdown"
};

static const char kCmdDesc[CMD_COUNT][72] = {
    "Show this help", "Same as help", "System info, see ef -h", "Leave user mode",
    "List tasks and pillar heights", "Show physical memory usage",
    "Show ticks since boot", "Show current task's pillar state",
    "Sleep for the given milliseconds", "Restart the machine",
    "Integer arithmetic, e.g. calc 1+2*3", "Print the given text",
    "Run a command n times", "Show last 10 commands",
    "Show CPU vendor and features", "Time a fixed loop with rdtsc",
    "Print a pseudo random number",
    "List a directory", "Print file contents", "Write text; -a appends to the file",
    "Create a directory", "Remove a file", "Change directory", "Show current path",
    "Show filesystem block usage", "Edit a file (^S save, ^Q quit)",
    "Copy a file", "Rename or move a path",
    "Show network adapter and address", "Send an ICMP echo to an address",
    "Show AST security layer status", "Round-trip an ASTS frame over ICMP", "Resolve a host name over UDP", "Send UDP and print the echo", "Fetch a page over TCP/HTTP", "Repaint the composited desktop",
    "Power the machine off (ACPI S5)", "Same as shutdown"
};

static const unsigned char kCmdGroup[CMD_COUNT] = {
    1, 1, 1, 1,
    2, 2, 2, 2, 2, 2,
    4, 4, 4, 4, 4, 4, 4, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    4, 4, 4, 4, 4, 4, 4,
    2, 2
};

static int cmd_lookup(const char *name) {
    for (int i = 0; i < CMD_COUNT; i++)
        if (str_eq(name, kCmdName[i])) return i;
    return -1;
}

static int starts_with(const char *s, const char *p) {
    while (*p) {
        if (*s != *p) return 0;
        s++; p++;
    }
    return 1;
}

static int edit_dist(const char *a, const char *b) {
    int la = 0, lb = 0;
    while (a[la] && la < 12) la++;
    while (b[lb] && lb < 12) lb++;
    int d[13][13];
    for (int i = 0; i <= la; i++) d[i][0] = i;
    for (int j = 0; j <= lb; j++) d[0][j] = j;
    for (int i = 1; i <= la; i++)
        for (int j = 1; j <= lb; j++) {
            int c = (a[i - 1] == b[j - 1]) ? 0 : 1;
            int m = d[i - 1][j] + 1;
            if (d[i][j - 1] + 1 < m) m = d[i][j - 1] + 1;
            if (d[i - 1][j - 1] + c < m) m = d[i - 1][j - 1] + c;
            d[i][j] = m;
        }
    return d[la][lb];
}

static const char *suggest_cmd(const char *s) {
    const char *best = 0;
    int bestd = 99;
    for (int i = 0; i < CMD_COUNT; i++) {
        int d = edit_dist(s, kCmdName[i]);
        if (d < bestd) { bestd = d; best = kCmdName[i]; }
    }
    int len = 0;
    while (s[len] && len < 12) len++;
    if (best && (bestd <= 2 || bestd * 3 <= len)) return best;
    return 0;
}

static void no_such_cmd(const char *what, const char *arg) {
    write_str("ef: ");
    write_str(what);
    write_str(" '");
    write_str(arg);
    write_str("'\r\n");
    const char *s = suggest_cmd(arg);
    if (s) {
        write_str("ef: did you mean '");
        write_str(s);
        write_str("'?\r\n");
    }
    write_str("ef: type 'help' for ");
    write_num(CMD_COUNT);
    write_str(" commands\r\n");
}

static int ui_lang(void) {
    long v = sys3(SYS_LANG, 0, 0, 0);
    return v == 1 ? 1 : 0;
}

static int hp_en;
static int hp_lines;

static void hp(const char *t);

static void hp_more(void) {
    write_str(hp_en ? "\r\n-- more, press any key --" : "\r\n-- 更多，按任意键继续 --");
    for (;;) {
        long c = sys3(SYS_READ_KEY, 0, 0, 0);
        if (c > 0 || c == -1) break;
        sys3(SYS_SLEEP, 30, 0, 0);
    }
    write_str("\r");
    for (int i = 0; i < 78; i++) write_str(" ");
    write_str("\r");
}

static void hp(const char *t) {
    char b[2];
    b[1] = 0;
    static int prev_nl;
    while (*t) {
        b[0] = *t++;
        write_str(b);
        if (b[0] == '\n') {
            hp_lines++;
            if (hp_lines >= 18 && prev_nl) {
                hp_more();
                hp_lines = 0;
            }
            prev_nl = 1;
        } else if (b[0] != '\r') {
            prev_nl = 0;
        }
    }
}

static void help_cmd_table(int en) {
    int last = 0;
    for (int i = 0; i < CMD_COUNT; i++) {
        if (kCmdGroup[i] != last) {
            hp("\r\n");
            last = kCmdGroup[i];
        }
        char line[30];
        int n = 0;
        line[n++] = ' '; line[n++] = ' ';
        const char *u = kCmdUsage[i];
        while (*u && n < 27) line[n++] = *u++;
        line[n] = 0;
        write_pad(line, 27);
        hp(en ? kCmdDesc[i] : kCmdDescZh[i]);
        hp("\r\n");
    }
}

static void help_zh(void) {
    hp("\r\n Eternal Firmament OS 使用说明\r\n");
    hp(" ==============================\r\n\r\n");

    hp(" 这是什么\r\n");
    hp("   一套从引导器开始自己写的 64 位 UEFI 操作系统：自己的引导器、\r\n");
    hp("   内核、调度器、文件系统、TCP/IP 协议栈、AES 加密层和窗口系统。\r\n");
    hp("   不用 Linux，不用 POSIX，没有第三方内核代码。\r\n\r\n");

    hp(" 界面怎么用\r\n");
    hp("   窗口   拖动标题栏移动，Tab 轮换焦点，底部 Dock 切换窗口。\r\n");
    hp("   关机   Dock 最右的“关机”：直接断电（ACPI S5），也可输入 shutdown。\r\n");
    hp("   终端   就是当前这个窗口，命令不区分大小写以外的任何语法糖。\r\n");
    hp("   系统   右上角面板：tick、鼠标坐标、网络、AES 自检、帧率。\r\n");
    hp("   工具箱 七页：性能 任务 磁盘 网络 系统 时间 计算器，方向键或 1-7 翻页。\r\n");
    hp("   注册表 Dock 上的“注册表”：HKLM / HKCU 键值树，可以改、可以存盘。\r\n");
    hp("   游戏    Dock 上的“游戏”：PONG，空格暂停，r 重开，方向键控制挡板。\r\n");
    hp("   语言    注册表 HKLM\\System\\Lang 改成 0（中文）或 1（英文）重启生效。\r\n\r\n");

    hp(" 能做什么\r\n");
    hp("   文件    ls cat write mkdir rmdir rm cp mv cd pwd df edit\r\n");
    hp("   进程    ps mem uptime stat sleep reboot shutdown\r\n");
    hp("   计算    calc echo repeat rand bench cpu\r\n");
    hp("   网络    net ping dns udp http\r\n");
    hp("   加密    ast astping（AES-256-GCM / ChaCha20 自检与帧往返）\r\n");
    hp("   界面    gui（整屏重绘一次）\r\n\r\n");

    hp(" 代码量\r\n");
    hp("   合计 ");
    write_num(EF_CODE_LINES);
    hp(" 行，");
    write_num(EF_CODE_FILES);
    hp(" 个源文件：引导器 ");
    write_num(EF_CODE_BOOT);
    hp(" 行，内核 ");
    write_num(EF_CODE_KERNEL);
    hp(" 行，驱动 ");
    write_num(EF_CODE_DRIVERS);
    hp(" 行，用户态 ");
    write_num(EF_CODE_USER);
    hp(" 行。\r\n\r\n");

    hp(" 命令一览\r\n");
    help_cmd_table(0);

    hp("\r\n 快捷键\r\n");
    hp("   Tab 补全，上/下 历史，Ctrl-P/N 历史，Ctrl-A/E 行首行尾，\r\n");
    hp("   Ctrl-B/F 移动，Ctrl-K 删到行尾，Ctrl-U 删到行首，Ctrl-W 删词，\r\n");
    hp("   Ctrl-Y 粘贴，Ctrl-T 交换，Ctrl-L 清屏，Ctrl-C 取消。\r\n\r\n");
    hp(" 想看某一条命令的详细用法：help <命令名>\r\n\r\n");
}

static void help_en(void) {
    hp("\r\n Eternal Firmament OS - user guide\r\n");
    hp(" =================================\r\n\r\n");

    hp(" What this is\r\n");
    hp("   A 64-bit UEFI operating system written from scratch: its own\r\n");
    hp("   bootloader, kernel, scheduler, filesystem, TCP/IP stack, AES layer\r\n");
    hp("   and window system. No Linux, no POSIX, no third-party kernel code.\r\n\r\n");

    hp(" The desktop\r\n");
    hp("   windows  drag a title bar, Tab cycles focus, dock switches windows\r\n");
    hp("   power    POWER at the right end of the dock: ACPI S5, same as shutdown\r\n");
    hp("   term     this window; the shell below\r\n");
    hp("   system   top right panel: ticks, mouse, net, AES self test, fps\r\n");
    hp("   toolbox  7 pages: PERF TASK DISK NET SYS TIME CALC, arrows or 1-7\r\n");
    hp("   regedit  REG on the dock: HKLM / HKCU key tree, editable, persists\r\n");
    hp("   game     GAME on the dock: PONG, space pause, r restart\r\n");
    hp("   language HKLM\\System\\Lang = 0 (zh) or 1 (en), then reboot\r\n\r\n");

    hp(" What you can do\r\n");
    hp("   files    ls cat write mkdir rmdir rm cp mv cd pwd df edit\r\n");
    hp("   process  ps mem uptime stat sleep reboot shutdown\r\n");
    hp("   compute  calc echo repeat rand bench cpu\r\n");
    hp("   network  net ping dns udp http\r\n");
    hp("   crypto   ast astping (AES-256-GCM / ChaCha20 self test and frames)\r\n");
    hp("   display  gui (repaint the whole desktop once)\r\n\r\n");

    hp(" Code size\r\n");
    hp("   ");
    write_num(EF_CODE_LINES);
    hp(" lines in ");
    write_num(EF_CODE_FILES);
    hp(" source files: bootloader ");
    write_num(EF_CODE_BOOT);
    hp(", kernel ");
    write_num(EF_CODE_KERNEL);
    hp(", drivers ");
    write_num(EF_CODE_DRIVERS);
    hp(", user space ");
    write_num(EF_CODE_USER);
    hp(".\r\n\r\n");

    hp(" Commands\r\n");
    help_cmd_table(1);

    hp("\r\n Keys\r\n");
    hp("   Tab complete, Up/Down history, Ctrl-P/N history, Ctrl-A/E line\r\n");
    hp("   start/end, Ctrl-B/F move, Ctrl-K kill to end, Ctrl-U kill to start,\r\n");
    hp("   Ctrl-W kill word, Ctrl-Y yank, Ctrl-T swap, Ctrl-L clear, Ctrl-C cancel\r\n\r\n");
    hp(" help <command> shows the usage line of one command\r\n\r\n");
}

static void cmd_help(int argc, char **argv) {
    int en = ui_lang();
    hp_en = en;
    hp_lines = 0;

    if (argc >= 2) {
        int i = cmd_lookup(argv[1]);
        if (i < 0) {
            no_such_cmd("no such command", argv[1]);
            return;
        }
        write_str("usage: ");
        write_str(kCmdUsage[i]);
        write_str("\r\n");
        write_str(en ? kCmdDesc[i] : kCmdDescZh[i]);
        write_str("\r\n");
        return;
    }

    if (en) help_en();
    else help_zh();
}

struct fsinfo {
    u32 total_blocks;
    u32 free_blocks;
    u32 inode_count;
    u32 free_inodes;
};


static void cmd_ps(void);
static void cmd_mem(void);
static void cmd_uptime(void);
static void cmd_cpu(void);
static void cmd_df(void);

static void ef_version(void) {
    write_str("Eternal Firmament OS v0.1 (ring3)\r\n");
}

static void cmd_rtc_line(void);

static void ef_usage(void) {
    cmd_rtc_line();
    write_str("usage: ef [option]\r\n");
    write_str("  -v  version string\r\n");
    write_str("  -h  this help\r\n");
    write_str("  -i  one-screen system info\r\n");
    write_str("  -u  uptime since boot\r\n");
    write_str("  -m  physical memory usage\r\n");
    write_str("  -t  tasks and pillar heights\r\n");
    write_str("  -c  cpu vendor and features\r\n");
    write_str("  -f  filesystem block usage\r\n");
    write_str("  -a  info, tasks and filesystem\r\n");
    write_str("  long forms: --version --help --info --uptime --mem --task --cpu --fs --all\r\n");
}

static int ef_option(const char *s) {
    if (str_eq(s, "-v") || str_eq(s, "--version") || str_eq(s, "v") || str_eq(s, "version")) return 1;
    if (str_eq(s, "-h") || str_eq(s, "--help") || str_eq(s, "h") || str_eq(s, "help")) return 2;
    if (str_eq(s, "-i") || str_eq(s, "--info") || str_eq(s, "i") || str_eq(s, "info")) return 3;
    if (str_eq(s, "-u") || str_eq(s, "--uptime") || str_eq(s, "u") || str_eq(s, "uptime")) return 4;
    if (str_eq(s, "-m") || str_eq(s, "--mem") || str_eq(s, "m") || str_eq(s, "mem")) return 5;
    if (str_eq(s, "-t") || str_eq(s, "--task") || str_eq(s, "t") || str_eq(s, "task")) return 6;
    if (str_eq(s, "-c") || str_eq(s, "--cpu") || str_eq(s, "c") || str_eq(s, "cpu")) return 7;
    if (str_eq(s, "-f") || str_eq(s, "--fs") || str_eq(s, "f") || str_eq(s, "fs")) return 8;
    if (str_eq(s, "-a") || str_eq(s, "--all") || str_eq(s, "a") || str_eq(s, "all")) return 9;
    return 0;
}

static void ef_info(void) {
    u64 mi[3];
    struct fsinfo fi;
    struct ti list[PS_MAX];
    int nt = (int)sys3(SYS_PS, (long)list, PS_MAX, 0);
    long ticks = (long)sys3(SYS_TICKS, 0, 0, 0);

    write_str("os      Eternal Firmament OS v0.1 (ring3)\r\n");

    write_str("tasks   ");
    if (nt < 0) write_str("n/a");
    else write_num((long)nt);
    write_str("\r\n");

    write_str("mem     ");
    if (sys3(SYS_MEMINFO, (long)mi, 0, 0) < 0) {
        write_str("n/a\r\n");
    } else {
        write_num((long)mi[1]);
        write_str(" / ");
        write_num((long)mi[0]);
        write_str(" pages (");
        long tenth = 0;
        if (mi[0]) tenth = (long)(mi[1] * 1000 / mi[0]);
        write_num(tenth / 10);
        write_char('.');
        write_num(tenth % 10);
        write_str("%)\r\n");
    }

    write_str("fs      ");
    if (sys3(SYS_FSINFO, (long)&fi, 0, 0) < 0) {
        write_str("n/a\r\n");
    } else {
        write_num((long)(fi.total_blocks - fi.free_blocks));
        write_str(" / ");
        write_num((long)fi.total_blocks);
        write_str(" blocks, ");
        write_num((long)fi.free_inodes);
        write_str(" inodes free\r\n");
    }

    write_str("uptime  ");
    write_num(ticks / 100);
    write_str(" s (");
    write_num(ticks);
    write_str(" ticks)\r\n");
}

static void cmd_ef(int argc, char **argv) {
    if (argc < 2) { ef_usage(); return; }

    int o = ef_option(argv[1]);
    if (o == 0) {
        write_str("ef: unknown option '");
        write_str(argv[1]);
        write_str("'\r\n");
        write_str("ef: try 'ef -h' for options\r\n");
        return;
    }
    if (argc > 2) {
        write_str("ef: unexpected argument '");
        write_str(argv[2]);
        write_str("'\r\n");
        return;
    }

    switch (o) {
    case 1: ef_version(); return;
    case 2: ef_usage(); return;
    case 3: ef_info(); return;
    case 4: cmd_uptime(); return;
    case 5: cmd_mem(); return;
    case 6: cmd_ps(); return;
    case 7: cmd_cpu(); return;
    case 8: cmd_df(); return;
    default:
        ef_info();
        cmd_ps();
        cmd_df();
        return;
    }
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

static void cmd_shutdown(void) {
    write_str(ui_lang() ? "powering off...\r\n" : "正在关闭系统...\r\n");
    sys3(SYS_POWEROFF, 0, 0, 0);
    write_str("shutdown: ACPI not available, halted\r\n");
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


struct fsde {
    u32 inode;
    u8 type;
    u8 name_len;
    u8 pad[2];
    char name[24];
} __attribute__((packed));

struct fsstat {
    u32 inode;
    u32 size;
    u32 blocks;
    u32 mtime;
    u32 type;
    u32 nlink;
};

static void cmd_pwd(void) {
    char buf[128];
    long n = sys3(SYS_GETCWD, (long)buf, 128, 0);
    if (n < 0) { write_str("pwd: failed\r\n"); return; }
    write_str(buf);
    write_str("\r\n");
}

static void cmd_cd(int argc, char **argv) {
    if (argc < 2) { write_str("usage: cd <dir>\r\n"); return; }
    long r = sys3(SYS_CHDIR, (long)argv[1], 0, 0);
    if (r < 0) { write_str("cd: no such directory: "); write_str(argv[1]); write_str("\r\n"); }
}

static void cmd_mkdir(int argc, char **argv) {
    if (argc < 2) { write_str("usage: mkdir <dir>\r\n"); return; }
    long r = sys3(SYS_MKDIR, (long)argv[1], 0, 0);
    if (r < 0) { write_str("mkdir: failed\r\n"); }
}

static void join_dir(const char *dir, const char *name, char *out);
static int rm_path(const char *path, int recursive, int depth);

static int rm_children(const char *path, int depth) {
    while (1) {
        long fd = sys3(SYS_OPEN, (long)path, 0, 0);
        if (fd < 0) return -1;

        struct fsde de[8];
        int found = 0;
        char nm[26];
        long n;
        while (!found && (n = sys3(SYS_READDIR, fd, (long)de, 8)) > 0) {
            for (int i = 0; i < n; i++) {
                if (de[i].inode == 0) continue;
                int dot = de[i].name_len == 1 && de[i].name[0] == '.';
                int dotdot = de[i].name_len == 2 && de[i].name[0] == '.' && de[i].name[1] == '.';
                if (dot || dotdot) continue;
                int k = 0;
                while (k < de[i].name_len && k < 24) { nm[k] = de[i].name[k]; k++; }
                nm[k] = 0;
                found = 1;
                break;
            }
        }
        sys3(SYS_CLOSE, fd, 0, 0);
        if (!found) return 0;

        char child[128];
        join_dir(path, nm, child);
        if (rm_path(child, 1, depth + 1) < 0) return -1;
    }
}

static int rm_path(const char *path, int recursive, int depth) {
    if (depth > 8) { write_str("rm: too deep\r\n"); return -1; }

    long fd = sys3(SYS_OPEN, (long)path, 0, 0);
    if (fd < 0) { write_str("rm: no such file: "); write_str(path); write_str("\r\n"); return -1; }

    struct fsde de[8];
    long n = sys3(SYS_READDIR, fd, (long)de, 8);
    int isdir = n > 0;
    sys3(SYS_CLOSE, fd, 0, 0);

    if (!isdir) {
        long r = sys3(SYS_UNLINK, (long)path, 0, 0);
        if (r < 0) { write_str("rm: failed: "); write_str(path); write_str("\r\n"); return -1; }
        return 0;
    }
    if (!recursive) {
        write_str("rm: ");
        write_str(path);
        write_str(" is a directory (use -r)\r\n");
        return -1;
    }
    if (rm_children(path, depth) != 0) return -1;
    long r = sys3(SYS_RMDIR, (long)path, 0, 0);
    if (r < 0) { write_str("rm: cannot remove dir: "); write_str(path); write_str("\r\n"); return -1; }
    return 0;
}

static void cmd_rm(int argc, char **argv) {
    int base = 1;
    int recursive = 0;
    if (argc >= 2 && str_eq(argv[1], "-r")) { recursive = 1; base = 2; }
    if (argc < base + 1) { write_str("usage: rm [-r] <path>\r\n"); return; }
    rm_path(argv[base], recursive, 0);
}

static void cmd_cp(int argc, char **argv) {
    if (argc < 3) { write_str("usage: cp <src> <dst>\r\n"); return; }

    long sfd = sys3(SYS_OPEN, (long)argv[1], 0, 0);
    if (sfd < 0) { write_str("cp: cannot open "); write_str(argv[1]); write_str("\r\n"); return; }

    long dfd = sys3(SYS_OPEN, (long)argv[2], 1 | 2 | 4, 0);
    if (dfd < 0) { sys3(SYS_CLOSE, sfd, 0, 0); write_str("cp: cannot create "); write_str(argv[2]); write_str("\r\n"); return; }

    char buf[512];
    long total = 0;
    while (1) {
        long n = sys3(SYS_READ, sfd, (long)buf, 512);
        if (n < 0) { sys3(SYS_CLOSE, sfd, 0, 0); sys3(SYS_CLOSE, dfd, 0, 0); write_str("cp: read failed\r\n"); return; }
        if (n == 0) break;
        long w = sys3(SYS_WRITE_FILE, dfd, (long)buf, n);
        if (w < 0) { sys3(SYS_CLOSE, sfd, 0, 0); sys3(SYS_CLOSE, dfd, 0, 0); write_str("cp: write failed\r\n"); return; }
        total += n;
    }
    sys3(SYS_CLOSE, sfd, 0, 0);
    sys3(SYS_CLOSE, dfd, 0, 0);
    sys3(SYS_SYNC, 0, 0, 0);

    write_str("copied ");
    write_num(total);
    write_str(" bytes to ");
    write_str(argv[2]);
    write_str("\r\n");
}

static void cmd_mv(int argc, char **argv) {
    if (argc < 3) { write_str("usage: mv <src> <dst>\r\n"); return; }
    long r = sys3(SYS_RENAME, (long)argv[1], (long)argv[2], 0);
    if (r < 0) {
        write_str("mv: failed (");
        write_num(-r);
        write_str(") ");
        write_str(argv[1]);
        write_str(" -> ");
        write_str(argv[2]);
        write_str("\r\n");
        return;
    }
    sys3(SYS_SYNC, 0, 0, 0);
}


static void write_hex_byte(unsigned char v) {
    char b[3];
    b[0] = (char)((v >> 4) < 10 ? '0' + (v >> 4) : 'a' + ((v >> 4) - 10));
    b[1] = (char)((v & 15) < 10 ? '0' + (v & 15) : 'a' + ((v & 15) - 10));
    b[2] = 0;
    write_str(b);
}

struct netinfo {
    unsigned char mac[6];
    unsigned char up;
    unsigned char pad;
    unsigned int ip;
    unsigned int gw;
} __attribute__((packed));

static void write_ip(unsigned int ip) {
    write_num((long)(ip & 0xFF));
    write_str(".");
    write_num((long)((ip >> 8) & 0xFF));
    write_str(".");
    write_num((long)((ip >> 16) & 0xFF));
    write_str(".");
    write_num((long)((ip >> 24) & 0xFF));
}

static void cmd_net(void) {
    struct netinfo ni;
    long r = sys3(SYS_NETINFO, (long)&ni, 0, 0);
    if (r < 0) { write_str("net: no adapter\r\n"); return; }
    write_str("mac  ");
    for (int i = 0; i < 6; i++) {
        if (i) write_str(":");
        unsigned int b = ni.mac[i];
        if (b < 16) write_str("0");
        write_hex_byte(ni.mac[i]);
    }
    write_str("\r\nlink ");
    write_str(ni.up ? "up" : "down");
    write_str("\r\nip   ");
    write_ip(ni.ip);
    write_str("\r\ngw   ");
    write_ip(ni.gw);
    write_str("\r\n");
}

static unsigned int parse_ip(const char *s) {
    unsigned int ip = 0;
    int part = 0;
    int val = 0;
    int seen = 0;
    while (*s) {
        if (*s >= '0' && *s <= '9') {
            val = val * 10 + (*s - '0');
            seen = 1;
        } else if (*s == '.') {
            if (!seen || part > 3) return 0xFFFFFFFFu;
            ip |= (unsigned int)val << (8 * part);
            part++;
            val = 0;
            seen = 0;
        } else {
            return 0xFFFFFFFFu;
        }
        s++;
    }
    if (!seen || part != 3) return 0xFFFFFFFFu;
    ip |= (unsigned int)val << 24;
    return ip;
}

static void cmd_ping(int argc, char **argv) {
    if (argc < 2) { write_str("usage: ping <a.b.c.d>\r\n"); return; }
    unsigned int ip = parse_ip(argv[1]);
    if (ip == 0xFFFFFFFFu) { write_str("ping: bad address\r\n"); return; }
    unsigned long long cyc = 0;
    long r = sys3(SYS_PING, (long)ip, (long)&cyc, 0);
    write_str("ping ");
    write_ip(ip);
    if (r == 0) {
        write_str(" ok  rtt ");
        write_num((long)cyc);
        write_str(" cycles\r\n");
    } else {
        write_str(" failed (");
        write_num(-r);
        write_str(")\r\n");
    }
}

static void cmd_udp(int argc, char **argv) {
    if (argc < 4) { write_str("usage: udp <ip> <port> <text>\r\n"); return; }
    unsigned int ip = parse_ip(argv[1]);
    if (ip == 0xFFFFFFFFu) { write_str("udp: bad address\r\n"); return; }
    int port = 0;
    const char *p = argv[2];
    while (*p >= '0' && *p <= '9') { port = port * 10 + (*p - '0'); p++; }
    if (port <= 0 || port > 65535) { write_str("udp: bad port\r\n"); return; }
    struct { unsigned int ip; unsigned short port; unsigned short len; char text[64]; } u;
    u.ip = ip; u.port = (unsigned short)port;
    int n = 0;
    for (int i = 3; i < argc; i++) {
        if (i > 3 && n < 63) u.text[n++] = ' ';
        const char *a = argv[i];
        while (*a && n < 63) u.text[n++] = *a++;
    }
    u.len = (unsigned short)n;
    long r = sys3(SYS_UDP, (long)&u, 0, 0);
    if (r < 0) { write_str("udp: no reply ("); write_num(-r); write_str(")\r\n"); return; }
    write_str("udp reply ");
    u.text[u.len < 63 ? u.len : 63] = 0;
    write_str(u.text);
    write_str("\r\n");
}

static void two(int v) {
    if (v < 10) write_str("0");
    write_num(v);
}

static void cmd_rtc_line(void) {
    struct { unsigned char sec, min, hour, day, month, year, wday; } t;
    if (sys3(SYS_TIME, (long)&t, 0, 0) != 0) return;
    write_str("  rtc  ");
    two(t.hour); write_str(":"); two(t.min); write_str(":"); two(t.sec);
    write_str("  ");
    write_str("20"); two(t.year); write_str("-"); two(t.month); write_str("-"); two(t.day);
    write_str("\r\n");
}

static void cmd_date(int argc, char **argv) {
    struct { unsigned char sec, min, hour, day, month, year, wday; } t;
    if (sys3(SYS_TIME, (long)&t, 0, 0) != 0) { write_str("date: rtc error\r\n"); return; }
    write_str("20");
    two(t.year);
    write_str("-"); two(t.month); write_str("-"); two(t.day);
    write_str(" "); two(t.hour); write_str(":"); two(t.min); write_str(":"); two(t.sec);
    write_str("\r\n");
}

static void cmd_gui(int argc, char **argv) {
    (void)argc; (void)argv;
    long g = sys3(SYS_GUI, 0, 0, 0);
    write_str("gui: rc ");
    write_num(g);
    write_str("\r\n");
}

static void cmd_http(int argc, char **argv) {
    if (argc < 2) { write_str("usage: http <host> [path]\r\n"); return; }
    char hn[48];
    int port = 80;
    int k = 0;
    while (argv[1][k] && k < 47) {
        if (argv[1][k] == ':') {
            port = 0; k++;
            while (argv[1][k] >= '0' && argv[1][k] <= '9') { port = port * 10 + (argv[1][k] - '0'); k++; }
            break;
        }
        hn[k] = argv[1][k]; k++;
    }
    hn[k] = 0;
    unsigned int ip = parse_ip(hn);
    if (ip == 0xFFFFFFFFu) {
        if (sys3(SYS_DNS, (long)hn, (long)&ip, 0) != 0) {
            write_str("http: dns failed\r\n"); return;
        }
    }
    struct { unsigned int ip; unsigned short port; unsigned short pad; char host[48]; char path[64]; } q;
    struct { int status; int len; char body[512]; } o;
    q.ip = ip; q.port = (unsigned short)port; q.pad = 0;
    for (int i = 0; i < 47; i++) {
        q.host[i] = hn[i];
        if (!q.host[i]) break;
    }
    const char *p = argc > 2 ? argv[2] : "/";
    int n = 0;
    while (p[n] && n < 63) { q.path[n] = p[n]; n++; }
    q.path[n] = 0;
    long r = sys3(SYS_HTTP, (long)&q, (long)&o, 0);
    write_str("http ");
    write_str(argv[1]);
    if (r < 0) { write_str(" failed ("); write_num(-r); write_str(")\r\n"); return; }
    write_str(" status "); write_num(o.status);
    write_str(" body "); write_num(o.len); write_str(" bytes\r\n");
    write_str(o.body);
    write_str("\r\n");
}

static void cmd_dns(int argc, char **argv) {
    if (argc < 2) { write_str("usage: dns <name>\r\n"); return; }
    unsigned int ip = 0;
    long r = sys3(SYS_DNS, (long)argv[1], (long)&ip, 0);
    write_str("dns ");
    write_str(argv[1]);
    if (r == 0) {
        write_str(" -> ");
        write_ip(ip);
        write_str("\r\n");
    } else {
        write_str(" failed (");
        write_num(-r);
        write_str(")\r\n");
    }
}

static void cmd_astping(int argc, char **argv) {
    struct netinfo ni;
    long r = sys3(SYS_NETINFO, (long)&ni, 0, 0);
    if (r < 0) { write_str("astping: no net\r\n"); return; }
    unsigned int ip = ni.gw;
    if (argc >= 2) {
        ip = parse_ip(argv[1]);
        if (ip == 0xFFFFFFFFu) { write_str("astping: bad address\r\n"); return; }
    }
    unsigned long long cyc = 0;
    r = sys4(SYS_ASTPING, (long)ip, 2, 0x41535431UL, (long)&cyc);
    write_str("astping ");
    write_ip(ip);
    if (r == 0) {
        write_str(" ok  ASTS over ICMP  level 2 trace 0x41535431  rtt ");
        write_num((long)cyc);
        write_str(" cycles\r\n");
    } else {
        write_str(" failed (");
        write_num(-r);
        write_str(")\r\n");
    }
}

static void cmd_ast(void) {
    long r = sys3(SYS_ASTINFO, 0, 0, 0);
    if (r < 0 || !(r & 0x100)) { write_str("ast: layer not ready\r\n"); return; }
    int suite = (int)(r & 0xFF);
    write_str("ast  ready  suite ");
    if (suite == 1) write_str("AES-256-GCM");
    else if (suite == 2) write_str("CHACHA20-POLY1305");
    else if (suite == 3) write_str("AES-128-GCM");
    else write_str("UNKNOWN");
    write_str("\r\nframes  12B header  v1  level guard on\r\n");
}

static void cmd_df(void) {
    struct fsinfo fi;
    long r = sys3(SYS_FSINFO, (long)&fi, 0, 0);
    if (r < 0) { write_str("df: failed\r\n"); return; }
    u32 used = fi.total_blocks - fi.free_blocks;
    write_str("blocks  total ");
    write_num((long)fi.total_blocks);
    write_str("  used ");
    write_num((long)used);
    write_str("  free ");
    write_num((long)fi.free_blocks);
    write_str("\r\n");
    write_str("inodes  total ");
    write_num((long)fi.inode_count);
    write_str("  free ");
    write_num((long)fi.free_inodes);
    write_str("\r\n");
    write_str("usage   ");
    write_num((long)fi.free_blocks / 4096);
    write_str(" MiB free of 64 MiB\r\n");
}

static void join_dir(const char *dir, const char *name, char *out) {
    int n = 0;
    int simple = dir[0] == '.' && dir[1] == 0;
    if (!simple) {
        while (dir[n] && n < 100) { out[n] = dir[n]; n++; }
        if (n > 0 && out[n - 1] != '/') out[n++] = '/';
    }
    int k = 0;
    while (name[k] && n < 126) out[n++] = name[k++];
    out[n] = 0;
}

static void cmd_ls(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : ".";
    long fd = sys3(SYS_OPEN, (long)path, 0, 0);
    if (fd < 0) { write_str("ls: cannot open "); write_str(path); write_str("\r\n"); return; }

    struct fsde de[8];
    while (1) {
        long n = sys3(SYS_READDIR, fd, (long)de, 8);
        if (n <= 0) break;
        for (int i = 0; i < n; i++) {
            char name[26];
            int k = 0;
            while (k < de[i].name_len && k < 24) { name[k] = de[i].name[k]; k++; }
            name[k] = 0;

            if (de[i].type == 2) write_str("d  ");
            else write_str("f  ");
            write_pad(name, 20);

            char full[128];
            join_dir(path, name, full);
            struct fsstat st;
            if (sys3(SYS_FSTAT, (long)full, (long)&st, 0) == 0 && de[i].type == 1) {
                write_num((long)st.size);
                write_str(" B");
            }
            write_str("\r\n");
        }
    }
    sys3(SYS_CLOSE, fd, 0, 0);
}

static void cmd_cat(int argc, char **argv) {
    if (argc < 2) { write_str("usage: cat <file>\r\n"); return; }
    long fd = sys3(SYS_OPEN, (long)argv[1], 0, 0);
    if (fd < 0) { write_str("cat: cannot open "); write_str(argv[1]); write_str("\r\n"); return; }

    char buf[256];
    while (1) {
        long n = sys3(SYS_READ, fd, (long)buf, 256);
        if (n <= 0) break;
        sys3(SYS_WRITE, 1, (long)buf, n);
    }
    sys3(SYS_CLOSE, fd, 0, 0);
    write_str("\r\n");
}

static void cmd_write(int argc, char **argv) {
    int base = 1;
    int append = 0;
    if (argc >= 2 && str_eq(argv[1], "-a")) { append = 1; base = 2; }
    if (argc < base + 2) {
        write_str("usage: write [-a] <file> <text>\r\n");
        return;
    }

    char text[LINE_MAX];
    int n = 0;
    for (int i = base + 1; i < argc; i++) {
        if (i > base + 1 && n < LINE_MAX - 2) text[n++] = ' ';
        const char *a = argv[i];
        while (*a && n < LINE_MAX - 2) text[n++] = *a++;
    }
    text[n++] = '\n';
    text[n] = 0;

    int flags = append ? (1 | 2) : (1 | 2 | 4);
    long fd = sys3(SYS_OPEN, (long)argv[base], flags, 0);
    if (fd < 0) { write_str("write: cannot create "); write_str(argv[base]); write_str("\r\n"); return; }

    if (append) sys3(SYS_LSEEK, fd, 0, 2);

    long w = sys3(SYS_WRITE_FILE, fd, (long)text, n);
    sys3(SYS_CLOSE, fd, 0, 0);
    sys3(SYS_SYNC, 0, 0, 0);
    if (w < 0) { write_str("write: failed\r\n"); return; }
    write_str("wrote ");
    write_num(w);
    write_str(" bytes to ");
    write_str(argv[base]);
    write_str("\r\n");
}


#define ED_MAX   4096
#define ED_ROWS  18
#define ED_COLS  38

static int ed_line_start(const char *b, int pos) {
    while (pos > 0 && b[pos - 1] != '\n') pos--;
    return pos;
}

static int ed_line_no(const char *b, int pos) {
    int n = 1;
    for (int i = 0; i < pos; i++) if (b[i] == '\n') n++;
    return n;
}

static int ed_line_end(const char *b, int len, int start) {
    int i = start;
    while (i < len && b[i] != '\n') i++;
    return i;
}

static void ed_cup(int row, int col) {
    write_str("\x1b[");
    write_num((long)row);
    write_str(";");
    write_num((long)col);
    write_str("H");
}

static void ed_render(char *b, int len, int pos, int *top, int *hsc,
                      const char *name, int dirty) {
    int lstart = ed_line_start(b, pos);
    int line = ed_line_no(b, pos);

    if (lstart < *top) *top = lstart;
    int rows = 0;
    int t = *top;
    while (t < lstart) {
        int e = ed_line_end(b, len, t);
        t = (e < len) ? e + 1 : len;
        rows++;
    }
    if (rows >= ED_ROWS) {
        while (rows >= ED_ROWS) {
            int e = ed_line_end(b, len, *top);
            int nt = (e < len) ? e + 1 : len;
            int dd = nt - *top;
            *top = nt;
            rows--;
            (void)dd;
        }
    }

    int col = pos - lstart;
    if (col < *hsc) *hsc = col;
    if (col >= *hsc + ED_COLS) *hsc = col - ED_COLS + 1;

    write_str("\x1b[2J\x1b[H");
    ed_cup(1, 1);
    write_str(" edit ");
    write_str(name);
    write_str(dirty ? " *" : "");

    int row = 2;
    int i = *top;
    while (row < 2 + ED_ROWS && i <= len) {
        ed_cup(row, 1);
        int e = ed_line_end(b, len, i);
        int from = i + *hsc;
        if (from > e) from = e;
        int to = e;
        if (to > i + *hsc + ED_COLS) to = i + *hsc + ED_COLS;
        for (int k = from; k < to; k++) write_char(b[k]);
        if (to < e) write_str("~");
        if (e >= len) break;
        i = e + 1;
        row++;
    }
    while (row < 2 + ED_ROWS) { ed_cup(row, 1); write_str("~"); row++; }

    ed_cup(1 + ED_ROWS, 1);
    write_str("L");
    write_num((long)line);
    write_str(" C");
    write_num((long)(col + 1));
    write_str("  ");
    write_num((long)len);
    write_str(" B  ^S save  ^Q quit");

    ed_cup(2 + rows, 1 + col - *hsc);
}

static void cmd_edit(int argc, char **argv) {
    if (argc < 2) { write_str("usage: edit <file>\r\n"); return; }

    char b[ED_MAX];
    int len = 0;
    long fd = sys3(SYS_OPEN, (long)argv[1], 0, 0);
    if (fd >= 0) {
        char tmp[512];
        while (1) {
            long n = sys3(SYS_READ, fd, (long)tmp, 512);
            if (n <= 0) break;
            for (int i = 0; i < n && len < ED_MAX - 1; i++) b[len++] = tmp[i];
        }
        sys3(SYS_CLOSE, fd, 0, 0);
    }

    int pos = 0, top = 0, hsc = 0, dirty = 0;
    int quit_armed = 0;

    write_str("\x1b[2J\x1b[H");
    ed_render(b, len, pos, &top, &hsc, argv[1], dirty);

    while (1) {
        char c = read_char();
        if (c == 0x1B) {
            char a = read_char();
            char d = read_char();
            if (a != '[') continue;
            int lstart = ed_line_start(b, pos);
            int e = ed_line_end(b, len, lstart);
            if (d == 'A' && lstart > 0) {
                int p = ed_line_start(b, lstart - 1);
                int pe = ed_line_end(b, len, p);
                int col = pos - lstart;
                int nc = p + (col <= pe - p ? col : pe - p);
                pos = nc;
            } else if (d == 'B' && e < len) {
                int p = e + 1;
                int pe = ed_line_end(b, len, p);
                int col = pos - lstart;
                pos = p + (col <= pe - p ? col : pe - p);
            } else if (d == 'C' && pos < len) {
                pos++;
            } else if (d == 'D' && pos > 0) {
                pos--;
            } else if (d == 'H') {
                pos = lstart;
            } else if (d == 'F') {
                pos = e;
            } else if (d == '3') {
                read_char();
                if (pos < len) {
                    for (int i = pos; i < len - 1; i++) b[i] = b[i + 1];
                    len--;
                    dirty = 1;
                }
            }
        } else if (c == 0x13) {
            long ofd = sys3(SYS_OPEN, (long)argv[1], 1 | 2 | 4, 0);
            if (ofd < 0) {
                write_str("\x1b[2J\x1b[Hcannot open for write; press any key");
                read_char();
                continue;
            }
            long w = 0;
            if (len > 0) w = sys3(SYS_WRITE_FILE, ofd, (long)b, len);
            sys3(SYS_CLOSE, ofd, 0, 0);
            sys3(SYS_SYNC, 0, 0, 0);
            if (w < 0) {
                write_str("\x1b[2J\x1b[Hwrite failed; press any key");
                read_char();
            } else {
                dirty = 0;
            }
        } else if (c == 0x11) {
            if (dirty && !quit_armed) {
                quit_armed = 1;
                ed_cup(1 + ED_ROWS, 1);
                write_str("unsaved, ^Q again to discard ");
                continue;
            }
            break;
        } else if (c == 0x0C) {
        } else if (c == '\r' || c == '\n') {
            if (len < ED_MAX - 1) {
                for (int i = len; i > pos; i--) b[i] = b[i - 1];
                b[pos] = '\n';
                len++;
                pos++;
                dirty = 1;
            }
        } else if (c == '\b' || c == 0x7F) {
            if (pos > 0) {
                for (int i = pos - 1; i < len - 1; i++) b[i] = b[i + 1];
                len--;
                pos--;
                dirty = 1;
            }
        } else if (c >= ' ' && c < 0x7F) {
            if (len < ED_MAX - 1) {
                for (int i = len; i > pos; i--) b[i] = b[i - 1];
                b[pos] = c;
                len++;
                pos++;
                dirty = 1;
            }
        }
        quit_armed = 0;
        ed_render(b, len, pos, &top, &hsc, argv[1], dirty);
    }

    write_str("\x1b[2J\x1b[H");
    write_str(dirty ? "edit: quit without saving\r\n" : "edit: saved ");
    write_str(argv[1]);
    write_str("\r\n");
}

static void dispatch(struct shell_ctx *ctx, int argc, char **argv) {
    if (argc == 0) return;

    switch (cmd_lookup(argv[0])) {
    case 0: cmd_help(argc, argv); return;
    case 1: cmd_help(argc, argv); return;
    case 2: cmd_ef(argc, argv); return;
    case 3: write_str("bye\r\n"); sys3(SYS_EXIT, 0, 0, 0); return;
    case 4: cmd_ps(); return;
    case 5: cmd_mem(); return;
    case 6: cmd_uptime(); return;
    case 7: cmd_stat(); return;
    case 8: cmd_sleep(argc, argv); return;
    case 9: cmd_reboot(); return;
    case 10: cmd_calc(argc, argv); return;
    case 11: cmd_echo(argc, argv); return;
    case 12:
        if (argc < 3) { write_str("usage: repeat <n> <cmd>\r\n"); return; }
        int times = atoi_(argv[1]);
        if (times <= 0) { write_str("repeat: bad count\r\n"); return; }
        if (times > 50) times = 50;
        for (int i = 0; i < times; i++) dispatch(ctx, argc - 2, argv + 2);
        return;
    case 13: cmd_history(ctx); return;
    case 14: cmd_cpu(); return;
    case 15: cmd_bench(); return;
    case 16: cmd_rand(argc, argv); return;
    case 17: cmd_ls(argc, argv); return;
    case 18: cmd_cat(argc, argv); return;
    case 19: cmd_write(argc, argv); return;
    case 20: cmd_mkdir(argc, argv); return;
    case 21: cmd_rm(argc, argv); return;
    case 22: cmd_cd(argc, argv); return;
    case 23: cmd_pwd(); return;
    case 24: cmd_df(); return;
    case 25: cmd_edit(argc, argv); return;
    case 26: cmd_cp(argc, argv); return;
    case 27: cmd_mv(argc, argv); return;
    case 28: cmd_net(); return;
    case 29: cmd_ping(argc, argv); return;
    case 30: cmd_ast(); return;
    case 31: cmd_astping(argc, argv); return;
    case 32: cmd_dns(argc, argv); return;
    case 33: cmd_udp(argc, argv); return;
    case 34: cmd_http(argc, argv); return;
    case 35: cmd_gui(argc, argv); return;
    case 36: cmd_shutdown(); return;
    case 37: cmd_shutdown(); return;
    default:
        no_such_cmd("unknown command", argv[0]);
        return;
    }
}

#define ECHO_W 30

static void redraw(const char *line, int len, int cur) {
    write_str("\r");
    write_str("\x1b[K");
    write_str("ef> ");

    int start = 0;
    if (cur > ECHO_W - 6) start = cur - (ECHO_W - 6);
    int end = start + ECHO_W;
    if (end > len) end = len;

    if (start > 0) write_char('<');
    for (int i = start; i < end; i++) write_char(line[i]);
    if (end < len) write_char('>');

    int back = end - cur;
    if (end < len) back++;
    if (back > 0) {
        write_str("\x1b[");
        write_num((long)back);
        write_str("D");
    }
}

static const char *hist_at(struct shell_ctx *ctx, int i) {
    int idx = ctx->hnext - ctx->hcount + i;
    while (idx < 0) idx += HIST_MAX;
    return ctx->hist[idx % HIST_MAX];
}

static int line_take(char *cmd, const char *src) {
    int n = 0;
    while (src[n] && n < LINE_MAX - 1) { cmd[n] = src[n]; n++; }
    cmd[n] = 0;
    return n;
}

static int path_complete(char *cmd, int len, int tstart) {
    char dpart[128];
    char pre[26];
    int dn = 0, pn = 0;
    int slash = -1;
    for (int i = tstart; i < len; i++) if (cmd[i] == '/') slash = i;

    if (slash >= 0) {
        for (int i = tstart; i <= slash; i++) dpart[dn++] = cmd[i];
        dpart[dn] = 0;
    } else {
        dpart[0] = '.';
        dpart[1] = 0;
        dn = 1;
    }
    for (int i = slash + 1; i < len; i++) pre[pn++] = cmd[i];
    pre[pn] = 0;

    long fd = sys3(SYS_OPEN, (long)dpart, 0, 0);
    if (fd < 0) return len;

    struct fsde de[8];
    char hits[8][26];
    int dirs[8];
    int nh = 0;
    long n;
    while ((n = sys3(SYS_READDIR, fd, (long)de, 8)) > 0) {
        for (int i = 0; i < n && nh < 8; i++) {
            if (de[i].inode == 0) continue;
            int dot = de[i].name_len == 1 && de[i].name[0] == '.';
            int dotdot = de[i].name_len == 2 && de[i].name[0] == '.' && de[i].name[1] == '.';
            if (dot || dotdot) continue;
            char nm[26];
            int k = 0;
            while (k < de[i].name_len && k < 24) { nm[k] = de[i].name[k]; k++; }
            nm[k] = 0;
            if (!starts_with(nm, pre)) continue;
            int j = 0;
            while (nm[j]) { hits[nh][j] = nm[j]; j++; }
            hits[nh][j] = 0;
            dirs[nh] = de[i].type == 2;
            nh++;
        }
    }
    sys3(SYS_CLOSE, fd, 0, 0);

    if (nh == 1) {
        int at = (slash >= 0) ? slash + 1 : tstart;
        int nn = 0;
        while (hits[0][nn] && at + nn < LINE_MAX - 2) { cmd[at + nn] = hits[0][nn]; nn++; }
        at += nn;
        if (dirs[0] && at < LINE_MAX - 2) { cmd[at++] = '/'; }
        cmd[at] = 0;
        return at;
    }
    if (nh > 1) {
        write_str("\r\n");
        for (int i = 0; i < nh; i++) {
            write_str("  ");
            write_str(hits[i]);
            if (dirs[i]) write_str("/");
            write_str("\r\n");
        }
    }
    return len;
}

static int complete(char *cmd, int pos) {
    int tstart = pos;
    while (tstart > 0 && cmd[tstart - 1] != ' ') tstart--;

    int first = tstart == 0;
    int has_slash = 0;
    for (int i = tstart; i < pos; i++) if (cmd[i] == '/') has_slash = 1;

    if (!first || has_slash) return path_complete(cmd, pos, tstart);

    char save = cmd[pos];
    cmd[pos] = 0;

    int hits = 0, only = -1;
    for (int i = 0; i < CMD_COUNT; i++) {
        if (starts_with(kCmdName[i], cmd)) { hits++; only = i; }
    }

    if (hits == 1) {
        int n = line_take(cmd, kCmdName[only]);
        cmd[n++] = ' ';
        cmd[n] = 0;
        return n;
    }

    if (hits > 1) {
        write_str("\r\n");
        for (int i = 0; i < CMD_COUNT; i++) {
            if (!starts_with(kCmdName[i], cmd)) continue;
            write_str("  ");
            write_str(kCmdName[i]);
            write_str("\r\n");
        }
    }

    cmd[pos] = save;
    return pos;
}

static void hist_prev(struct shell_ctx *ctx, char *cmd, int *len, int *cur, int *hview) {
    if (ctx->hcount == 0) return;
    if (*hview < 0) *hview = ctx->hcount - 1;
    else if (*hview > 0) (*hview)--;
    *len = line_take(cmd, hist_at(ctx, *hview));
    *cur = *len;
    redraw(cmd, *len, *cur);
}

static void hist_next(struct shell_ctx *ctx, char *cmd, int *len, int *cur, int *hview) {
    if (*hview < 0) return;
    (*hview)++;
    if (*hview >= ctx->hcount) { *hview = -1; *len = 0; cmd[0] = 0; }
    else *len = line_take(cmd, hist_at(ctx, *hview));
    *cur = *len;
    redraw(cmd, *len, *cur);
}

static void kill_push(struct shell_ctx *ctx, const char *text) {
    if (!text || !text[0]) return;
    char *dst = ctx->kills[ctx->knext];
    int n = 0;
    while (text[n] && n < KILL_MAX_LEN - 1) { dst[n] = text[n]; n++; }
    dst[n] = 0;
    ctx->knext = (ctx->knext + 1) % KILL_MAX;
    if (ctx->kcount < KILL_MAX) ctx->kcount++;
}

static const char *kill_top(struct shell_ctx *ctx, int back) {
    if (ctx->kcount == 0) return 0;
    int idx = ctx->knext - 1 - back;
    while (idx < 0) idx += KILL_MAX;
    return ctx->kills[idx % KILL_MAX];
}

static void del_at(char *cmd, int *len, int *cur, int at) {
    for (int i = at; i < *len - 1; i++) cmd[i] = cmd[i + 1];
    (*len)--;
    cmd[*len] = 0;
    if (*cur > *len) *cur = *len;
}

void _start(void) {
    struct shell_ctx ctx;
    ctx.hcount = 0;
    ctx.hnext = 0;
    ctx.kcount = 0;
    ctx.knext = 0;

    char cmd[LINE_MAX];
    char *argv[ARG_MAX];

    write_str("Eternal Firmament OS shell (ring3)\r\n");

    while (1) {
        int len = 0;
        int cur = 0;
        int hview = -1;
        int last_yank = 0;
        int yank_pos = 0;
        int yank_start = 0;
        int yank_len = 0;
        char kbuf[LINE_MAX];
        cmd[0] = 0;
        write_str("ef> ");

        while (1) {
            char c = read_char();
            if (c != 0x19) last_yank = 0;

            if (c == 0x1B) {
                char a = read_char();
                char b = read_char();
                if (a != '[') continue;

                if (b == 'A') hist_prev(&ctx, cmd, &len, &cur, &hview);
                else if (b == 'B') hist_next(&ctx, cmd, &len, &cur, &hview);
                else if (b == 'D') { if (cur > 0) { cur--; write_str("\x1b[D"); } }
                else if (b == 'C') { if (cur < len) { cur++; write_str("\x1b[C"); } }
                else if (b == 'H') { cur = 0; redraw(cmd, len, cur); }
                else if (b == 'F') { cur = len; redraw(cmd, len, cur); }
                else if (b == '3') {
                    char tilde = read_char();
                    if (tilde == '~' && cur < len) { del_at(cmd, &len, &cur, cur); redraw(cmd, len, cur); }
                }
                continue;
            }

            if (c == 0x01) { cur = 0; redraw(cmd, len, cur); continue; }
            if (c == 0x05) { cur = len; redraw(cmd, len, cur); continue; }
            if (c == 0x02) { if (cur > 0) { cur--; write_str("\x1b[D"); } continue; }
            if (c == 0x06) { if (cur < len) { cur++; write_str("\x1b[C"); } continue; }
            if (c == 0x04) { if (cur < len) { del_at(cmd, &len, &cur, cur); redraw(cmd, len, cur); } continue; }
            if (c == 0x0B) {
                int n = 0;
                while (cur + n < len && n < LINE_MAX - 1) { kbuf[n] = cmd[cur + n]; n++; }
                kbuf[n] = 0;
                kill_push(&ctx, kbuf);
                len = cur;
                cmd[len] = 0;
                redraw(cmd, len, cur);
                continue;
            }
            if (c == 0x15) {
                int n = 0;
                while (n < len && n < LINE_MAX - 1) { kbuf[n] = cmd[n]; n++; }
                kbuf[n] = 0;
                kill_push(&ctx, kbuf);
                len = 0;
                cur = 0;
                cmd[0] = 0;
                redraw(cmd, len, cur);
                continue;
            }
            if (c == 0x17) {
                int at = cur;
                while (at > 0 && cmd[at - 1] == ' ') at--;
                while (at > 0 && cmd[at - 1] != ' ') at--;
                int n = 0;
                while (at + n < cur && n < LINE_MAX - 1) { kbuf[n] = cmd[at + n]; n++; }
                kbuf[n] = 0;
                kill_push(&ctx, kbuf);
                while (cur > at) { del_at(cmd, &len, &cur, at); }
                redraw(cmd, len, cur);
                continue;
            }
            if (c == 0x19) {
                const char *k;
                if (last_yank) {
                    for (int i = 0; i < yank_len; i++) del_at(cmd, &len, &cur, yank_start);
                    yank_pos++;
                    k = kill_top(&ctx, yank_pos);
                    if (!k) { yank_pos = 0; k = kill_top(&ctx, 0); }
                } else {
                    yank_pos = 0;
                    k = kill_top(&ctx, 0);
                }
                if (k && k[0]) {
                    yank_start = cur;
                    yank_len = 0;
                    while (k[yank_len] && len < LINE_MAX - 1) {
                        for (int i = len; i > cur; i--) cmd[i] = cmd[i - 1];
                        cmd[cur] = k[yank_len];
                        len++;
                        cur++;
                        yank_len++;
                    }
                    cmd[len] = 0;
                    redraw(cmd, len, cur);
                    last_yank = 1;
                }
                continue;
            }
            if (c == 0x0C) { write_str("\x1b[2J\x1b[H"); redraw(cmd, len, cur); continue; }
            if (c == 0x03) { len = 0; cur = 0; cmd[0] = 0; write_str("^C"); redraw(cmd, len, cur); continue; }
            if (c == 0x10) { hist_prev(&ctx, cmd, &len, &cur, &hview); continue; }
            if (c == 0x0E) { hist_next(&ctx, cmd, &len, &cur, &hview); continue; }
            if (c == 0x14) {
                if (len >= 2 && cur > 0) {
                    int j = (cur == len) ? len - 2 : cur - 1;
                    char t = cmd[j];
                    cmd[j] = cmd[j + 1];
                    cmd[j + 1] = t;
                    if (cur < len) cur++;
                    redraw(cmd, len, cur);
                }
                continue;
            }

            if (c == '\t') {
                if (cur == len) {
                    len = complete(cmd, len);
                    cur = len;
                    redraw(cmd, len, cur);
                }
                continue;
            }

            if (c == '\r' || c == '\n') {
                write_str("\r\n");
                if (len > 0) {
                    cmd[len] = 0;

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
                if (cur > 0) {
                    del_at(cmd, &len, &cur, cur - 1);
                    if (cur == len && len < ECHO_W) write_str("\b\x1b[K");
                    else redraw(cmd, len, cur);
                }
            } else if (c >= ' ' && len < LINE_MAX - 1) {
                for (int i = len; i > cur; i--) cmd[i] = cmd[i - 1];
                cmd[cur] = c;
                len++;
                cur++;
                cmd[len] = 0;
                if (cur == len) write_char(c);
                else redraw(cmd, len, cur);
            }
        }
    }
}
