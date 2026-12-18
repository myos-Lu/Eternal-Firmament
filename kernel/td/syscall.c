#include "syscall.h"
#include "i18n.h"
extern void power_off(void);
extern void power_reboot_acpi(void);
#include "rtc.h"
#include "sched.h"
#include "vfs.h"
#include "net.h"
#include "ast.h"

extern void serial_write(const char *s);
extern char keyboard_getchar(void);
extern char serial_input_getchar(void);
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


static int copy_str_in(uint64_t p, char *dst, int max) {
    for (int i = 0; i < max; i++) {
        if (!user_range_ok(p + (uint64_t)i, 1)) return -1;
        char c = ((char *)(uintptr_t)(p + (uint64_t)i))[0];
        dst[i] = c;
        if (!c) return 0;
    }
    dst[max - 1] = 0;
    return 0;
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
            if (c == 0) c = serial_input_getchar();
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
            power_reboot_acpi();
            break;
        case SYS_STAT: {
            struct task_stat st;
            sched_task_stat(&st);
            if (!user_writable(r->rdi, sizeof(st))) { r->rax = (uint64_t)-1; break; }
            copy_out(r->rdi, &st, sizeof(st));
            r->rax = 0;
            break;
        }
        case SYS_OPEN: {
            char path[128];
            if (copy_str_in(r->rdi, path, (int)sizeof(path)) != 0) { r->rax = (uint64_t)-1; break; }
            int fd = -1;
            int rc = vfs_open(sched_get_current(), path, (int)r->rsi, &fd);
            r->rax = rc != 0 ? (uint64_t)rc : (uint64_t)fd;
            break;
        }
        case SYS_CLOSE: {
            r->rax = (uint64_t)vfs_close(sched_get_current(), (int)r->rdi);
            break;
        }
        case SYS_READ: {
            if (!user_writable(r->rsi, r->rdx)) { r->rax = (uint64_t)-1; break; }
            uint32_t done = 0;
            int rc = vfs_read(sched_get_current(), (int)r->rdi, (void *)(uintptr_t)r->rsi, (uint32_t)r->rdx, &done);
            r->rax = rc != 0 ? (uint64_t)rc : (uint64_t)done;
            break;
        }
        case SYS_WRITE_FILE: {
            if (!user_range_ok(r->rsi, r->rdx)) { r->rax = (uint64_t)-1; break; }
            int rc = vfs_write(sched_get_current(), (int)r->rdi, (const void *)(uintptr_t)r->rsi, (uint32_t)r->rdx);
            r->rax = rc != 0 ? (uint64_t)rc : r->rdx;
            break;
        }
        case SYS_LSEEK: {
            r->rax = (uint64_t)vfs_lseek(sched_get_current(), (int)r->rdi, (long)r->rsi, (int)r->rdx);
            break;
        }
        case SYS_FSTAT: {
            char path[128];
            struct efs_stat st;
            if (copy_str_in(r->rdi, path, (int)sizeof(path)) != 0) { r->rax = (uint64_t)-1; break; }
            if (!user_writable(r->rsi, sizeof(st))) { r->rax = (uint64_t)-1; break; }
            int rc = vfs_stat_path(sched_get_current(), path, &st);
            if (rc == 0) copy_out(r->rsi, &st, sizeof(st));
            r->rax = (uint64_t)rc;
            break;
        }
        case SYS_READDIR: {
            if (!user_writable(r->rsi, r->rdx * sizeof(struct efs_dirent))) { r->rax = (uint64_t)-1; break; }
            struct efs_dirent tmp[16];
            int max = (int)r->rdx;
            if (max > 16) max = 16;
            int n = vfs_readdir(sched_get_current(), (int)r->rdi, tmp, max);
            if (n > 0) copy_out(r->rsi, tmp, (uint64_t)n * sizeof(struct efs_dirent));
            r->rax = (uint64_t)n;
            break;
        }
        case SYS_MKDIR: {
            char path[128];
            if (copy_str_in(r->rdi, path, (int)sizeof(path)) != 0) { r->rax = (uint64_t)-1; break; }
            r->rax = (uint64_t)vfs_mkdir(sched_get_current(), path);
            break;
        }
        case SYS_UNLINK: {
            char path[128];
            if (copy_str_in(r->rdi, path, (int)sizeof(path)) != 0) { r->rax = (uint64_t)-1; break; }
            r->rax = (uint64_t)vfs_unlink(sched_get_current(), path);
            break;
        }

        case SYS_RENAME: {
            char oldp[128], newp[128];
            if (copy_str_in(r->rdi, oldp, (int)sizeof(oldp)) != 0 ||
                copy_str_in(r->rsi, newp, (int)sizeof(newp)) != 0) {
                r->rax = (uint64_t)-1;
                break;
            }
            r->rax = (uint64_t)vfs_rename(sched_get_current(), oldp, newp);
            break;
        }
        case SYS_RMDIR: {
            char path[128];
            if (copy_str_in(r->rdi, path, (int)sizeof(path)) != 0) {
                r->rax = (uint64_t)-1;
                break;
            }
            r->rax = (uint64_t)vfs_rmdir(sched_get_current(), path);
            break;
        }
        case SYS_NETINFO: {
            struct net_info ni;
            if (!user_writable(r->rdi, sizeof(ni))) { r->rax = (uint64_t)-1; break; }
            net_mac(ni.mac);
            ni.up = (uint8_t)net_up();
            ni.pad = 0;
            ni.ip = net_ip();
            ni.gw = net_gateway();
            copy_out(r->rdi, &ni, sizeof(ni));
            r->rax = 0;
            break;
        }
        case SYS_PING: {
            uint64_t cyc = 0;
            if (r->rsi && !user_writable(r->rsi, sizeof(cyc))) { r->rax = (uint64_t)-1; break; }
            int rc = net_ping((uint32_t)r->rdi, &cyc);
            if (rc == 0 && r->rsi) copy_out(r->rsi, &cyc, sizeof(cyc));
            r->rax = (uint64_t)rc;
            break;
        }
        case SYS_UDP: {
            struct { uint32_t ip; uint16_t port; uint16_t len; char text[64]; } u;
            if (!user_writable(r->rdi, sizeof(u))) { r->rax = (uint64_t)-1; break; }
            for (unsigned i = 0; i < sizeof(u); i++) ((char *)&u)[i] = ((char *)(uintptr_t)r->rdi)[i];
            if (u.len > 63) u.len = 63;
            int rc = net_udp_send(u.ip, 40000, u.port, (uint8_t *)u.text, (int)u.len);
            if (rc != 0) { r->rax = (uint64_t)rc; break; }
            uint8_t rep[64];
            int n = net_udp_recv(40000, rep, 63, 400);
            if (n < 0) { r->rax = (uint64_t)n; break; }
            u.len = (uint16_t)n;
            for (int i = 0; i < n; i++) u.text[i] = (char)rep[i];
            copy_out(r->rdi, &u, sizeof(u));
            r->rax = (uint64_t)n;
            break;
        }
        case SYS_GUI: {
            extern void wm_force_render(void);
            wm_force_render();
            r->rax = 0;
            break;
        }
        case SYS_TIME: {
            struct rtc_time t;
            if (!user_writable(r->rdi, sizeof(t))) { r->rax = (uint64_t)-1; break; }
            rtc_read(&t);
            copy_out(r->rdi, &t, sizeof(t));
            r->rax = 0;
            break;
        }
        case SYS_HTTP: {
            static struct { uint32_t ip; uint16_t port; uint16_t pad; char host[48]; char path[64]; } q;
            static struct { int status; int len; char body[512]; } o;
            if (!user_writable(r->rdi, sizeof(q)) || !user_writable(r->rsi, sizeof(o))) { r->rax = (uint64_t)-1; break; }
            for (unsigned i = 0; i < sizeof(q); i++) ((char *)&q)[i] = ((char *)(uintptr_t)r->rdi)[i];
            q.host[47] = 0; q.path[63] = 0;
            int st = 0;
            int n = net_http_get(q.ip, q.port, q.host, q.path, o.body, 511, &st);
            o.status = st;
            o.len = n < 0 ? 0 : n;
            if (o.len > 511) o.len = 511;
            o.body[o.len] = 0;
            copy_out(r->rsi, &o, sizeof(o));
            r->rax = (uint64_t)n;
            break;
        }
        case SYS_DNS: {
            char name[128];
            if (copy_str_in(r->rdi, name, (int)sizeof(name)) != 0) { r->rax = (uint64_t)-1; break; }
            if (r->rsi && !user_writable(r->rsi, 4)) { r->rax = (uint64_t)-1; break; }
            uint32_t ip = 0;
            int rc = net_dns_a(name, &ip);
            if (rc == 0 && r->rsi) {
                uint32_t o = ip;
                copy_out(r->rsi, &o, 4);
            }
            r->rax = (uint64_t)rc;
            break;
        }
        case SYS_ASTPING: {
            uint64_t cyc = 0;
            int rc = net_ast_probe((uint32_t)r->rdi, (uint8_t)r->rsi, (uint32_t)r->rdx, &cyc);
            if (rc == 0 && r->r10) {
                struct { uint64_t cyc; } o;
                o.cyc = cyc;
                copy_out(r->r10, &o, sizeof(o));
            }
            r->rax = (uint64_t)rc;
            break;
        }
        case SYS_ASTINFO: {
            r->rax = (uint64_t)((ast_ready() ? 0x100u : 0u) | (uint32_t)(ast_last_suite() & 0xFF));
            break;
        }
        case SYS_POWEROFF:
            power_off();
            r->rax = 0;
            break;
        case SYS_LANG:
            r->rax = (uint64_t)i18n_lang();
            break;
        case SYS_SYNC:
            r->rax = (uint64_t)vfs_sync();
            break;
        case SYS_CHDIR: {
            char path[128];
            if (copy_str_in(r->rdi, path, (int)sizeof(path)) != 0) { r->rax = (uint64_t)-1; break; }
            r->rax = (uint64_t)vfs_chdir(sched_get_current(), path);
            break;
        }
        case SYS_FSINFO: {
            struct efs_fsinfo fi;
            if (!user_writable(r->rdi, sizeof(fi))) { r->rax = (uint64_t)-1; break; }
            efs_fsinfo(&fi);
            copy_out(r->rdi, &fi, sizeof(fi));
            r->rax = 0;
            break;
        }
        case SYS_GETCWD: {
            char cwd[128];
            if (!user_writable(r->rdi, r->rsi)) { r->rax = (uint64_t)-1; break; }
            int n = vfs_getcwd(sched_get_current(), cwd, 128);
            if (n < 0) { r->rax = (uint64_t)n; break; }
            copy_out(r->rdi, cwd, (uint64_t)n + 1);
            r->rax = (uint64_t)n;
            break;
        }
        default:
            r->rax = (uint64_t)-1;
            break;
    }
}
