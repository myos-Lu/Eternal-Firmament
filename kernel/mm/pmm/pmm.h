#ifndef PMM_H
#define PMM_H

#include "efk.h"

typedef struct {
    uint32_t type;
    uint32_t pad;
    uint64_t phys_start;
    uint64_t virt_start;
    uint64_t num_pages;
    uint64_t attribute;
} EFI_MEMORY_DESCRIPTOR;

#endif
