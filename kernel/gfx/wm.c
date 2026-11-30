#include "wm.h"
#include "mouse.h"

struct wm_window {
    int used;
    int x, y, w, h;
    int z;
    int visible;
    int dragging;
    int drag_dx, drag_dy;
    const char *title;
    uint32_t *buf;
    uint32_t bg;
};

static struct wm_window wins[WM_MAX_WINDOWS];
static int win_count;
static int focus_id;
static int dirty = 1;
static uint32_t *status_buf;
static int status_w, status_h;
static char status_text[8][40];
static int status_lines;
static int last_mx = -1, last_my = -1, last_btn;

static int inside(int x, int y, int w, int h, int px, int py) {
    return px >= x && py >= y && px < x + w && py < y + h;
}

void wm_init(void) {
    for (int i = 0; i < WM_MAX_WINDOWS; i++) wins[i].used = 0;
    win_count = 0;
    focus_id = -1;
}

int wm_create(const char *title, int x, int y, int w, int h, uint32_t *buf, uint32_t bg) {
    if (win_count >= WM_MAX_WINDOWS) return -1;
    struct wm_window *n = &wins[win_count];
    n->used = 1;
    n->x = x; n->y = y; n->w = w; n->h = h;
    n->z = win_count;
    n->visible = 1;
    n->dragging = 0;
    n->title = title;
    n->buf = buf;
    n->bg = bg;
    focus_id = win_count;
    win_count++;
    dirty = 1;
    return win_count - 1;
}

struct fb_surface *wm_surface(int id) {
    static struct fb_surface out;
    if (id < 0 || id >= win_count) return 0;
    out.pix = wins[id].buf;
    out.w = wins[id].w;
    out.h = wins[id].h;
    out.pitch = wins[id].w;
    return &out;
}

void wm_status_set(const char **lines, int count) {
    if (count > 8) count = 8;
    status_lines = count;
    for (int i = 0; i < count; i++) {
        const char *s = lines[i];
        int j = 0;
        while (s[j] && j < 39) { status_text[i][j] = s[j]; j++; }
        status_text[i][j] = 0;
    }
    dirty = 1;
}

void wm_invalidate(void) { dirty = 1; }
int wm_focus(void) { return focus_id; }

static void draw_desktop(void) {
    int h = fb_height();
    int w = fb_width();
    for (int y = 0; y < h; y++) {
        uint32_t c = 0x0A1522;
        int t = y * 255 / (h ? h : 1);
        uint32_t r = (uint32_t)(8 + (t * 14) / 255);
        uint32_t g = (uint32_t)(18 + (t * 26) / 255);
        uint32_t b = (uint32_t)(32 + (t * 40) / 255);
        c = (r << 16) | (g << 8) | b;
        fb_rect(0, y, w, 1, c);
    }
    for (int i = 0; i < 90; i++) {
        int sx = (i * 137 + 41) % w;
        int sy = (i * 89 + 17) % h;
        fb_pixel(sx, sy, (i % 5 == 0) ? 0x8FB8D8 : 0x3C5670);
    }
    fb_text(16, h - 26, "Eternal Firmament OS  ring3 shell on serial  |  drag title bars", 0x6C8CA8, 1);
}

static void draw_status_content(void) {
    struct fb_surface *s = wm_surface(1);
    if (!s) return;
    fb_clear_surf(s, 0x0E1A26);
    fb_rect_surf(s, 0, 0, s->w, 22, 0x16324A);
    fb_text_surf(s, 8, 3, "SYSTEM", 0xE8F4FF, 1);
    for (int i = 0; i < status_lines; i++)
        fb_text_surf(s, 10, 34 + i * 18, status_text[i], 0xB9D6EA, 1);
}

static void draw_window(struct wm_window *w) {
    int x = w->x, y = w->y, ww = w->w, hh = w->h;
    fb_rect_alpha(x + 6, y + 8, ww, hh, 0x000000, 70);
    fb_rect(x, y, ww, hh, 0x101E2C);
    uint32_t border = (w == &wins[focus_id]) ? 0x63D0FF : 0x3A6580;
    fb_rect(x, y, ww, 1, border);
    fb_rect(x, y + hh - 1, ww, 1, border);
    fb_rect(x, y, 1, hh, border);
    fb_rect(x + ww - 1, y, 1, hh, border);
    fb_rect(x + 1, y + 1, ww - 2, 22, 0x1B3A52);
    fb_text(x + 8, y + 4, w->title, 0xF2FBFF, 1);
    fb_rect(x + 2, y + 24, ww - 4, hh - 26, w->bg);

    for (int j = 0; j < hh - 26; j++) {
        uint32_t *src = w->buf + j * ww;
        uint32_t *dst = fb_pixels() + (y + 26 + j) * fb_pitch_px() + x + 2;
        int n = ww - 4;
        for (int i = 0; i < n; i++) {
            dst[i] = src[i];
        }
    }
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
    int fw = fb_width(), fh = fb_height();
    if (mouse_x() >= fw || mouse_y() >= fh) {
        int mx = mouse_x(), my = mouse_y();
        if (mx >= fw) mx = fw - 1;
        if (my >= fh) my = fh - 1;
    }
    draw_desktop();
    draw_status_content();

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
    int btn = mouse_buttons();
    int pressed = btn & 1;
    static int prev_pressed;

    if (pressed && !prev_pressed) {
        for (int i = win_count - 1; i >= 0; i--) {
            struct wm_window *w = &wins[i];
            if (!w->used || !w->visible) continue;
            if (inside(w->x, w->y, w->w, 24, mx, my)) {
                focus_id = i;
                w->z = 100 + i;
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

    if (pressed && prev_pressed) {
        if (focus_id >= 0 && wins[focus_id].dragging) {
            int nx = mx - wins[focus_id].drag_dx;
            int ny = my - wins[focus_id].drag_dy;
            if (nx < 0) nx = 0;
            if (ny < 0) ny = 0;
            if (nx + wins[focus_id].w > fb_width()) nx = fb_width() - wins[focus_id].w;
            if (ny + wins[focus_id].h > fb_height()) ny = fb_height() - wins[focus_id].h;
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
    last_btn = btn;
}

void wm_tick(void) {
    handle_mouse();
    if (!dirty) return;
    dirty = 0;
    render();
}
