#ifndef LAUNCHER_H
#define LAUNCHER_H

#include "efk.h"

#define LAUNCH_MAX 6

void launcher_init(void);
void launcher_bind(int slot, int win_id);
void launcher_draw(int sw, int sh);
int  launcher_click(int mx, int my);
int  launcher_slot_at(int mx, int my);
int  launcher_count(void);
const char *launcher_name(int i);

#endif