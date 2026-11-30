#ifndef KEYBOARD_H
#define KEYBOARD_H

#include "efk.h"

void keyboard_init(void);
char keyboard_getchar(void);
void keyboard_set_waiter(task_t *t);
void keyboard_interrupt_handler(void);

#endif
