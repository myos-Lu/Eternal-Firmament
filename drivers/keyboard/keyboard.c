#include "keyboard.h"
#include "keycode.h"

extern int wm_key(int code);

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

static int shift_down = 0;
static int ctrl_down = 0;
static int e0_prefix = 0;

static char shifted(char base, char with_shift) {
    return shift_down ? with_shift : base;
}

static char scancode_to_ascii(uint8_t scancode) {
    switch (scancode) {
        case 0x1E: return shifted('a', 'A'); case 0x30: return shifted('b', 'B');
        case 0x2E: return shifted('c', 'C'); case 0x20: return shifted('d', 'D');
        case 0x12: return shifted('e', 'E'); case 0x21: return shifted('f', 'F');
        case 0x22: return shifted('g', 'G'); case 0x23: return shifted('h', 'H');
        case 0x17: return shifted('i', 'I'); case 0x24: return shifted('j', 'J');
        case 0x25: return shifted('k', 'K'); case 0x26: return shifted('l', 'L');
        case 0x32: return shifted('m', 'M'); case 0x31: return shifted('n', 'N');
        case 0x18: return shifted('o', 'O'); case 0x19: return shifted('p', 'P');
        case 0x10: return shifted('q', 'Q'); case 0x13: return shifted('r', 'R');
        case 0x1F: return shifted('s', 'S'); case 0x14: return shifted('t', 'T');
        case 0x16: return shifted('u', 'U'); case 0x2F: return shifted('v', 'V');
        case 0x11: return shifted('w', 'W'); case 0x2D: return shifted('x', 'X');
        case 0x15: return shifted('y', 'Y'); case 0x2C: return shifted('z', 'Z');

        case 0x0B: return shifted('0', ')'); case 0x02: return shifted('1', '!');
        case 0x03: return shifted('2', '@'); case 0x04: return shifted('3', '#');
        case 0x05: return shifted('4', '$'); case 0x06: return shifted('5', '%');
        case 0x07: return shifted('6', '^'); case 0x08: return shifted('7', '&');
        case 0x09: return shifted('8', '*'); case 0x0A: return shifted('9', '(');

        case 0x0C: return shifted('-', '_');
        case 0x0D: return shifted('=', '+');
        case 0x35: return shifted('/', '?');
        case 0x1B: return shifted('[', '{');
        case 0x1A: return shifted(']', '}');
        case 0x2B: return shifted('\\', '|');
        case 0x27: return shifted(';', ':');
        case 0x28: return shifted('\'', '"');
        case 0x33: return shifted(',', '<');
        case 0x34: return shifted('.', '>');

        case 0x0F: return '\t';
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

#define COM1_LSR 0x3FD
#define COM1_DATA 0x3F8

int serial_input_pending(void) {
    return (inb(COM1_LSR) & 1) != 0;
}

char serial_input_getchar(void) {
    if (!serial_input_pending()) return 0;
    return (char)inb(COM1_DATA);
}

void serial_input_poll(void) {
    if (!kbd_waiter) return;
    if (!serial_input_pending()) return;
    task_t *w = kbd_waiter;
    kbd_waiter = NULL;
    task_wake_now(w);
}

void keyboard_interrupt_handler(void) {
    if (!(inb(KEYBOARD_STATUS_PORT) & 1)) return;
    uint8_t scancode = inb(KEYBOARD_DATA_PORT);
    if (scancode == 0xE0 || scancode == 0xE1) { e0_prefix = (scancode == 0xE0); return; }
    if (scancode & 0x80) {
        uint8_t base = scancode & 0x7F;
        e0_prefix = 0;
        if (base == 0x2A || base == 0x36) shift_down = 0;
        if (base == 0x1D) ctrl_down = 0;
        return;
    }
    if (scancode == 0x2A || scancode == 0x36) { shift_down = 1; return; }
    if (scancode == 0x1D) { ctrl_down = 1; e0_prefix = 0; return; }

    if (e0_prefix) {
        e0_prefix = 0;
        if (scancode == 0x1D) { ctrl_down = 1; return; }
        int code = 0;
        if (scancode == 0x48) code = KEY_UP;
        else if (scancode == 0x50) code = KEY_DOWN;
        else if (scancode == 0x4B) code = KEY_LEFT;
        else if (scancode == 0x4D) code = KEY_RIGHT;
        else if (scancode == 0x47) code = KEY_HOME;
        else if (scancode == 0x4F) code = KEY_END;
        else if (scancode == 0x53) code = KEY_DEL;
        else if (scancode == 0x49) code = KEY_PGUP;
        else if (scancode == 0x51) code = KEY_PGDN;
        else return;
        if (wm_key(code)) return;
        if (code == KEY_UP) { keyboard_putchar(0x1B); keyboard_putchar('['); keyboard_putchar('A'); }
        else if (code == KEY_DOWN) { keyboard_putchar(0x1B); keyboard_putchar('['); keyboard_putchar('B'); }
        else if (code == KEY_LEFT) { keyboard_putchar(0x1B); keyboard_putchar('['); keyboard_putchar('D'); }
        else if (code == KEY_RIGHT) { keyboard_putchar(0x1B); keyboard_putchar('['); keyboard_putchar('C'); }
        else if (code == KEY_HOME) { keyboard_putchar(0x1B); keyboard_putchar('['); keyboard_putchar('H'); }
        else if (code == KEY_END) { keyboard_putchar(0x1B); keyboard_putchar('['); keyboard_putchar('F'); }
        else if (code == KEY_DEL) { keyboard_putchar(0x1B); keyboard_putchar('['); keyboard_putchar('3'); keyboard_putchar('~'); }
        if (kbd_waiter) {
            task_t *w = kbd_waiter;
            kbd_waiter = NULL;
            task_wake_now(w);
        }
        return;
    }
    if (scancode == 0xE0 || scancode == 0xE1) return;
    char ch = scancode_to_ascii(scancode);
    if (ctrl_down && ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 1);
    if (ctrl_down && ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 1);
    if (ch == '\t') {
        if (wm_key(KEY_TAB)) return;
    }
    if (ch != 0 && wm_key((int)(unsigned char)ch)) return;
    if (ch != 0) keyboard_putchar(ch);
    if (kbd_waiter) {
        task_t *w = kbd_waiter;
        kbd_waiter = NULL;
        task_wake_now(w);
    }
}
