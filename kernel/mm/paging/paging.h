#ifndef PAGING_H
#define PAGING_H

#include "efk.h"

#define LARGE_PAGE_SIZE  0x200000UL
#define PAGE_LOW_MASK    0x0000000000000FFFULL
#define PAGE_SIZE_MASK   PAGE_MASK

#define PHYS_MASK        0x7FFFFFFFFFFFULL
#define ENTRY_MASK       0x1FF
#define PDP_MASK         0x3FFFFFFFFFULL
#define PD_MASK          0x1FFFFFFFULL
#define PT_MASK          PAGE_MASK

#define USER_PML_ACCESS  0x07
#define KERNEL_PML_ACCESS 0x03
#define LARGE_PAGE_BIT   0x80

typedef struct {
    uint64_t present        : 1;
    uint64_t writable       : 1;
    uint64_t user           : 1;
    uint64_t write_through  : 1;
    uint64_t cache_disable  : 1;
    uint64_t accessed       : 1;
    uint64_t dirty          : 1;
    uint64_t huge           : 1;
    uint64_t global         : 1;
    uint64_t available      : 3;
    uint64_t address        : 40;
    uint64_t available_2    : 11;
    uint64_t no_execute     : 1;
} page_entry_bits_t;

typedef union {
    page_entry_bits_t bits;
    uint64_t raw;
} page_entry_t;

#endif
