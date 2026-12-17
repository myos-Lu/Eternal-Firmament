#include "fb.h"
#include "boot_info.h"
#include "font8x16.h"
#include "font_cjk.h"
#include "paging.h"

extern void serial_write(const char *s);

typedef struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL {
    void *Reset;
    void *OutputString;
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

typedef struct {
    uint32_t Data1;
    uint16_t Data2;
    uint16_t Data3;
    uint8_t  Data4[8];
} EFI_GUID;

typedef struct {
    uint32_t Version;
    uint32_t HorizontalResolution;
    uint32_t VerticalResolution;
    uint32_t PixelFormat;
    uint8_t  PixelInformation[16];
    uint32_t PixelsPerScanLine;
} EFI_GOP_MODE_INFO;

typedef struct {
    uint32_t MaxMode;
    uint32_t Mode;
    EFI_GOP_MODE_INFO *Info;
    uint32_t SizeOfInfo;
    uint64_t FrameBufferBase;
    uint64_t FrameBufferSize;
} EFI_GOP_MODE;

typedef struct {
    void *QueryMode;
    void *SetMode;
    void *Blt;
    EFI_GOP_MODE *Mode;
} EFI_GOP;

typedef uint64_t (*LOCATE_PROTOCOL)(EFI_GUID *guid, void *reg, void **iface);

static uint32_t *g_pix;
static int g_w;
static int g_h;
static int g_pitch;
static int g_ready;

int fb_ready(void) { return g_ready; }
int fb_width(void) { return g_w; }
int fb_height(void) { return g_h; }
uint32_t *fb_pixels(void) { return g_pix; }
int fb_pitch_px(void) { return g_pitch; }

static int g_bgr = 1;
static int clip_x, clip_y, clip_w, clip_h;

static uint32_t map_color(uint32_t rgb) {
    if (!g_bgr) return rgb;
    int r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
    return (uint32_t)((b << 16) | (g << 8) | r);
}

int fb_init(struct boot_info *info) {
    if (!info || !info->fb_addr || info->fb_width == 0 || info->fb_height == 0) return -1;
    g_pix = (uint32_t *)info->fb_addr;
    g_w = (int)info->fb_width;
    g_h = (int)info->fb_height;
    g_pitch = (int)(info->fb_scanline_bytes / 4);
    if (g_pitch < g_w) g_pitch = g_w;
    g_bgr = (info->fb_pixel_format != 1);
    uint64_t fb_base = (uint64_t)(uintptr_t)g_pix;
    uint64_t fb_bytes = (uint64_t)g_pitch * 4 * (uint64_t)g_h;
    mmu_map_mmio(fb_base, fb_bytes + 0x200000);
    clip_x = 0; clip_y = 0; clip_w = g_w; clip_h = g_h;
    g_ready = 1;
    return 0;
}

void fb_clear(uint32_t rgb) {
    if (!g_ready) return;
    for (int y = 0; y < g_h; y++)
        for (int x = 0; x < g_w; x++) g_pix[y * g_pitch + x] = map_color(rgb);
}

void fb_clip_set(int x, int y, int w, int h) {
    clip_x = x; clip_y = y; clip_w = w; clip_h = h;
}

static int clip_stk[8][4];
static int clip_depth;

void fb_clip_push(int x, int y, int w, int h) {
    if (clip_depth < 8) {
        clip_stk[clip_depth][0] = clip_x;
        clip_stk[clip_depth][1] = clip_y;
        clip_stk[clip_depth][2] = clip_w;
        clip_stk[clip_depth][3] = clip_h;
        clip_depth++;
    }
    int x0 = x > clip_x ? x : clip_x;
    int y0 = y > clip_y ? y : clip_y;
    int x1 = (x + w) < (clip_x + clip_w) ? (x + w) : (clip_x + clip_w);
    int y1 = (y + h) < (clip_y + clip_h) ? (y + h) : (clip_y + clip_h);
    clip_x = x0; clip_y = y0;
    clip_w = x1 - x0; if (clip_w < 0) clip_w = 0;
    clip_h = y1 - y0; if (clip_h < 0) clip_h = 0;
}

void fb_clip_pop(void) {
    if (clip_depth <= 0) return;
    clip_depth--;
    clip_x = clip_stk[clip_depth][0];
    clip_y = clip_stk[clip_depth][1];
    clip_w = clip_stk[clip_depth][2];
    clip_h = clip_stk[clip_depth][3];
}

void fb_clip_get(int *x, int *y, int *w, int *h) {
    *x = clip_x; *y = clip_y; *w = clip_w; *h = clip_h;
}

void fb_clip_clear(void) {
    clip_x = 0; clip_y = 0; clip_w = g_w; clip_h = g_h;
}

static void clip_cut(int *x, int *y, int *w, int *h) {
    if (*x < clip_x) { *w += *x - clip_x; *x = clip_x; }
    if (*y < clip_y) { *h += *y - clip_y; *y = clip_y; }
    if (*x + *w > clip_x + clip_w) *w = clip_x + clip_w - *x;
    if (*y + *h > clip_y + clip_h) *h = clip_y + clip_h - *y;
}

void fb_pixel(int x, int y, uint32_t rgb) {
    if (!g_ready || x < 0 || y < 0 || x >= g_w || y >= g_h) return;
    if (x < clip_x || y < clip_y || x >= clip_x + clip_w || y >= clip_y + clip_h) return;
    g_pix[y * g_pitch + x] = map_color(rgb);
}

void fb_rect(int x, int y, int w, int h, uint32_t rgb) {
    if (!g_ready) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > g_w) w = g_w - x;
    if (y + h > g_h) h = g_h - y;
    clip_cut(&x, &y, &w, &h);
    if (w <= 0 || h <= 0) return;
    uint32_t c = map_color(rgb);
    uint64_t c2 = ((uint64_t)c << 32) | (uint64_t)c;
    for (int j = 0; j < h; j++) {
        uint32_t *row = g_pix + (y + j) * g_pitch + x;
        int i = 0;
        if (((uintptr_t)row) & 7) { row[0] = c; i = 1; }
        uint64_t *row8 = (uint64_t *)(row + i);
        int n8 = (w - i) >> 1;
        for (int k = 0; k < n8; k++) row8[k] = c2;
        if ((w - i) & 1) row[w - 1] = c;
    }
}

void fb_rect_alpha(int x, int y, int w, int h, uint32_t rgb, uint8_t alpha) {
    if (!g_ready) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > g_w) w = g_w - x;
    if (y + h > g_h) h = g_h - y;
    clip_cut(&x, &y, &w, &h);
    if (w <= 0 || h <= 0) return;
    int r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
    uint32_t a = alpha, inv = 255 - alpha;
    uint32_t ra = r * a, ga = g * a, ba = b * a;
    for (int j = 0; j < h; j++) {
        uint32_t *row = g_pix + (y + j) * g_pitch + x;
        for (int i = 0; i < w; i++) {
            uint32_t p = row[i];
            uint32_t pr = (p >> 16) & 0xFF, pg = (p >> 8) & 0xFF, pb = p & 0xFF;
            row[i] = ((((pr * inv + ra) >> 8) & 0xFF) << 16) |
                     ((((pg * inv + ga) >> 8) & 0xFF) << 8) |
                      (((pb * inv + ba) >> 8) & 0xFF);
        }
    }
}

static const unsigned short *cjk_lookup(unsigned int cp) {
    int lo = 0, hi = FONT_CJK_COUNT - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (font_cjk[mid].cp == cp) return font_cjk[mid].rows;
        if (font_cjk[mid].cp < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return 0;
}

static int utf8_next(const char *s, unsigned int *cp) {
    const unsigned char *p = (const unsigned char *)s;
    if (p[0] < 0x80) { *cp = p[0]; return 1; }
    if ((p[0] & 0xE0) == 0xC0) { *cp = ((unsigned int)(p[0] & 0x1F) << 6) | (p[1] & 0x3F); return 2; }
    if ((p[0] & 0xF0) == 0xE0) {
        *cp = ((unsigned int)(p[0] & 0x0F) << 12) | ((unsigned int)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
        return 3;
    }
    *cp = p[0];
    return 1;
}

int fb_text_width(const char *s) {
    int w = 0;
    if (!s) return 0;
    unsigned int cp;
    while (*s) {
        s += utf8_next(s, &cp);
        w += cp < 0x80 ? 8 : 16;
    }
    return w;
}

void fb_text(int x, int y, const char *s, uint32_t rgb, int scale) {
    if (!g_ready || !s) return;
    int cx = x;
    unsigned int cp;
    while (*s) {
        s += utf8_next(s, &cp);
        if (cp >= 0x80) {
            const unsigned short *rows = cjk_lookup(cp);
            if (rows) {
                for (int gy = 0; gy < 16; gy++) {
                    unsigned short bits = rows[gy];
                    for (int gx = 0; gx < 16; gx++) {
                        if (!(bits & (0x8000 >> gx))) continue;
                        for (int sy = 0; sy < scale; sy++)
                            for (int sx = 0; sx < scale; sx++)
                                fb_pixel(cx + gx * scale + sx, y + gy * scale + sy, rgb);
                    }
                }
            }
            cx += 16 * scale;
            continue;
        }
        unsigned char ch = (unsigned char)cp;
        if (ch < 0x20 || ch > 0x7E) { cx += 8 * scale; continue; }
        const unsigned char *glyph = font8x16[ch - 0x20];
        for (int gy = 0; gy < 16; gy++) {
            unsigned char bits = glyph[gy];
            for (int gx = 0; gx < 8; gx++) {
                if (!(bits & (0x80 >> gx))) continue;
                for (int sy = 0; sy < scale; sy++)
                    for (int sx = 0; sx < scale; sx++)
                        fb_pixel(cx + gx * scale + sx, y + gy * scale + sy, rgb);
            }
        }
        cx += 8 * scale;
    }
}

void fb_rect_surf(struct fb_surface *s, int x, int y, int w, int h, uint32_t rgb) {
    if (!s) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > s->w) w = s->w - x;
    if (y + h > s->h) h = s->h - y;
    if (w <= 0 || h <= 0) return;
    for (int j = 0; j < h; j++) {
        uint32_t *row = s->pix + (y + j) * (s->pitch ? s->pitch : s->w) + x;
        for (int i = 0; i < w; i++) row[i] = rgb;
    }
}

void fb_clear_surf(struct fb_surface *s, uint32_t rgb) {
    if (!s) return;
    for (int j = 0; j < s->h; j++)
        for (int i = 0; i < s->w; i++) s->pix[j * (s->pitch ? s->pitch : s->w) + i] = map_color(rgb);
}

void fb_text_surf(struct fb_surface *surf, int x, int y, const char *t, uint32_t rgb, int scale) {
    if (!surf || !t) return;
    int cx = x;
    while (*t) {
        unsigned char ch = (unsigned char)*t++;
        if (ch < 0x20 || ch > 0x7E) { cx += 8 * scale; continue; }
        const unsigned char *glyph = font8x16[ch - 0x20];
        for (int gy = 0; gy < 16; gy++) {
            unsigned char bits = glyph[gy];
            for (int gx = 0; gx < 8; gx++) {
                if (!(bits & (0x80 >> gx))) continue;
                for (int sy = 0; sy < scale; sy++) {
                    int yy = y + gy * scale + sy;
                    if (yy < 0 || yy >= surf->h) continue;
                    for (int sx = 0; sx < scale; sx++) {
                        int xx = cx + gx * scale + sx;
                        if (xx < 0 || xx >= surf->w) continue;
                        surf->pix[yy * surf->w + xx] = map_color(rgb);
                    }
                }
            }
        }
        cx += 8 * scale;
    }
}

void fb_blit_surface(int dx, int dy, struct fb_surface *surf) {
    if (!g_ready || !surf) return;
    int x0 = dx < 0 ? -dx : 0;
    int y0 = dy < 0 ? -dy : 0;
    int w = surf->w - x0;
    int h = surf->h - y0;
    if (dx + w > g_w) w = g_w - dx;
    if (dy + h > g_h) h = g_h - dy;
    for (int j = y0; j < y0 + h; j++) {
        uint32_t *src = surf->pix + j * surf->w + x0;
        uint32_t *dst = g_pix + (dy + j) * g_pitch + dx + x0;
        for (int i = 0; i < w; i++) dst[i] = src[i];
    }
}


#define TERM_MAX_COLS 160
#define TERM_MAX_ROWS 60

static unsigned char tcell[TERM_MAX_ROWS][TERM_MAX_COLS];
static int g_term_cols;
static int g_term_rows;
static int g_cx;
static int g_cy;
static int g_esc;
static int t_dirty;
static uint32_t g_fg = 0xCFE8FF;
static uint32_t g_bg = 0x0B1220;

int term_cols(void) { return g_term_cols; }
int term_rows(void) { return g_term_rows; }
int term_dirty(void) { return t_dirty; }
void term_clear_dirty(void) { t_dirty = 0; }

void term_set_size(int cols, int rows, uint32_t fg, uint32_t bg) {
    if (cols > TERM_MAX_COLS) cols = TERM_MAX_COLS;
    if (rows > TERM_MAX_ROWS) rows = TERM_MAX_ROWS;
    if (cols < 1 || rows < 1) return;
    g_term_cols = cols;
    g_term_rows = rows;
    g_fg = fg;
    g_bg = bg;
    g_cx = 0;
    g_cy = 0;
    for (int y = 0; y < TERM_MAX_ROWS; y++)
        for (int x = 0; x < TERM_MAX_COLS; x++) tcell[y][x] = 0;
    t_dirty = 1;
}

void term_init(void) {
    int w = g_w / 8;
    int h = g_h / 16;
    int cols = w - 4;
    int rows = h - 5;
    if (cols > TERM_MAX_COLS) cols = TERM_MAX_COLS;
    if (rows > TERM_MAX_ROWS) rows = TERM_MAX_ROWS;
    if (cols < 20) cols = 20;
    if (rows < 10) rows = 10;
    term_set_size(cols, rows, 0xCFE8FF, 0x0B1220);
    fb_clear(g_bg);
}

static void term_newline(void) {
    g_cx = 0;
    g_cy++;
}

static void term_scroll(void) {
    if (g_term_rows <= 0) return;
    for (int y = 1; y < g_term_rows; y++)
        for (int x = 0; x < g_term_cols; x++) tcell[y - 1][x] = tcell[y][x];
    for (int x = 0; x < g_term_cols; x++) tcell[g_term_rows - 1][x] = 0;
}

void term_putc(char c) {
    if (!g_ready) return;
    if (g_esc) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) g_esc = 0;
        return;
    }
    if (c == 0x1B) { g_esc = 1; return; }
    if (c == '\n') { term_newline(); }
    else if (c == '\r') { g_cx = 0; return; }
    else if (c == '\b') { if (g_cx > 0) g_cx--; }
    else if (c >= 0x20 && c <= 0x7E) {
        if (g_cx >= g_term_cols) term_newline();
        if (g_cy >= g_term_rows) term_scroll();
        if (g_cy >= 0 && g_cy < TERM_MAX_ROWS && g_cx >= 0 && g_cx < TERM_MAX_COLS)
            tcell[g_cy][g_cx] = (unsigned char)c;
        g_cx++;
    }
    if (g_cy >= g_term_rows) term_scroll();
    t_dirty = 1;
}

static void fb_put_m(int x, int y, uint32_t rgb) {
    if (!g_ready || x < 0 || y < 0 || x >= g_w || y >= g_h) return;
    g_pix[y * g_pitch + x] = map_color(rgb);
}

void term_render(int x, int y, int cols, int rows) {
    if (!g_ready) return;
    if (cols > g_term_cols) cols = g_term_cols;
    if (rows > g_term_rows) rows = g_term_rows;
    fb_rect(x, y, cols * 8, rows * 16, g_bg);
    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            unsigned char ch = tcell[r][c];
            if (ch < 0x20 || ch > 0x7E) continue;
            const unsigned char *glyph = font8x16[ch - 0x20];
            int px = x + c * 8;
            int py = y + r * 16;
            for (int gy = 0; gy < 16; gy++) {
                unsigned char bits = glyph[gy];
                if (!bits) continue;
                for (int gx = 0; gx < 8; gx++)
                    if (bits & (0x80 >> gx)) fb_put_m(px + gx, py + gy, g_fg);
            }
        }
    }
}

unsigned char term_cell(int r, int c) {
    if (r < 0 || r >= TERM_MAX_ROWS || c < 0 || c >= TERM_MAX_COLS) return 0;
    return tcell[r][c];
}

int term_cols_now(void) { return g_term_cols; }
int term_rows_now(void) { return g_term_rows; }

void term_puts(const char *s) { while (*s) term_putc(*s++); }
