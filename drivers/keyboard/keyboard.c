#include "keyboard.h"

extern void task_wake_now(task_t *t);

#define KEYBOARD_DATA_PORT   0x60
#define KEYBOARD_STATUS_PORT 0x64
#define KEYBUF_SIZE 128

static char keybuf[KEYBUF_SIZE];
static volatile int head = 0;
static volatile int tail = 0;

static void outb(unsigned short port, unsigned char val) {
    __asm__ volatile ("outb %0, %1" : : "a"(val), "Nd"(port));
}

static unsigned char inb(unsigned short port) {
    unsigned char val;
    __asm__ volatile ("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static char scancode_to_ascii(uint8_t scancode) {
    switch (scancode) {
        case 0x1E: return 'a'; case 0x30: return 'b';
        case 0x2E: return 'c'; case 0x20: return 'd';
        case 0x12: return 'e'; case 0x21: return 'f';
        case 0x22: return 'g'; case 0x23: return 'h';
        case 0x17: return 'i'; case 0x24: return 'j';
        case 0x25: return 'k'; case 0x26: return 'l';
        case 0x32: return 'm'; case 0x31: return 'n';
        case 0x18: return 'o'; case 0x19: return 'p';
        case 0x10: return 'q'; case 0x13: return 'r';
        case 0x1F: return 's'; case 0x14: return 't';
        case 0x16: return 'u'; case 0x2F: return 'v';
        case 0x11: return 'w'; case 0x2D: return 'x';
        case 0x15: return 'y'; case 0x2C: return 'z';
        case 0x0B: return '0'; case 0x02: return '1';
        case 0x03: return '2'; case 0x04: return '3';
        case 0x05: return '4'; case 0x06: return '5';
        case 0x07: return '6'; case 0x08: return '7';
        case 0x09: return '8'; case 0x0A: return '9';
        case 0x0C: return '-';
        case 0x2B: return '\\';
        case 0x39: return ' ';
        case 0x1C: return '\n';
        case 0x0E: return '\b';
        default: return 0;
    }
}

static void keyboard_putchar(char c) {
    int next = (head + 1) % KEYBUF_SIZE;
    if (next != tail) {
        keybuf[head] = c;
        head = next;
    }
}

void keyboard_init(void) {
    head = tail = 0;
    while (inb(KEYBOARD_STATUS_PORT) & 1) {
        inb(KEYBOARD_DATA_PORT);
    }
}

char keyboard_getchar(void) {
    if (head == tail) return 0;
    char c = keybuf[tail];
    tail = (tail + 1) % KEYBUF_SIZE;
    mark_interactive(sched_get_current());
    return c;
}

static task_t *kbd_waiter = NULL;

void keyboard_set_waiter(task_t *t) {
    kbd_waiter = t;
}

void keyboard_interrupt_handler(void) {
    if (!(inb(KEYBOARD_STATUS_PORT) & 1)) return;
    uint8_t scancode = inb(KEYBOARD_DATA_PORT);
    if (scancode & 0x80) return;
    if (scancode == 0xE0 || scancode == 0xE1) return;
    char ch = scancode_to_ascii(scancode);
    if (ch != 0) keyboard_putchar(ch);
    if (kbd_waiter) {
        task_t *w = kbd_waiter;
        kbd_waiter = NULL;
        task_wake_now(w);
    }
}
