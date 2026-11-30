#include "efk.h"
#include "paging.h"
#include "sched.h"
#include "boot_info.h"
#include "vfs.h"
#include "net.h"
#include "ast.h"
#include "ahci.h"
#include "fb.h"

typedef unsigned short wchar_t;

#define COM1 0x3F8

static void outb(unsigned short port, unsigned char val) {
    __asm__ volatile ("outb %0, %1" : : "a"(val), "Nd"(port));
}

static unsigned char inb(unsigned short port) {
    unsigned char val;
    __asm__ volatile ("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static void serial_putc(char c) {
    while ((inb(COM1 + 5) & 0x20) == 0);
    outb(COM1, c);
}

void serial_write(const char *s) {
    while (*s) {
        serial_putc(*s);
        if (fb_ready()) term_putc(*s);
        s++;
    }
}

void serial_print_hex(uint64_t val) {
    char buf[17];
    const char hex[] = "0123456789ABCDEF";
    for (int i = 15; i >= 0; i--) {
        buf[i] = hex[val & 0xF];
        val >>= 4;
    }
    buf[16] = '\0';
    serial_write(buf);
}

typedef struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL {
    void *Reset;
    unsigned long long (__attribute__((ms_abi)) *OutputString)(struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This, unsigned short *String);
    void *TestString;
    void *QueryMode;
    void *SetMode;
    void *SetAttribute;
    void *ClearScreen;
    void *SetCursorPosition;
    void *EnableCursor;
    void *Mode;
} EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL;

typedef struct {
    unsigned char Hdr[24];
    unsigned short *FirmwareVendor;
    unsigned int FirmwareRevision;
    unsigned int pad;
    void *ConsoleInHandle;
    void *ConIn;
    void *ConsoleOutHandle;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *ConOut;
    void *StandardErrorHandle;
    void *StdErr;
    void *RuntimeServices;
    void *BootServices;
} EFI_SYSTEM_TABLE;

EFI_SYSTEM_TABLE *gST = 0;

void uefi_print_string(const unsigned short *s) {
    if (gST && gST->ConOut) {
        gST->ConOut->OutputString(gST->ConOut, (unsigned short *)s);
    }
}

void uefi_print(EFI_SYSTEM_TABLE *ST, unsigned short *s) {
    ST->ConOut->OutputString(ST->ConOut, s);
}

extern void keyboard_init(void);
extern void shell_task(void);

void kernel_main(EFI_SYSTEM_TABLE *ST, struct boot_info *info) {
    __asm__ volatile ("cli");
    gST = ST;

    serial_write("Kernel started.\r\n");
    uefi_print(ST, L"Kernel started (UEFI).\r\n");


    if (info && info->magic == BOOT_INFO_MAGIC && info->version >= 1 && info->mmap) {
        pmm_init_uefi(info->mmap, info->mmap_size, info->desc_size);
        serial_write("PMM initialized (UEFI).\r\n");
    } else {
        pmm_init_hardcoded();
        serial_write("PMM initialized (hardcoded fallback).\r\n");
    }

    extern void idt_install(void);
    idt_install();
    serial_write("GDT/IDT installed.\r\n");

    mmu_init_page_tables();

    if (fb_init(info) == 0) {
        term_init();
        serial_write("FB: graphics ready\r\n");
    } else {
        serial_write("FB: no framebuffer\r\n");
    }

    __asm__ volatile ("cli");
    sched_init();
    pic_init();
    pit_init();
    keyboard_init();
    serial_write("PIT, scheduler and keyboard initialized.\r\n");

    if (ahci_init() == 0) {
        static uint8_t sec[512];
        if (ahci_read_sector(0, 0, sec) == 0) {
            serial_write("AHCI: sector0 sig ");
            serial_print_hex(sec[510]);
            serial_print_hex(sec[511]);
            serial_write("\r\n");
        } else {
            extern int ahci_last_err;
            serial_write("AHCI: sector0 read failed ");
            serial_print_hex((uint64_t)(-ahci_last_err));
            serial_write("\r\n");
        }
    }

    if (vfs_init() != 0)
        serial_write("EF-FS: mount failed\r\n");
    else
        serial_write("EF-FS: ready\r\n");

    ast_init();

    if (net_init() == 0) {
        uint64_t cyc = 0;
        if (net_ping(net_gateway(), &cyc) == 0)
            serial_write("NET: gateway ping ok\r\n");
        else
            serial_write("NET: gateway ping failed\r\n");
    }

    extern uint64_t user_entry_point(void);
    extern uint64_t user_stack_top(void);
    user_image_load();
    create_user_task("ushell", user_entry_point(), user_stack_top());

    __asm__ volatile ("sti");

    while (1) {
        __asm__ volatile ("hlt");
    }
}
