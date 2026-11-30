typedef unsigned long uint64_t;

#define SYS_WRITE    1
#define SYS_READ_KEY 31
#define SYS_EXIT     60

static long sys3(long n, long a, long b, long c) {
    long r;
    __asm__ volatile ("int $0x80" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c) : "memory");
    return r;
}

static long slen(const char *s) {
    long n = 0;
    while (s[n]) n++;
    return n;
}

static void write_str(const char *s) {
    if (*s) sys3(SYS_WRITE, 1, (long)s, slen(s));
}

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

static void execute(const char *cmd) {
    while (*cmd == ' ') cmd++;

    if (str_eq(cmd, "ef -v")) {
        write_str("Eternal Firmament OS v0.1 (ring3)\r\n");
    } else if (str_eq(cmd, "help") || str_eq(cmd, "\\h")) {
        write_str("Available commands:\r\n");
        write_str("  ef -v      Show system version\r\n");
        write_str("  help       Show this help\r\n");
        write_str("  \\h        Alias for help\r\n");
        write_str("  exit       Leave user mode\r\n");
    } else if (str_eq(cmd, "exit")) {
        write_str("bye\r\n");
        sys3(SYS_EXIT, 0, 0, 0);
    } else {
        write_str("Unknown command.\r\n");
    }
}

void _start(void) {
    char cmd[128];
    write_str("Eternal Firmament shell (ring3)\r\n");

    while (1) {
        int pos = 0;
        write_str("ef> ");

        while (1) {
            char c = read_char();

            if (c == '\r' || c == '\n') {
                write_str("\r\n");
                if (pos > 0) {
                    cmd[pos] = '\0';
                    execute(cmd);
                }
                break;
            } else if (c == '\b' || c == 0x7F) {
                if (pos > 0) {
                    pos--;
                    write_str("\b \b");
                }
            } else if (pos < 127) {
                cmd[pos++] = c;
                write_char(c);
            }
        }
    }
}
