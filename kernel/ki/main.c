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
#include "i18n.h"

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

static char *lab(char *b, int key) {
    const char *s = tr(key);
    int w = fb_text_width(s);
    while (*s) *b++ = *s++;
    while (w < 56) { *b++ = ' '; w += 8; }
    return b;
}

static void draw_sysmon(int x, int y, int w, int h, void *arg) {
    (void)arg;
    fb_rect(x, y, w, h, 0x0E1A26);

    char b[80];
    char num[24];
    int line = 0;
    const int lh = 20;
    char *p;

    p = lab(b, I_TICKS);
    fmt_num(num, (unsigned long)sched_ticks());
    for (int i = 0; num[i]; i++) *p++ = num[i];
    *p = 0;
    fb_text(x + 10, y + 32 + line++ * lh, b, 0xB9D6EA, 1);

    p = lab(b, I_MOUSE);
    fmt_num(num, (unsigned long)mouse_x());
    for (int i = 0; num[i]; i++) *p++ = num[i];
    *p++ = ',';
    fmt_num(num, (unsigned long)mouse_y());
    for (int i = 0; num[i]; i++) *p++ = num[i];
    *p = 0;
    fb_text(x + 10, y + 32 + line++ * lh, b, 0xB9D6EA, 1);

    p = lab(b, I_NET);
    if (net_up()) {
        const char *t = tr(I_NET_UP);
        while (*t) *p++ = *t++;
        *p++ = ' ';
        const char *ip = "10.0.2.15";
        while (*ip) *p++ = *ip++;
        *p = 0;
        fb_text(x + 10, y + 32 + line++ * lh, b, 0x7CF2B0, 1);
    } else {
        const char *t = tr(I_NET_OFF);
        while (*t) *p++ = *t++;
        *p = 0;
        fb_text(x + 10, y + 32 + line++ * lh, b, 0x8FA6B8, 1);
    }

    int suite = ast_last_suite();
    const char *sn = suite == 1 ? "AES-256-GCM" : suite == 2 ? "CHACHA20" : suite == 3 ? "AES-128-GCM" : "unknown";
    p = lab(b, I_CRYPTO);
    while (*sn) *p++ = *sn++;
    *p = 0;
    fb_text(x + 10, y + 32 + line++ * lh, b, 0xF6D58A, 1);

    fb_text(x + 10, y + 32 + line * lh, tr(I_DRAG), 0x7F9AB2, 1);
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

    if (reg_init() >= 0) {
        if (i18n_load() < 0 && fb_ready()) {
            serial_write("I18N: no language stored, asking\r\n");
            i18n_first_boot();
        }
        serial_write("I18N: ui language ");
        {
            uint64_t v = (uint64_t)i18n_lang();
            char b[8];
            int i = 7;
            b[i] = 0;
            if (v == 0) b[--i] = '0';
            while (v) { b[--i] = (char)('0' + (v % 10)); v /= 10; }
            serial_write(&b[i]);
        }
        serial_write("\r\n");
        i18n_welcome();
    }

    if (fb_ready()) {
        int fw = fb_width(), fh = fb_height();
        int tw = fw - 300, th = fh - 80;
        if (tw > 640) tw = 640;
        if (tw < 400) tw = fw - 8;
        if (th < 300) th = fh - 36;
        term_set_size((tw - 6) / 8, (th - 30) / 16, 0xCFE8FF, 0x0B1220);
        wm_create_cb(tr(I_SHELL), 8, 36, tw, th, WM_KIND_TERM, 0, 0);
        wm_create_cb(tr(I_SYSTEM), fw - 288, 60, 280, 168, WM_KIND_BLANK, draw_sysmon, 0);
        {
            extern int toolbox_create(int x, int y, int w, int h);
            int th2 = fh - 236 - 44;
            if (th2 < 240) th2 = fh - 236 - 30;
            if (th2 < 180) th2 = 180;
            toolbox_create(fw - 288, 236, 280, th2);
        }
        { extern void wm_force_render(void); wm_force_render(); }
        serial_write("FB: graphics ready\r\n");
    }

    {
        extern void launcher_init(void);
        extern void launcher_bind(int slot, int win_id);
        extern int regedit_create(int x, int y, int w, int h);
        extern int pong_create(int x, int y, int w, int h);
        extern void wm_show(int id, int v);
        extern void wm_raise(int id);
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
        extern void launcher_power(int slot);
        launcher_power(5);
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
