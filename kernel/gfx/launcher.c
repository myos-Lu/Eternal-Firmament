#include "launcher.h"
#include "fb.h"
#include "wm.h"
#include "registry.h"
#include "i18n.h"

extern void serial_write(const char *s);
extern void serial_print_hex(uint64_t v);

#define BAR_H 28
#define ITEM_W 88
#define ITEM_GAP 6

static char names[LAUNCH_MAX][16];
static int ids[LAUNCH_MAX];
static int count;
static int power_slot = -1;

static int slen_(const char *s) { int n = 0; while (s[n]) n++; return n; }

void launcher_init(void) {
    count = 0;
    const char *items = reg_get_str("HKLM\\Software\\Launcher", "Items", i18n_dock_default());
    int n = reg_get_int("HKLM\\Software\\Launcher", "Count", 6);
    if (n > LAUNCH_MAX) n = LAUNCH_MAX;
    if (n <= 0) n = 1;

    int i = 0;
    int slot = 0;
    while (items[i] && slot < n) {
        int k = 0;
        while (items[i] && items[i] != '|' && k < 15) names[slot][k++] = items[i++];
        names[slot][k] = 0;
        ids[slot] = -1;
        if (items[i] == '|') i++;
        if (k == 0) continue;
        slot++;
    }
    count = slot;
}

void launcher_bind(int slot, int win_id) {
    if (slot < 0 || slot >= count) return;
    ids[slot] = win_id;
}

int launcher_count(void) { return count; }

const char *launcher_name(int i) {
    if (i < 0 || i >= count) return "";
    return names[i];
}

static int item_x(int i) { return 10 + i * (ITEM_W + ITEM_GAP); }

void launcher_power(int slot) { power_slot = slot; }

int launcher_slot_at(int mx, int my) {
    int sh = fb_height();
    if (my < sh - BAR_H || my >= sh) return -1;
    for (int i = 0; i < count; i++) {
        int x = item_x(i);
        if (mx >= x && mx < x + ITEM_W) return i;
    }
    return -1;
}

int launcher_click(int mx, int my) {
    int i = launcher_slot_at(mx, my);
    if (i < 0) return 0;
    if (i == power_slot) {
        extern void power_off(void);
        power_off();
        return 1;
    }
    if (ids[i] >= 0) {
        wm_toggle_visible(ids[i]);
    }
    return 1;
}

void launcher_draw(int sw, int sh) {
    int y0 = sh - BAR_H;
    fb_rect(0, y0, sw, BAR_H, 0x0D1A27);
    fb_rect(0, y0, sw, 1, 0x24405A);

    for (int i = 0; i < count; i++) {
        int x = item_x(i);
        int on = i == power_slot ? 0 : (ids[i] >= 0 && wm_visible(ids[i]));
        fb_rect(x, y0 + 4, ITEM_W, BAR_H - 8, on ? 0x1F4964 : 0x152436);
        if (on) fb_rect(x, y0 + 4, 2, BAR_H - 8, 0x63D0FF);
        int tl = fb_text_width(names[i]);
        fb_text(x + (ITEM_W - tl) / 2 + 1, y0 + 10, names[i], on ? 0xF2FBFF : 0x8FAFC6, 1);
    }

    {
        char s[24];
        int n = 0;
        int f = wm_fps();
        if (f >= 100) s[n++] = (char)('0' + (f / 100) % 10);
        if (f >= 10) s[n++] = (char)('0' + (f / 10) % 10);
        s[n++] = (char)('0' + f % 10);
        s[n++] = ' ';
        s[n++] = 'f';
        s[n++] = 'p';
        s[n++] = 's';
        s[n] = 0;
        fb_text(sw - 74, y0 + 10, s, 0x7CF2B0, 1);
    }
}