typedef unsigned long uint64_t;

#define SYS_WRITE     1
#define SYS_READ_KEY  31
#define SYS_EXIT      60

static long syscall3(long n, long a, long b, long c) {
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
    syscall3(SYS_WRITE, 1, (long)s, slen(s));
}

static void write_hex(uint64_t v) {
    char buf[20];
    int n = 0;
    if (v == 0) { write_str("0"); return; }
    while (v > 0 && n < 16) { buf[n++] = "0123456789abcdef"[v & 0xF]; v >>= 4; }
    char out[19];
    out[0] = '0'; out[1] = 'x';
    int m = 2;
    while (n > 0) out[m++] = buf[--n];
    out[m] = 0;
    write_str(out);
}

void _start(void) {
    uint64_t cs;
    __asm__ volatile ("mov %%cs, %0" : "=r"(cs));

    write_str("user: entered ring3, cs=");
    write_hex(cs);
    write_str("\r\n");
    write_str("user: type anything, q quits\r\n");

    while (1) {
        long c = syscall3(SYS_READ_KEY, 0, 0, 0);
        if (c == 0) continue;
        if (c == 'q') {
            write_str("\r\nuser: bye\r\n");
            syscall3(SYS_EXIT, 0, 0, 0);
        }
        char b[2];
        b[0] = (char)c;
        b[1] = 0;
        write_str(b);
    }
}
