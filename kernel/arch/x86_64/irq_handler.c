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
    if (t) task_set_state(t, TASK_DEAD);
    schedule(r);
}

void isr_handler(struct regs *r) {
    if (r->int_no == 32) {
        extern void serial_input_poll(void);
        extern void wm_tick(void);
        static unsigned wm_div;
        static unsigned idle;
        serial_input_poll();
        sched_tick(r);
        unsigned char lsr = inb8(0x3FD);
        if ((lsr & 0x01) || !(lsr & 0x40)) idle = 0; else idle++;
        wm_div++;
        {
            extern void wm_term_fast(void);
            extern void wm_second_tick(void);
            if (idle > 3 && (wm_div % 4u) == 0) wm_term_fast();
            if ((wm_div % 60u) == 0) wm_second_tick();
        }
        if ((wm_div % 6u) == 0 && idle > 2) wm_tick();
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
