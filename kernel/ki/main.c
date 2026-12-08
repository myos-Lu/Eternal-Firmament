#include "efk.h"
#include "paging.h"
#include "sched.h"
#include "boot_info.h"
#include "vfs.h"
#include "net.h"
#include "ast.h"
#include "ahci.h"
#include "fb.h"
#include "wm.h"
#include "mouse.h"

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

static void fmt_num(char *out, unsigned long v) {
    char tmp[24];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    int k = 0;
    while (n > 0) out[k++] = tmp[--n];
    out[k] = 0;
}

static void fmt_num2(char *out, unsigned long v) {
    char tmp[24];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    int k = 0;
    while (n > 0) out[k++] = tmp[--n];
    out[k] = 0;
}

static void draw_sysmon(int x, int y, int w, int h, void *arg) {
    (void)arg;
    fb_rect(x, y, w, h, 0x0E1A26);

    char b[80];
    char num[24];
    int line = 0;
    const int lh = 20;

    fmt_num(num, (unsigned long)sched_ticks());
    int k = 0;
    const char *p = "ticks  ";
    while (*p) b[k++] = *p++;
    for (int i = 0; num[i]; i++) b[k++] = num[i];
    b[k] = 0;
    fb_text(x + 10, y + 32 + line++ * lh, b, 0xB9D6EA, 1);

    fmt_num(num, (unsigned long)mouse_x());
    k = 0; p = "mouse  ";
    while (*p) b[k++] = *p++;
    for (int i = 0; num[i]; i++) b[k++] = num[i];
    b[k++] = ',';
    fmt_num(num, (unsigned long)mouse_y());
    for (int i = 0; num[i]; i++) b[k++] = num[i];
    b[k] = 0;
    fb_text(x + 10, y + 32 + line++ * lh, b, 0xB9D6EA, 1);

    if (net_up()) {
        fb_text(x + 10, y + 32 + line++ * lh, "net    up 10.0.2.15", 0x7CF2B0, 1);
    } else {
        fb_text(x + 10, y + 32 + line++ * lh, "net    offline", 0x8FA6B8, 1);
    }

    int suite = ast_last_suite();
    const char *sn = suite == 1 ? "AES-256-GCM" : suite == 2 ? "CHACHA20" : suite == 3 ? "AES-128-GCM" : "unknown";
    k = 0; p = "ast    ";
    while (*p) b[k++] = *p++;
    while (*sn) b[k++] = *sn++;
    b[k] = 0;
    fb_text(x + 10, y + 32 + line++ * lh, b, 0xF6D58A, 1);

    fb_text(x + 10, y + 32 + line * lh, "drag the title bar", 0x7F9AB2, 1);
}

static void serial_putc(char c) {
    while ((inb(COM1 + 5) & 0x20) == 0);
    outb(COM1, c);
}

void serial_write(const char *s) {
    while (*s) {
        serial_putc(*s);
        wm_putc(*s);
        s++;
    }
}

void serial_dbg(const char *s) {
    while (*s) serial_putc(*s++);
}

void serial_dbg_hex(uint64_t val) {
    char buf[17];
    const char hex[] = "0123456789ABCDEF";
    for (int i = 0; i < 16; i++) buf[i] = hex[(val >> (60 - i * 4)) & 0xF];
    buf[16] = 0;
    serial_dbg(buf);
}

int serial_rx_pending(void) {
    return (inb(COM1 + 5) & 0x01) != 0;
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
        wm_init();
        int fw = fb_width(), fh = fb_height();
        int tw = fw - 300, th = fh - 80;
        if (tw > 640) tw = 640;
        if (tw < 400) tw = fw - 8;
        if (th < 300) th = fh - 36;
        term_set_size((tw - 6) / 8, (th - 30) / 16, 0xCFE8FF, 0x0B1220);
        wm_create_cb("shell", 8, 36, tw, th, WM_KIND_TERM, 0, 0);
        wm_create_cb("SYSTEM", fw - 288, 60, 280, 168, WM_KIND_BLANK, draw_sysmon, 0);
        {
            extern int toolbox_create(int x, int y, int w, int h);
            int th = fh - 236 - 44;
            if (th < 240) th = fh - 236 - 30;
            if (th < 180) th = 180;
            toolbox_create(fw - 288, 236, 280, th);
        }
        { extern void wm_force_render(void); wm_force_render(); }
        serial_write("FB: graphics ready\r\n");

    } else {
        serial_write("FB: no framebuffer\r\n");
    }

    __asm__ volatile ("cli");
    sched_init();
    pic_init();
    pit_init();
    keyboard_init();
    mouse_init();
    mouse_set_bounds(fb_width(), fb_height());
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

    {
        extern int reg_init(void);
        extern void launcher_init(void);
        extern void launcher_bind(int slot, int win_id);
        extern int regedit_create(int x, int y, int w, int h);
        extern int pong_create(int x, int y, int w, int h);
        extern void wm_show(int id, int v);
        extern void wm_raise(int id);
        reg_init();
        launcher_init();
        int wid_reg = regedit_create(fb_width() - 470, 104, 460, 340);
        int wid_game = pong_create(300, 190, 400, 270);
        wm_show(wid_reg, 0);
        wm_show(wid_game, 0);
        launcher_bind(0, 0);
        launcher_bind(1, 1);
        launcher_bind(2, 2);
        launcher_bind(3, wid_reg);
        launcher_bind(4, wid_game);
        wm_raise(0);
        serial_write("REG: registry ready\r\n");
        serial_write("UI: launcher dock ready\r\n");
    }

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
    task_t *shell_task = create_user_task("ushell", user_entry_point(), user_stack_top());
    {
        extern uint64_t user_image_pages(void);
        if (shell_task) shell_task->mem_pages += user_image_pages();
    }

    __asm__ volatile ("sti");

    while (1) {
        __asm__ volatile ("hlt");
    }
}
