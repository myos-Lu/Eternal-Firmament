#include "efk.h"

extern void serial_write(const char *s);

static inline void outw_p(uint16_t port, uint16_t val) {
    __asm__ volatile ("outw %0, %1" : : "a"(val), "Nd"(port));
}

static void halt_forever(void) {
    for (;;) __asm__ volatile ("cli; hlt");
}

void power_off(void) {
    serial_write("POWER: ACPI S5, shutting down\r\n");
    outw_p(0x604, 0x2000);
    outw_p(0xB004, 0x2000);
    outw_p(0x4004, 0x3400);
    halt_forever();
}

void power_reboot_acpi(void) {
    serial_write("POWER: ACPI reset\r\n");
    outw_p(0x604, 0x0400);
    outw_p(0xB004, 0x0400);
    __asm__ volatile ("outb %0, %1" : : "a"((uint8_t)0xFE), "Nd"((uint16_t)0x64));
    halt_forever();
}
