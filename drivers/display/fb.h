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
void fb_rect(int x, int y, int w, int h, uint32_t rgb);
void fb_rect_alpha(int x, int y, int w, int h, uint32_t rgb, uint8_t alpha);
void fb_text(int x, int y, const char *s, uint32_t rgb, int scale);
void fb_text_surf(struct fb_surface *surf, int x, int y, const char *text, uint32_t rgb, int scale);
void fb_rect_surf(struct fb_surface *s, int x, int y, int w, int h, uint32_t rgb);
void fb_clear_surf(struct fb_surface *s, uint32_t rgb);
void fb_blit_surface(int dx, int dy, struct fb_surface *s);

void term_init(void);
void term_putc(char c);
void term_puts(const char *s);
int term_cols(void);
int term_rows(void);
struct fb_surface *term_surface(void);

#endif
