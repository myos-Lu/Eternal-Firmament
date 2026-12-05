#ifndef WM_H
#define WM_H

#include "efk.h"
#include "fb.h"

#define WM_MAX_WINDOWS 4
#define WM_KIND_BLANK 0
#define WM_KIND_TERM  1

void wm_init(void);
int wm_create_cb(const char *title, int x, int y, int w, int h, int kind,
                 void (*draw)(int x, int y, int w, int h, void *arg), void *arg);
int wm_create_cb2(const char *title, int x, int y, int w, int h, int kind,
                  void (*draw)(int x, int y, int w, int h, void *arg),
                  void *arg,
                  void (*click)(int x, int y, int w, int h, void *arg, int mx, int my));
void wm_set_visible(int id, int v);
int  wm_window_at(int mx, int my);
void wm_raise(int id);
void wm_invalidate(void);
void wm_tick(void);
int wm_focus(void);
int wm_window_count(void);

void wm_putc(char ch);
void wm_term_fast(void);
void wm_second_tick(void);
#endif
