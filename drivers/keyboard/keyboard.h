#ifndef KEYBOARD_H
#define KEYBOARD_H

#include "efk.h"

void keyboard_init(void);
char keyboard_getchar(void);
void keyboard_set_waiter(task_t *t);
void keyboard_interrupt_handler(void);
int serial_input_pending(void);
char serial_input_getchar(void);
void serial_input_poll(void);

#endif
