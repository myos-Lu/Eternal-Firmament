#include "efk.h"

struct gdt_entry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_mid;
    uint8_t  access;
    uint8_t  granularity;
    uint8_t  base_high;
} __attribute__((packed));

struct gdt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

struct idt_entry {
    uint16_t base_low;
    uint16_t selector;
    uint8_t  zero;
    uint8_t  flags;
    uint16_t base_mid;
    uint32_t base_high;
    uint32_t pad;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

struct tss_struct {
    uint32_t reserved0;
    uint64_t rsp0;
    uint64_t rsp1;
    uint64_t rsp2;
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iomap_base;
} __attribute__((packed));

static struct gdt_entry gdt[16];
static struct tss_struct tss;
static struct gdt_ptr gdtp;
static struct idt_entry idt[256];
static struct idt_ptr idtp;

extern void _isr0();  extern void _isr1();  extern void _isr2();  extern void _isr3();
extern void _isr4();  extern void _isr5();  extern void _isr6();  extern void _isr7();
extern void _isr8();  extern void _isr9();  extern void _isr10(); extern void _isr11();
extern void _isr12(); extern void _isr13(); extern void _isr14(); extern void _isr15();
extern void _isr16(); extern void _isr17(); extern void _isr18(); extern void _isr19();
extern void _isr20(); extern void _isr21(); extern void _isr22(); extern void _isr23();
extern void _isr24(); extern void _isr25(); extern void _isr26(); extern void _isr27();
extern void _isr28(); extern void _isr29(); extern void _isr30(); extern void _isr31();
extern void _irq0();  extern void _irq1();  extern void _irq2();  extern void _irq3();
extern void _irq4();  extern void _irq5();  extern void _irq6();  extern void _irq7();
extern void _irq8();  extern void _irq9();  extern void _irq10(); extern void _irq11();
extern void _irq12(); extern void _irq13(); extern void _irq14(); extern void _irq15();
extern void _isr128();
extern void _isr_spurious(void);

static void gdt_set_gate(int num, uint64_t base, uint32_t limit, uint8_t access, uint8_t granularity) {
    gdt[num].base_low    = (base & 0xFFFF);
    gdt[num].base_mid    = (base >> 16) & 0xFF;
    gdt[num].base_high   = (base >> 24) & 0xFF;
    gdt[num].limit_low   = (limit & 0xFFFF);
    gdt[num].granularity = ((limit >> 16) & 0x0F) | (granularity & 0xF0);
    gdt[num].access      = access;
}

static void gdt_set_tss(int num, uint64_t base, uint32_t limit) {
    gdt[num].limit_low   = limit & 0xFFFF;
    gdt[num].base_low    = base & 0xFFFF;
    gdt[num].base_mid    = (base >> 16) & 0xFF;
    gdt[num].access      = 0x89;
    gdt[num].granularity = (limit >> 16) & 0x0F;
    gdt[num].base_high   = (base >> 24) & 0xFF;
    gdt[num + 1].limit_low   = (base >> 32) & 0xFFFF;
    gdt[num + 1].base_low    = (base >> 48) & 0xFFFF;
    gdt[num + 1].base_mid    = 0;
    gdt[num + 1].access      = 0;
    gdt[num + 1].granularity = 0;
    gdt[num + 1].base_high   = 0;
}

void tss_set_rsp0(uint64_t rsp) {
    tss.rsp0 = rsp;
}

static void gdt_install(void) {
    gdtp.limit = sizeof(gdt) - 1;
    gdtp.base  = (uint64_t)&gdt;

    for (int i = 0; i < 16; i++) gdt_set_gate(i, 0, 0, 0, 0);
    gdt_set_gate(1, 0, 0xFFFFF, 0x9A, 0xAF);
    gdt_set_gate(2, 0, 0xFFFFF, 0x92, 0xAF);
    gdt_set_gate(3, 0, 0xFFFFF, 0xFA, 0xAF);
    gdt_set_gate(4, 0, 0xFFFFF, 0xF2, 0xAF);

    tss.reserved0 = 0;
    tss.rsp0 = 0;
    tss.rsp1 = 0;
    tss.rsp2 = 0;
    tss.reserved1 = 0;
    for (int i = 0; i < 7; i++) tss.ist[i] = 0;
    tss.reserved2 = 0;
    tss.reserved3 = 0;
    tss.iomap_base = sizeof(tss);
    gdt_set_tss(5, (uint64_t)&tss, sizeof(tss) - 1);

    __asm__ volatile (
        "lgdt %0\n"
        "movw $0x10, %%ax\n"
        "movw %%ax, %%ds\n"
        "movw %%ax, %%es\n"
        "movw %%ax, %%ss\n"
        "movw $0x28, %%ax\n"
        "ltr %%ax\n"
        "pushq $0x08\n"
        "pushq $1f\n"
        "lretq\n"
        "1:\n"
        :
        : "m"(gdtp)
        : "ax", "memory"
    );
}

static void idt_set_gate(uint8_t num, void *handler, uint16_t selector, uint8_t flags) {
    uint64_t base = (uint64_t)handler;
    idt[num].base_low  = base & 0xFFFF;
    idt[num].base_mid  = (base >> 16) & 0xFFFF;
    idt[num].base_high = (base >> 32) & 0xFFFFFFFF;
    idt[num].selector  = selector;
    idt[num].zero      = 0;
    idt[num].flags     = flags;
    idt[num].pad       = 0;
}

static void idt_load(void) {
    idtp.limit = sizeof(idt) - 1;
    idtp.base  = (uint64_t)&idt;
    __asm__ volatile ("lidt %0" : : "m"(idtp));
}

void idt_install(void) {
    gdt_install();

    /* 先给全部 256 个向量装满默认门，避免固件残留中断撞上空描述符而触发 #GP */
    for (int v = 0; v < 256; v++)
        idt_set_gate((uint8_t)v, _isr_spurious, 0x08, 0x8E);

    for (int i = 0; i < 32; i++) {
        void *h = 0;
        switch (i) {
            case 0: h = _isr0; break;  case 1: h = _isr1; break;
            case 2: h = _isr2; break;  case 3: h = _isr3; break;
            case 4: h = _isr4; break;  case 5: h = _isr5; break;
            case 6: h = _isr6; break;  case 7: h = _isr7; break;
            case 8: h = _isr8; break;  case 9: h = _isr9; break;
            case 10: h = _isr10; break; case 11: h = _isr11; break;
            case 12: h = _isr12; break; case 13: h = _isr13; break;
            case 14: h = _isr14; break; case 15: h = _isr15; break;
            case 16: h = _isr16; break; case 17: h = _isr17; break;
            case 18: h = _isr18; break; case 19: h = _isr19; break;
            case 20: h = _isr20; break; case 21: h = _isr21; break;
            case 22: h = _isr22; break; case 23: h = _isr23; break;
            case 24: h = _isr24; break; case 25: h = _isr25; break;
            case 26: h = _isr26; break; case 27: h = _isr27; break;
            case 28: h = _isr28; break; case 29: h = _isr29; break;
            case 30: h = _isr30; break; case 31: h = _isr31; break;
        }
        idt_set_gate((uint8_t)i, h, 0x08, 0x8E);
    }

    idt_set_gate(32, _irq0,  0x08, 0x8E);
    idt_set_gate(33, _irq1,  0x08, 0x8E);
    idt_set_gate(34, _irq2,  0x08, 0x8E);
    idt_set_gate(35, _irq3,  0x08, 0x8E);
    idt_set_gate(36, _irq4,  0x08, 0x8E);
    idt_set_gate(37, _irq5,  0x08, 0x8E);
    idt_set_gate(38, _irq6,  0x08, 0x8E);
    idt_set_gate(39, _irq7,  0x08, 0x8E);
    idt_set_gate(40, _irq8,  0x08, 0x8E);
    idt_set_gate(41, _irq9,  0x08, 0x8E);
    idt_set_gate(42, _irq10, 0x08, 0x8E);
    idt_set_gate(43, _irq11, 0x08, 0x8E);
    idt_set_gate(44, _irq12, 0x08, 0x8E);
    idt_set_gate(45, _irq13, 0x08, 0x8E);
    idt_set_gate(46, _irq14, 0x08, 0x8E);
    idt_set_gate(47, _irq15, 0x08, 0x8E);

    idt_set_gate(0x80, _isr128, 0x08, 0xEE);

    idt_load();
}
