#ifndef MOUSE_H
#define MOUSE_H

#include "efk.h"

int mouse_init(void);
void mouse_set_bounds(int w, int h);
void mouse_irq(void);
int mouse_x(void);
int mouse_y(void);
int mouse_buttons(void);
int mouse_ready(void);

#endif
