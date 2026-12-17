#ifndef FB_H
#define FB_H

#include "efk.h"
#include "boot_info.h"

struct fb_surface {
    uint32_t *pix;
    int w;
    int h;
    int pitch;
};

int fb_init(struct boot_info *info);
int fb_ready(void);
int fb_width(void);
int fb_height(void);
uint32_t *fb_pixels(void);
int fb_pitch_px(void);
void fb_clear(uint32_t rgb);
void fb_pixel(int x, int y, uint32_t rgb);
void fb_clip_set(int x, int y, int w, int h);
void fb_clip_clear(void);
void fb_clip_push(int x, int y, int w, int h);
void fb_clip_pop(void);
void fb_clip_get(int *x, int *y, int *w, int *h);
void fb_rect(int x, int y, int w, int h, uint32_t rgb);
void fb_rect_alpha(int x, int y, int w, int h, uint32_t rgb, uint8_t alpha);
void fb_text(int x, int y, const char *s, uint32_t rgb, int scale);
int fb_text_width(const char *s);
void fb_text_surf(struct fb_surface *surf, int x, int y, const char *text, uint32_t rgb, int scale);
void fb_rect_surf(struct fb_surface *s, int x, int y, int w, int h, uint32_t rgb);
void fb_clear_surf(struct fb_surface *s, uint32_t rgb);
void fb_blit_surface(int dx, int dy, struct fb_surface *s);

void term_init(void);
void term_set_size(int cols, int rows, uint32_t fg, uint32_t bg);
int term_cols(void);
int term_rows(void);
int term_dirty(void);
void term_clear_dirty(void);
void term_render(int x, int y, int cols, int rows);
void term_putc(char c);
void term_puts(const char *s);
int term_cols(void);
int term_rows(void);
struct fb_surface *term_surface(void);

unsigned char term_cell(int r, int c);
int term_cols_now(void);
int term_rows_now(void);
#endif
