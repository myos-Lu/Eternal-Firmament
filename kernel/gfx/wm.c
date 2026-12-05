#include "wm.h"
#include "rtc.h"
#include "mouse.h"
#include "../../drivers/net/net.h"

extern void serial_write(const char *s);
extern void serial_print_hex(uint64_t v);

struct wm_window {
    int used;
    int x, y, w, h;
    int z;
    int visible;
    int dragging;
    int drag_dx, drag_dy;
    const char *title;
    int kind;
    void (*draw)(int x, int y, int w, int h, void *arg);
    void (*click)(int x, int y, int w, int h, void *arg, int mx, int my);
    void *arg;
};

static struct wm_window wins[WM_MAX_WINDOWS];
static int win_count;
static int focus_id;
static int dirty = 1;
static int in_render;
static int last_mx = -1, last_my = -1;

static int inside(int x, int y, int w, int h, int px, int py) {
    return px >= x && py >= y && px < x + w && py < y + h;
}

void wm_init(void) {
    win_count = 0;
    focus_id = -1;
    dirty = 1;
}

int wm_create_cb(const char *title, int x, int y, int w, int h, int kind,
                 void (*draw)(int, int, int, int, void *), void *arg) {
    return wm_create_cb2(title, x, y, w, h, kind, draw, arg, 0);
}

int wm_create_cb2(const char *title, int x, int y, int w, int h, int kind,
                  void (*draw)(int, int, int, int, void *),
                  void *arg,
                  void (*click)(int, int, int, int, void *, int, int)) {
    if (win_count >= WM_MAX_WINDOWS) return -1;
    struct wm_window *n = &wins[win_count];
    n->used = 1;
    n->x = x; n->y = y; n->w = w; n->h = h;
    n->z = win_count;
    n->visible = 1;
    n->dragging = 0;
    n->title = title;
    n->kind = kind;
    n->draw = draw;
    n->click = click;
    n->arg = arg;
    focus_id = win_count;
    win_count++;
    dirty = 1;
    return win_count - 1;
}

void wm_invalidate(void) { dirty = 1; }
int wm_focus(void) { return focus_id; }

static void draw_desktop(void) {
    int h = fb_height();
    int w = fb_width();
    fb_rect(0, 0, w, h, 0x0A1522);
    fb_rect(0, 0, w, 32, 0x14293C);
    fb_text(12, 9, "Eternal Firmament OS", 0xDCEFFF, 1);
    fb_rect(w - 330, 0, 330, 32, 0x102333);
    struct rtc_time rt;
    rtc_read(&rt);
    char ck[16];
    ck[0] = (char)('0' + (rt.hour / 10) % 10); ck[1] = (char)('0' + rt.hour % 10);
    ck[2] = ':';
    ck[3] = (char)('0' + (rt.min / 10) % 10); ck[4] = (char)('0' + rt.min % 10);
    ck[5] = ':';
    ck[6] = (char)('0' + (rt.sec / 10) % 10); ck[7] = (char)('0' + rt.sec % 10);
    ck[8] = 0;
    fb_text(w - 322, 9, ck, 0xBFD9F2, 1);
    if (net_up()) {
        fb_text(w - 230, 9, "net 10.0.2.15 up", 0x7CF2B0, 1);
    } else {
        fb_text(w - 230, 9, "net offline", 0x8FA6B8, 1);
    }
    fb_rect(0, h - 26, w, 26, 0x101E2C);
    fb_text(12, h - 19, "drag title bars  |  keyboard goes to ring3 shell", 0x6C8CA8, 1);
}

static char gtext[26][100];
static int gr, gc;
static unsigned char row_dirty[26];
static int row_any;

void wm_putc(char ch) {
    if (ch == '\r') { gc = 0; return; }
    if (ch == '\n') { gc = 0; gr++; }
    else if (ch == '\b') { if (gc > 0) gc--; }
    else if (ch >= 0x20 && ch <= 0x7E) {
        if (gc >= 80) { gc = 0; gr++; }
        if (gr >= 24) {
            for (int r = 1; r < 24; r++)
                for (int c = 0; c < 100; c++) gtext[r-1][c] = gtext[r][c];
            for (int c = 0; c < 100; c++) gtext[23][c] = 0;
            gr = 23;
        }
        gtext[gr][gc++] = ch;
    }
    row_dirty[gr < 24 ? gr : 23] = 1;
    row_any = 1;
    if (gr >= 24) {
        for (int r = 1; r < 24; r++)
            for (int c = 0; c < 100; c++) gtext[r-1][c] = gtext[r][c];
        for (int c = 0; c < 100; c++) gtext[23][c] = 0;
        gr = 23;
        for (int r = 0; r < 24; r++) row_dirty[r] = 1;
    }
}

static int rect_overlap(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh) {
    return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}

static int covered(struct wm_window *w, int x, int y, int ww, int hh) {
    for (int i = 0; i < win_count; i++) {
        struct wm_window *o = &wins[i];
        if (!o->used || !o->visible || o == w) continue;
        if (o->z <= w->z) continue;
        if (rect_overlap(x, y, ww, hh, o->x, o->y, o->w, o->h)) return 1;
    }
    return 0;
}

static int tw_cols(struct wm_window *w) { int c = (w->w - 6) / 8; return c > 99 ? 99 : c; }
static int tw_rows(struct wm_window *w) { int r = (w->h - 30) / 16; return r > 24 ? 24 : r; }

static void draw_term_row(struct wm_window *w, int r) {
    int cols = tw_cols(w);
    fb_rect(w->x + 3, w->y + 29 + r * 16, cols * 8, 16, 0x0B1220);
    char line[160];
    int n = 0;
    for (int c = 0; c < cols && c < 99; c++) {
        unsigned char ch = (unsigned char)gtext[r][c];
        line[n++] = (ch >= 0x20 && ch <= 0x7E) ? (char)ch : ' ';
    }
    while (n > 0 && line[n-1] == ' ') n--;
    line[n] = 0;
    if (n > 0) fb_text(w->x + 3, w->y + 29 + r * 16, line, 0xCFE8FF, 1);
}

static void draw_terminal(struct wm_window *w) {
    int rows = tw_rows(w);
    fb_rect(w->x + 3, w->y + 27, tw_cols(w) * 8, rows * 16 + 2, 0x0B1220);
    for (int r = 0; r < rows; r++) draw_term_row(w, r);
}

static struct wm_window *term_win(void) {
    for (int i = 0; i < win_count; i++)
        if (wins[i].used && wins[i].visible && wins[i].kind == WM_KIND_TERM) return &wins[i];
    return 0;
}

void wm_term_fast(void) {
    if (!fb_ready() || in_render || !row_any) return;
    struct wm_window *w = term_win();
    if (!w) { row_any = 0; return; }
    in_render = 1;
    int rows = tw_rows(w);
    int cols = tw_cols(w);
    for (int r = 0; r < rows; r++) {
        if (!row_dirty[r]) continue;
        row_dirty[r] = 0;
        if (covered(w, w->x + 3, w->y + 29 + r * 16, cols * 8, 16)) continue;
        draw_term_row(w, r);
    }
    row_any = 0;
    in_render = 0;
}

static void draw_window(struct wm_window *w) {
    int x = w->x, y = w->y, ww = w->w, hh = w->h;
    fb_rect_alpha(x + 6, y + 8, ww, hh, 0x000000, 60);
    fb_rect(x, y, ww, hh, 0x101E2C);
    uint32_t border = (w == &wins[focus_id]) ? 0x63D0FF : 0x3A6580;
    fb_rect(x, y, ww, 2, border);
    fb_rect(x, y + hh - 2, ww, 2, border);
    fb_rect(x, y, 2, hh, border);
    fb_rect(x + ww - 2, y, 2, hh, border);
    fb_rect(x + 2, y + 2, ww - 4, 24, 0x1B3A52);
    fb_text(x + 8, y + 7, w->title, 0xF2FBFF, 1);
    fb_rect(x + 2, y + 26, ww - 4, hh - 28, 0x0B1220);
    if (w->kind == WM_KIND_TERM) draw_terminal(w);
    else if (w->draw) w->draw(x + 3, y + 27, ww - 6, hh - 30, w->arg);
}

static void draw_cursor(int mx, int my) {
    static const unsigned char arrow[16][2] = {
        {0x80,0x00},{0xC0,0x00},{0xE0,0x00},{0xF0,0x00},
        {0xF8,0x00},{0xFC,0x00},{0xFE,0x00},{0xFF,0x00},
        {0xFF,0x80},{0xE0,0xC0},{0xF0,0x00},{0x78,0x00},
        {0x3C,0x00},{0x1E,0x00},{0x0F,0x00},{0x07,0x00},
    };
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 9; x++) {
            if (!(arrow[y][x >> 3] & (0x80 >> (x & 7)))) continue;
            fb_pixel(mx + x + 1, my + y + 1, 0x000000);
            fb_pixel(mx + x, my + y, 0xFFFFFF);
        }
    }
}

static void render(void) {
    draw_desktop();
    int order[WM_MAX_WINDOWS];
    int n = 0;
    for (int i = 0; i < win_count; i++) if (wins[i].used && wins[i].visible) order[n++] = i;
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && wins[order[j]].z < wins[order[j-1]].z; j--) {
            int t = order[j]; order[j] = order[j-1]; order[j-1] = t;
        }
    for (int i = 0; i < n; i++) draw_window(&wins[order[i]]);
    draw_cursor(mouse_x(), mouse_y());
}

static void handle_mouse(void) {
    int mx = mouse_x(), my = mouse_y();
    int pressed = mouse_buttons() & 1;
    static int prev_pressed;

    if (pressed && !prev_pressed) {
        int top = -1, topz = -1;
        for (int i = 0; i < win_count; i++) {
            struct wm_window *w = &wins[i];
            if (!w->used || !w->visible) continue;
            if (!inside(w->x, w->y, w->w, w->h, mx, my)) continue;
            if (w->z >= topz) { topz = w->z; top = i; }
        }
        if (top >= 0 && !inside(wins[top].x, wins[top].y, wins[top].w, 26, mx, my)) {
            struct wm_window *w = &wins[top];
            focus_id = top;
            w->z = 100;
            if (w->click) w->click(mx - (w->x + 3), my - (w->y + 27), w->w - 6, w->h - 30, w->arg, mx, my);
            dirty = 1;
            last_mx = mx; last_my = my; prev_pressed = pressed;
            return;
        }

        for (int i = win_count - 1; i >= 0; i--) {
            struct wm_window *w = &wins[i];
            if (!w->used || !w->visible) continue;
            if (inside(w->x, w->y, w->w, 26, mx, my)) {
                focus_id = i;
                wins[i].z = 100;
                w->dragging = 1;
                w->drag_dx = mx - w->x;
                w->drag_dy = my - w->y;
                dirty = 1;
                break;
            }
            if (inside(w->x, w->y, w->w, w->h, mx, my)) {
                focus_id = i;
                dirty = 1;
                break;
            }
        }
    }

    if (pressed && focus_id >= 0 && wins[focus_id].dragging) {
        int nx = mx - wins[focus_id].drag_dx;
        int ny = my - wins[focus_id].drag_dy;
        if (nx < 0) nx = 0;
        if (ny < 32) ny = 32;
        if (nx + wins[focus_id].w > fb_width()) nx = fb_width() - wins[focus_id].w;
        if (ny + wins[focus_id].h > fb_height() - 26) ny = fb_height() - 26 - wins[focus_id].h;
        if (nx != wins[focus_id].x || ny != wins[focus_id].y) {
            wins[focus_id].x = nx;
            wins[focus_id].y = ny;
            dirty = 1;
        }
    }

    if (!pressed && prev_pressed) {
        for (int i = 0; i < win_count; i++) wins[i].dragging = 0;
        dirty = 1;
    }

    if (mx != last_mx || my != last_my) dirty = 1;
    last_mx = mx; last_my = my; prev_pressed = pressed;
}

extern int serial_rx_pending(void);

static unsigned quiet;

void wm_second_tick(void) {
    if (!fb_ready() || in_render) return;
    int w = fb_width();
    in_render = 1;
    fb_rect(w - 330, 0, 330, 32, 0x102333);
    struct rtc_time rt;
    rtc_read(&rt);
    char ck[16];
    ck[0] = (char)('0' + (rt.hour / 10) % 10); ck[1] = (char)('0' + rt.hour % 10);
    ck[2] = ':';
    ck[3] = (char)('0' + (rt.min / 10) % 10); ck[4] = (char)('0' + rt.min % 10);
    ck[5] = ':';
    ck[6] = (char)('0' + (rt.sec / 10) % 10); ck[7] = (char)('0' + rt.sec % 10);
    ck[8] = 0;
    fb_text(w - 322, 9, ck, 0xBFD9F2, 1);
    fb_text(w - 230, 9, net_up() ? "net 10.0.2.15 up" : "net offline",
            net_up() ? 0x7CF2B0 : 0x8FA6B8, 1);
    for (int i = 0; i < win_count; i++) {
        struct wm_window *win = &wins[i];
        if (!win->used || !win->visible || win->kind == WM_KIND_TERM || !win->draw) continue;
        win->draw(win->x + 3, win->y + 27, win->w - 6, win->h - 30, win->arg);
    }
    in_render = 0;
}

void wm_force_render(void) {
    if (!fb_ready() || in_render) return;
    in_render = 1;
    render();
    in_render = 0;
}

void wm_tick(void) {
    if (!fb_ready() || in_render) return;
    if (serial_rx_pending()) return;
    handle_mouse();
    if (!dirty && !term_dirty()) return;
    in_render = 1;
    dirty = 0;
    term_clear_dirty();
    render();
    in_render = 0;
}

int wm_window_count(void) { return win_count; }

void wm_set_visible(int id, int v) {
    if (id < 0 || id >= win_count) return;
    wins[id].visible = v;
    dirty = 1;
}

int wm_window_at(int mx, int my) {
    int top = -1, topz = -1;
    for (int i = 0; i < win_count; i++) {
        if (!wins[i].used || !wins[i].visible) continue;
        if (!inside(wins[i].x, wins[i].y, wins[i].w, wins[i].h, mx, my)) continue;
        if (wins[i].z >= topz) { topz = wins[i].z; top = i; }
    }
    return top;
}

void wm_raise(int id) {
    if (id < 0 || id >= win_count) return;
    wins[id].z = 100;
    focus_id = id;
    dirty = 1;
}
