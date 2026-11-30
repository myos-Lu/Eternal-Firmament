#include "rtc.h"
#include "efk.h"

static void outp(unsigned short p, unsigned char v) { __asm__ volatile ("outb %0, %1" : : "a"(v), "Nd"(p)); }
static unsigned char inp(unsigned short p) { unsigned char v; __asm__ volatile ("inb %1, %0" : "=a"(v) : "Nd"(p)); return v; }

static unsigned char cmos_read(unsigned char reg) {
    outp(0x70, (unsigned char)(0x80 | reg));
    return inp(0x71);
}

static unsigned char bcd(unsigned char v) {
    return (unsigned char)((v & 0x0F) + ((v >> 4) * 10));
}

void rtc_read(struct rtc_time *t) {
    for (int i = 0; i < 1000; i++) {
        if (!(cmos_read(0x0A) & 0x80)) break;
        for (volatile int k = 0; k < 5000; k++) { }
    }
    unsigned char s = cmos_read(0x00), m = cmos_read(0x02), h = cmos_read(0x04);
    unsigned char d = cmos_read(0x07), mo = cmos_read(0x08), y = cmos_read(0x09);
    unsigned char w = cmos_read(0x06);
    unsigned char st = cmos_read(0x0B);
    if (!(st & 0x04)) {
        s = bcd(s); m = bcd(m); h = bcd(h);
        d = bcd(d); mo = bcd(mo); y = bcd(y);
    }
    if (!(st & 0x02) && (h & 0x80)) {
        h = (unsigned char)(((h & 0x7F) + 12) % 24);
    }
    t->sec = s; t->min = m; t->hour = h;
    t->day = d; t->month = mo; t->year = y; t->wday = (unsigned char)(w & 0x07);
}
