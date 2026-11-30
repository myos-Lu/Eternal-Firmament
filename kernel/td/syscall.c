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
            task_sleep(r, r->rbx);
            break;
        default:
            r->rax = (uint64_t)-1;
            break;
    }
}
