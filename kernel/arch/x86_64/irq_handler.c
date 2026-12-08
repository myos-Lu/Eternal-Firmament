#include "syscall.h"
#include "sched.h"

static void outb(unsigned short port, unsigned char val) {
    __asm__ volatile ("outb %0, %1" : : "a"(val), "Nd"(port));
}

static unsigned char inb8(unsigned short port) {
    unsigned char v;
    __asm__ volatile ("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

extern void mmu_page_fault_handler(uint64_t fault_addr, uint64_t error_code);

static void kill_user_task(struct regs *r, uint64_t vector) {
    task_t *t = sched_get_current();
    serial_write("user fault: vector ");
    serial_print_hex(vector);
    serial_write(" -> task killed\r\n");
    serial_write("  rax ");
    serial_print_hex(r->rax);
    serial_write(" rbx ");
    serial_print_hex(r->rbx);
    serial_write(" rcx ");
    serial_print_hex(r->rcx);
    serial_write(" rdx ");
    serial_print_hex(r->rdx);
    serial_write("\r\n  rsi ");
    serial_print_hex(r->rsi);
    serial_write(" rdi ");
    serial_print_hex(r->rdi);
    serial_write(" rbp ");
    serial_print_hex(r->rbp);
    serial_write(" r8 ");
    serial_print_hex(r->r8);
    serial_write("\r\n  r9 ");
    serial_print_hex(r->r9);
    serial_write(" r10 ");
    serial_print_hex(r->r10);
    serial_write(" r11 ");
    serial_print_hex(r->r11);
    serial_write(" r12 ");
    serial_print_hex(r->r12);
    serial_write("\r\n  r13 ");
    serial_print_hex(r->r13);
    serial_write(" r14 ");
    serial_print_hex(r->r14);
    serial_write(" r15 ");
    serial_print_hex(r->r15);
    serial_write(" cs ");
    serial_print_hex(r->cs);
    serial_write("\r\n  rip ");
    serial_print_hex(r->rip);
    serial_write(" rsp ");
    serial_print_hex(r->rsp);
    serial_write(" cr3 ");
    {
        uint64_t cr3;
        __asm__ volatile ("movq %%cr3, %0" : "=r"(cr3));
        serial_print_hex(cr3);
    }
    serial_write("\r\n  bytes ");
    {
        unsigned char *ip = (unsigned char *)(uintptr_t)r->rip;
        for (int i = 0; i < 8; i++) {
            serial_print_hex(ip[i]);
            serial_write(" ");
        }
    }
    serial_write("\r\n  trace ");
    {
        uint64_t fp = r->rbp;
        for (int i = 0; i < 6; i++) {
            if (fp < 0x400000 || fp > 0x800000) break;
            uint64_t *p = (uint64_t *)(uintptr_t)fp;
            serial_print_hex(p[1]);
            serial_write(" ");
            fp = p[0];
        }
    }
    serial_write("\r\n  stack ");
    {
        uint64_t *sp = (uint64_t *)(uintptr_t)r->rsp;
        for (int i = 0; i < 8; i++) {
            serial_print_hex(sp[i]);
            serial_write(" ");
        }
    }
    serial_write("\r\n");
    if (t) task_set_state(t, TASK_DEAD);
    schedule(r);
}

void isr_handler(struct regs *r) {
    if (r->int_no == 32) {
        extern void serial_input_poll(void);
        serial_input_poll();
        sched_tick(r);
        extern void wm_irq_tick(void);
        wm_irq_tick();
        outb(0x20, 0x20);
        return;
    }

    if (r->int_no == 44) {
        extern void mouse_irq(void);
        extern void wm_invalidate(void);
        mouse_irq();
        wm_invalidate();
        outb(0x20, 0x20);
        outb(0xA0, 0x20);
        return;
    }

    if (r->int_no == 33) {
        extern void keyboard_interrupt_handler(void);
        keyboard_interrupt_handler();
        outb(0x20, 0x20);
        return;
    }

    if (r->int_no == 14) {
        uint64_t fault_addr;
        __asm__ volatile ("movq %%cr2, %0" : "=r"(fault_addr));
        if (r->cs & 3) {
            serial_write("user page fault at ");
            serial_print_hex(fault_addr);
            serial_write(" rip ");
            serial_print_hex(r->rip);
            serial_write(" rsp ");
            serial_print_hex(r->rsp);
            serial_write(" err ");
            serial_print_hex(r->err_code);
            serial_write("\r\n");
            kill_user_task(r, 14);
            return;
        }
        mmu_page_fault_handler(fault_addr, r->err_code);
        return;
    }

    if (r->int_no == 0x80) {
        syscall_handler(r);
        return;
    }

    if (r->int_no == 0xFFFF) {
        outb(0x20, 0x20);
        outb(0xA0, 0x20);
        return;
    }

    if (r->cs & 3) {
        kill_user_task(r, r->int_no);
        return;
    }

    serial_write("I\r\nInt: ");
    serial_print_hex(r->int_no);
    serial_write(" Err: ");
    serial_print_hex(r->err_code);
    serial_write("\r\n");
    while (1) __asm__ volatile ("hlt");
}
