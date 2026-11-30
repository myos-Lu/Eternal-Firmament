#include "syscall.h"
#include "sched.h"

extern void serial_write(const char *s);
extern char keyboard_getchar(void);
extern void keyboard_set_waiter(task_t *t);
extern uint64_t mmu_virt_to_phys(uint64_t virt_addr);

#define USER_LOW  0x400000UL
#define USER_HIGH 0x800000UL

static int user_range_ok(uint64_t p, uint64_t len) {
    if (len == 0) return 1;
    if (p < USER_LOW) return 0;
    uint64_t end = p + len;
    if (end < p || end > USER_HIGH) return 0;
    uint64_t a = p;
    while (a < end) {
        if (!mmu_virt_to_phys(a)) return 0;
        a = (a & ~0xFFFUL) + 4096;
    }
    return 1;
}

static void outb_port(unsigned short port, unsigned char val) {
    __asm__ volatile ("outb %0, %1" : : "a"(val), "Nd"(port));
}

static int user_writable(uint64_t p, uint64_t len) {
    return user_range_ok(p, len);
}

static void copy_out(uint64_t dst, const void *src, uint64_t len) {
    for (uint64_t i = 0; i < len; i++) ((char *)(uintptr_t)dst)[i] = ((const char *)src)[i];
}

void syscall_handler(struct regs *r) {
    switch (r->rax) {
        case SYS_WRITE: {
            uint64_t fd = r->rdi, buf = r->rsi, len = r->rdx;
            if (fd != 1 || !user_range_ok(buf, len)) { r->rax = (uint64_t)-1; break; }
            char tmp[2];
            tmp[1] = 0;
            for (uint64_t i = 0; i < len; i++) {
                tmp[0] = ((char *)(uintptr_t)buf)[i];
                serial_write(tmp);
            }
            r->rax = len;
            break;
        }
        case SYS_READ_KEY: {
            char c = keyboard_getchar();
            if (c == 0) {
                r->rax = 0;
                keyboard_set_waiter(sched_get_current());
                task_block(r, 0);
            } else {
                r->rax = (uint64_t)c;
            }
            break;
        }
        case SYS_EXIT: {
            task_t *t = sched_get_current();
            keyboard_set_waiter(NULL);
            task_set_state(t, TASK_DEAD);
            schedule(r);
            break;
        }
        case SYS_GET_VERSION:
            serial_write("Eternal Firmament OS v0.1\r\n");
            break;
        case SYS_MARK_INTERACTIVE:
            mark_interactive(sched_get_current());
            break;
        case SYS_SLEEP:
            task_sleep(r, r->rdi);
            break;
        case SYS_TICKS:
            r->rax = sched_ticks();
            break;
        case SYS_MEMINFO: {
            uint64_t out[3];
            out[0] = (uint64_t)(pmm_total_memory() / 4096);
            out[1] = (uint64_t)(pmm_used_memory() / 4096);
            out[2] = out[0] - out[1];
            if (!user_writable(r->rdi, 24)) { r->rax = (uint64_t)-1; break; }
            copy_out(r->rdi, out, 24);
            r->rax = 0;
            break;
        }
        case SYS_PS: {
            struct task_info buf[12];
            int wanted = (int)r->rsi;
            if (wanted <= 0 || wanted > 12) wanted = 12;
            int n = sched_snapshot(buf, wanted);
            uint64_t len = (uint64_t)n * sizeof(struct task_info);
            if (!user_writable(r->rdi, len)) { r->rax = (uint64_t)-1; break; }
            copy_out(r->rdi, buf, len);
            r->rax = (uint64_t)n;
            break;
        }
        case SYS_REBOOT:
            outb_port(0x64, 0xFE);
            while (1) __asm__ volatile ("hlt");
            break;
        case SYS_STAT: {
            struct task_stat st;
            sched_task_stat(&st);
            if (!user_writable(r->rdi, sizeof(st))) { r->rax = (uint64_t)-1; break; }
            copy_out(r->rdi, &st, sizeof(st));
            r->rax = 0;
            break;
        }
        default:
            r->rax = (uint64_t)-1;
            break;
    }
}
