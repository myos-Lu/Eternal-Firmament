#ifndef BOOT_INFO_H
#define BOOT_INFO_H

#include "efk.h"

#define BOOT_INFO_MAGIC   0x544F4F42
#define BOOT_INFO_VERSION 1

struct boot_info {
    unsigned int  magic;
    unsigned int  version;
    void         *system_table;
    void         *mmap;
    unsigned long long mmap_size;
    unsigned long long desc_size;
    void         *fb_addr;
    unsigned int  fb_width;
    unsigned int  fb_height;
    unsigned int  fb_scanline_bytes;
    unsigned int  fb_pixel_format;
    void         *acpi_rsdp;
    const char   *cmdline;
};

#endif
