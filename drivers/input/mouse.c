#include "mouse.h"

#define PS2_STATUS 0x64
#define PS2_DATA   0x60

static void outb_(uint16_t p, uint8_t v) { __asm__ volatile ("outb %0, %1" : : "a"(v), "Nd"(p)); }
static uint8_t inb_(uint16_t p) { uint8_t v; __asm__ volatile ("inb %1, %0" : "=a"(v) : "Nd"(p)); return v; }

static void io_wait(void) { for (int i = 0; i < 2000; i++) __asm__ volatile ("pause"); }

static int wait_write(void) {
    for (int i = 0; i < 200000; i++) {
        if (!(inb_(PS2_STATUS) & 0x02)) return 0;
        io_wait();
    }
    return -1;
}

static int wait_read(void) {
    for (int i = 0; i < 200000; i++) {
        if (inb_(PS2_STATUS) & 0x01) return 0;
        io_wait();
    }
    return -1;
}

static void mouse_cmd(uint8_t c) {
    wait_write();
    outb_(PS2_STATUS, 0xD4);
    wait_write();
    outb_(PS2_DATA, c);
    wait_read();
    (void)inb_(PS2_DATA);
}

static int g_x = 512;
static int g_y = 384;
static int g_buttons;
static int g_ready;
static int g_maxx = 1023;
static int g_maxy = 767;
static uint8_t pkt[3];
static int pkt_i;

static int limit(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

int mouse_init(void) {
    wait_write();
    outb_(PS2_STATUS, 0xA8);
    io_wait();

    wait_write();
    outb_(PS2_STATUS, 0x20);
    wait_read();
    uint8_t cfg = inb_(PS2_DATA);
    cfg |= 0x02;
    cfg &= (uint8_t)~0x20;
    wait_write();
    outb_(PS2_STATUS, 0x60);
    wait_write();
    outb_(PS2_DATA, cfg);

    mouse_cmd(0xF6);
    mouse_cmd(0xF4);

    wait_write();
    outb_(0x21, 0xF8);
    wait_write();
    outb_(0xA1, 0xEF);

    pkt_i = 0;
    g_buttons = 0;
    g_ready = 1;
    return 0;
}

void mouse_set_bounds(int w, int h) { if (w > 0) g_maxx = w - 1; if (h > 0) g_maxy = h - 1; }

int mouse_ready(void) { return g_ready; }
int mouse_x(void) { return g_x; }
int mouse_y(void) { return g_y; }
int mouse_buttons(void) { return g_buttons; }

void mouse_irq(void) {
    uint8_t st = inb_(PS2_STATUS);
    if (!(st & 0x20)) return;
    uint8_t b = inb_(PS2_DATA);
    if (pkt_i == 0 && !(b & 0x08)) return;
    pkt[pkt_i++] = b;
    if (pkt_i < 3) return;
    pkt_i = 0;

    int dx = (int)pkt[1];
    int dy = (int)pkt[2];
    if (pkt[0] & 0x10) dx -= 256;
    if (pkt[0] & 0x20) dy -= 256;

    g_x = limit(g_x + dx, 0, g_maxx);
    g_y = limit(g_y - dy, 0, g_maxy);
    g_buttons = pkt[0] & 0x07;
}
