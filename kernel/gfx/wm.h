#ifndef WM_H
#define WM_H

#include "efk.h"
#include "fb.h"

#define WM_MAX_WINDOWS 4

void wm_init(void);
int wm_create(const char *title, int x, int y, int w, int h, uint32_t *buf, uint32_t bg);
struct fb_surface *wm_surface(int id);
void wm_status_set(const char **lines, int count);
void wm_invalidate(void);
void wm_tick(void);
int wm_focus(void);

#endif
