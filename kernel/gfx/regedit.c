#include "efk.h"
#include "fb.h"
#include "wm.h"
#include "keycode.h"
#include "regedit.h"
#include "registry.h"

static int sel;
static int top;
static int msg_timer;
static const char *msg = "";

#define ROWS 12

static int slen_(const char *s) { int n = 0; while (s[n]) n++; return n; }

static char *put(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }

static char *put_num(char *p, int v) {
    char t[12];
    int k = 0;
    if (v < 0) { *p++ = '-'; v = -v; }
    if (v == 0) t[k++] = '0';
    while (v > 0) { t[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0) *p++ = t[--k];
    *p = 0;
    return p;
}

static void draw(int x, int y, int w, int h, void *arg) {
    (void)arg;
    int n = reg_count();
    fb_rect(x, y, w, h, 0x0E1A26);

    char head[64];
    char *p = put(head, "REGISTRY  ");
    p = put_num(p, n);
    p = put(p, " keys");
    fb_text(x + 2, y + 2, head, 0xF2FBFF, 1);
    fb_rect(x + 2, y + 20, w - 4, 1, 0x24405A);

    if (sel >= n) sel = n > 0 ? n - 1 : 0;
    if (sel < top) top = sel;
    if (sel >= top + ROWS) top = sel - ROWS + 1;
    if (top < 0) top = 0;

    for (int r = 0; r < ROWS && top + r < n; r++) {
        int i = top + r;
        struct reg_view v;
        if (reg_view_at(i, &v) != 0) break;
        int ry = y + 26 + r * 15;
        if (i == sel) {
            fb_rect(x + 2, ry - 1, w - 4, 14, 0x1F4964);
            fb_rect(x + 2, ry - 1, 2, 14, 0x63D0FF);
        }
        char line[160];
        p = put(line, v.path);
        p = put(p, "\\");
        p = put(p, v.name);
        fb_text(x + 6, ry, line, i == sel ? 0xF2FBFF : 0xA8C2D8, 1);

        char val[80];
        if (v.type == REG_TYPE_INT) {
            p = put_num(val, v.num);
        } else {
            p = put(val, v.str);
        }
        int vl = slen_(val);
        fb_text(x + w - 8 - vl * 8, ry, val, v.type == REG_TYPE_INT ? 0x7CF2B0 : 0xF6D58A, 1);
    }

    fb_rect(x + 2, y + h - 34, w - 4, 1, 0x24405A);
    fb_text(x + 4, y + h - 28, "up/down select  enter +1  backspace -1", 0x8FAFC6, 1);
    fb_text(x + 4, y + h - 15, "s save  r reload  esc close", 0x8FAFC6, 1);

    if (msg_timer > 0) {
        msg_timer--;
        fb_text(x + w - 8 - slen_(msg) * 8, y + h - 15, msg, 0x63D0FF, 1);
    }
}

static int key(int code, void *arg) {
    (void)arg;
    int n = reg_count();
    if (code == KEY_UP) { if (sel > 0) sel--; return 1; }
    if (code == KEY_DOWN) { if (sel < n - 1) sel++; return 1; }
    if (code == KEY_PGUP) { sel -= ROWS; if (sel < 0) sel = 0; return 1; }
    if (code == KEY_PGDN) { sel += ROWS; if (sel > n - 1) sel = n - 1; return 1; }
    if (code == KEY_ENTER || code == '+' || code == '=') {
        struct reg_view v;
        if (reg_view_at(sel, &v) == 0 && v.type == REG_TYPE_INT) {
            reg_set_int(v.path, v.name, v.num + 1);
            msg = "value +1";
            msg_timer = 90;
        } else {
            msg = "read only";
            msg_timer = 90;
        }
        return 1;
    }
    if (code == KEY_BACKSPACE || code == '-') {
        struct reg_view v;
        if (reg_view_at(sel, &v) == 0 && v.type == REG_TYPE_INT) {
            reg_set_int(v.path, v.name, v.num - 1);
            msg = "value -1";
            msg_timer = 90;
        }
        return 1;
    }
    if (code == 's' || code == 'S') {
        int r = reg_save();
        msg = r >= 0 ? "saved to /sys/reg.dat" : "save failed";
        msg_timer = 120;
        return 1;
    }
    if (code == 'r' || code == 'R') { reg_load(); msg = "reloaded"; msg_timer = 90; return 1; }
    if (code == KEY_ESC) { wm_show(wm_focus(), 0); return 1; }
    return 0;
}

int regedit_create(int x, int y, int w, int h) {
    sel = 0;
    top = 0;
    msg_timer = 0;
    return wm_create_cb3("REGEDIT", x, y, w, h, WM_KIND_BLANK, draw, 0, 0, key, 0, 0);
}