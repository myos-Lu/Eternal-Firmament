#include "i18n.h"
#include "fb.h"
#include "mouse.h"
#include "sched.h"
#include "registry.h"
#include "rtc.h"

extern void serial_write(const char *s);
extern void serial_print_hex(uint64_t v);
extern char keyboard_getchar(void);
static void i18n_print_dec(uint64_t v);

#define REG_PATH "HKLM\\System"
#define REG_NAME "Lang"

struct i18n_entry {
    const char *zh;
    const char *en;
};

static const struct i18n_entry strings[I_COUNT] = {
    { "Eternal Firmament OS", "Eternal Firmament OS" },
    { "终端", "TERM" },
    { "系统", "SYSTEM" },
    { "工具箱", "TOOLBOX" },
    { "注册表", "REG" },
    { "游戏", "GAME" },
    { "节拍", "ticks" },
    { "鼠标", "mouse" },
    { "网络", "net" },
    { "在线", "up" },
    { "离线", "offline" },
    { "加密", "ast" },
    { "拖动标题栏移动窗口", "drag the title bar" },
    { "性能", "PERF" },
    { "任务", "TASK" },
    { "磁盘", "DISK" },
    { "网络", "NET" },
    { "系统", "SYS" },
    { "时间", "TIME" },
    { "计算器", "CALC" },
    { "Eternal Firmament OS", "Eternal Firmament OS" },
    { "请选择系统语言", "Please choose a language" },
    { "中文(简体)", "Chinese (Simplified)" },
    { "English", "English" },
    { "↑ ↓ 选择   回车 确认   也可以直接点击", "Up/Down to choose - Enter to confirm - or click" },
    { "此选择会写入注册表，下次启动不再询问", "Saved to the registry, you will not be asked again" },
    { "秒后自动使用当前选中项继续", "seconds left - continuing with the highlighted option" },
};

static int lang = LANG_ZH;

static const char *dock_items(int l) {
    return l == LANG_EN ? "TERM|SYSTEM|TOOLBOX|REG|GAME|POWER" : "终端|系统|工具箱|注册表|游戏|关机";
}

int i18n_lang(void) { return lang; }

void i18n_set_lang(int l) {
    lang = (l == LANG_EN) ? LANG_EN : LANG_ZH;
    if (reg_type("HKLM\\System", "Product") != REG_TYPE_NONE)
        reg_set_str("HKLM\\Software\\Launcher", "Items", dock_items(lang));
}

const char *i18n_dock_default(void) { return dock_items(lang); }

const char *tr(int key) {
    if (key < 0 || key >= I_COUNT) return "";
    return lang == LANG_EN ? strings[key].en : strings[key].zh;
}

int i18n_load(void) {
    int v = reg_get_int(REG_PATH, REG_NAME, -1);
    if (v < 0) return -1;
    i18n_set_lang(v);
    return v;
}

void i18n_save(int l) {
    reg_set_int(REG_PATH, REG_NAME, l);
    reg_save();
}

#define BOX_W 620
#define BOX_H 348
#define OPT_H 56
#define OPT_GAP 10

static int box_x, box_y;

static void opt_rect(int i, int *x, int *y, int *w, int *h) {
    *x = box_x + 34;
    *y = box_y + 122 + i * (OPT_H + OPT_GAP);
    *w = BOX_W - 68;
    *h = OPT_H;
}

static void frame(int x, int y, int w, int h, uint32_t c) {
    fb_rect(x, y, w, 1, c);
    fb_rect(x, y + h - 1, w, 1, c);
    fb_rect(x, y, 1, h, c);
    fb_rect(x + w - 1, y, 1, h, c);
}

static void draw_option(int i, int sel) {
    int x, y, w, h;
    opt_rect(i, &x, &y, &w, &h);
    int on = (i == sel);
    fb_rect(x, y, w, h, on ? 0x1F4964 : 0x141F2C);
    if (on) {
        frame(x, y, w, h, 0x63D0FF);
        fb_rect(x, y, 3, h, 0x63D0FF);
    } else {
        frame(x, y, w, h, 0x27435C);
    }
    const char *label = tr(i == 0 ? I_BOOT_ZH : I_BOOT_EN);
    int lw = fb_text_width(label);
    fb_text(x + (w - lw) / 2, y + (h - 16) / 2, label, on ? 0xF4FCFF : 0x9FB8CC, 1);
    if (on) {
        fb_text(x + 12, y + (h - 16) / 2, ">", 0x63D0FF, 1);
        fb_text(x + w - 24, y + (h - 16) / 2, "<", 0x63D0FF, 1);
    }
}

static void draw_screen(int sel, int secs) {
    int w = fb_width(), h = fb_height();
    fb_rect(0, 0, w, h, 0x08111C);
    fb_rect(0, 0, w, 4, 0x1F4964);
    fb_rect(0, 4, w, 1, 0x2E5B7C);

    box_x = (w - BOX_W) / 2;
    box_y = (h - BOX_H) / 2;
    fb_rect(box_x + 6, box_y + 8, BOX_W, BOX_H, 0x050C14);
    fb_rect(box_x, box_y, BOX_W, BOX_H, 0x0D1926);
    frame(box_x, box_y, BOX_W, BOX_H, 0x3E6A8A);
    fb_rect(box_x, box_y, BOX_W, 2, 0x63D0FF);

    const char *title = tr(I_BOOT_TITLE);
    int tw = fb_text_width(title) * 2;
    fb_text(box_x + (BOX_W - tw) / 2, box_y + 26, title, 0xE8F6FF, 2);

    const char *sub = tr(I_BOOT_SUB);
    fb_text(box_x + (BOX_W - fb_text_width(sub)) / 2, box_y + 78, sub, 0x8FAFC6, 1);

    draw_option(0, sel);
    draw_option(1, sel);

    const char *hint = tr(I_BOOT_HINT);
    fb_text(box_x + (BOX_W - fb_text_width(hint)) / 2, box_y + 262, hint, 0x9FB8CC, 1);

    const char *note = tr(I_BOOT_NOTE);
    fb_text(box_x + (BOX_W - fb_text_width(note)) / 2, box_y + 288, note, 0x6E8AA0, 1);

    if (secs > 0) {
        char b[64];
        int n = 0;
        if (secs >= 10) b[n++] = (char)('0' + (secs / 10) % 10);
        b[n++] = (char)('0' + secs % 10);
        b[n++] = ' ';
        const char *tail = tr(I_BOOT_AUTO);
        for (int i = 0; tail[i] && n < 60; i++) b[n++] = tail[i];
        b[n] = 0;
        fb_text(box_x + (BOX_W - fb_text_width(b)) / 2, box_y + 314, b, 0x63A0C8, 1);
    }
}

static int option_at(int mx, int my) {
    for (int i = 0; i < 2; i++) {
        int x, y, w, h;
        opt_rect(i, &x, &y, &w, &h);
        if (mx >= x && mx < x + w && my >= y && my < y + h) return i;
    }
    return -1;
}

static unsigned char p_inb(unsigned short port) {
    unsigned char v;
    __asm__ volatile ("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static void draw_prompt_cursor(int mx, int my) {
    static const unsigned char arrow[16][2] = {
        {0x80,0x00},{0xC0,0x00},{0xE0,0x00},{0xF0,0x00},
        {0xF8,0x00},{0xFC,0x00},{0xFE,0x00},{0xFF,0x00},
        {0xFF,0x80},{0xE0,0xC0},{0xF0,0x00},{0x78,0x00},
        {0x3C,0x00},{0x1E,0x00},{0x0F,0x00},{0x07,0x00},
    };
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 9; x++) {
            if (!(arrow[y][x >> 3] & (0x80 >> (x & 7)))) continue;
            fb_pixel(mx + x + 1, my + y + 1, 0x000000);
            fb_pixel(mx + x, my + y, 0xFFFFFF);
        }
}

int i18n_first_boot(void) {
    int sel = LANG_ZH;
    int secs = 15;
    int mx = fb_width() / 2, my = fb_height() / 2;
    int drawn = 0;
    int btn_prev = 0;
    int mi = 0;
    unsigned char mpkt[3];
    struct rtc_time t0, t1;
    int base, elapsed;

    rtc_read(&t0);
    base = t0.hour * 3600 + t0.min * 60 + t0.sec;

    for (;;) {
        while (p_inb(0x64) & 1) {
            unsigned char st = p_inb(0x64);
            unsigned char d = p_inb(0x60);
            if (st & 0x20) {
                mpkt[mi++] = d;
                if (mi < 3) continue;
                mi = 0;
                unsigned char flags = mpkt[0];
                int dx = (int)(signed char)mpkt[1];
                int dy = (int)(signed char)mpkt[2];
                int btn = flags & 1;
                if (flags & 0x08) {
                    mx += dx;
                    my -= dy;
                    if (mx < 0) mx = 0;
                    if (my < 0) my = 0;
                    if (mx > fb_width() - 1) mx = fb_width() - 1;
                    if (my > fb_height() - 1) my = fb_height() - 1;
                    drawn = 0;
                    if (btn && !btn_prev) {
                        int i = option_at(mx, my);
                        if (i >= 0) {
                            sel = i;
                            goto chosen;
                        }
                    }
                }
                btn_prev = btn;
            } else {
                if (d & 0x80) continue;
                if (d == 0x48) { sel = 0; drawn = 0; }
                else if (d == 0x50) { sel = 1; drawn = 0; }
                else if (d == 0x1C || d == 0x39) goto chosen;
                else if (d == 0x02) { sel = 0; goto chosen; }
                else if (d == 0x03) { sel = 1; goto chosen; }
            }
        }

        rtc_read(&t1);
        elapsed = t1.hour * 3600 + t1.min * 60 + t1.sec - base;
        if (elapsed < 0) elapsed += 86400;
        if (15 - elapsed < secs) {
            secs = 15 - elapsed;
            if (secs < 0) secs = 0;
            drawn = 0;
        }
        if (secs == 0) break;

        if (!drawn) {
            draw_screen(sel, secs);
            draw_prompt_cursor(mx, my);
            drawn = 1;
        }
    }

chosen:
    i18n_set_lang(sel);
    i18n_save(sel);
    serial_write("I18N: language selected ");
    i18n_print_dec((uint64_t)sel);
    serial_write("\r\n");
    return sel;
}

static void i18n_print_dec(uint64_t v) {
    char b[24];
    int i = 23;
    b[i] = 0;
    if (v == 0) b[--i] = '0';
    while (v) {
        b[--i] = (char)('0' + (v % 10));
        v /= 10;
    }
    serial_write(&b[i]);
}

void i18n_welcome(void) {
    if (lang == LANG_EN) {
        serial_write("\r\n");
        serial_write("==============================================\r\n");
        serial_write(" Welcome to Eternal Firmament OS\r\n");
        serial_write(" A 64-bit UEFI operating system written from scratch.\r\n");
        serial_write(" Type help, or \\h, to see everything it can do.\r\n");
        serial_write(" Dock: TERM SYSTEM TOOLBOX REG GAME POWER\r\n");
        serial_write("==============================================\r\n");
        serial_write("\r\n");
    } else {
        serial_write("\r\n");
        serial_write("==============================================\r\n");
        serial_write(" 欢迎使用 Eternal Firmament OS\r\n");
        serial_write(" 一套从引导器开始自己写的 64 位 UEFI 操作系统。\r\n");
        serial_write(" 输入 help 或 \\h 可以看到全部命令与功能说明。\r\n");
        serial_write(" 底部 Dock：终端 系统 工具箱 注册表 游戏 关机\r\n");
        serial_write("==============================================\r\n");
        serial_write("\r\n");
    }
}
