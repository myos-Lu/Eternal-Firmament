#include "efk.h"

#define USER_CODE_BASE 0x400000UL
#define USER_TOP       0x800000UL
#define USER_STACK_PAGES 4

extern char user_blob_start[];
extern char user_blob_end[];
extern uintptr_t pmm_alloc_page(void);

static void copy_page(uint64_t phys, char *src, uint64_t len) {
    char *dst = (char *)(uintptr_t)phys;
    for (uint64_t i = 0; i < 4096; i++) dst[i] = 0;
    for (uint64_t i = 0; i < len; i++) dst[i] = src[i];
}

void user_image_load(void) {
    uint64_t size = (uint64_t)(user_blob_end - user_blob_start);

    for (uint64_t off = 0; off < size; off += 4096) {
        uint64_t remain = size - off;
        uint64_t len = remain > 4096 ? 4096 : remain;
        uintptr_t phys = pmm_alloc_page();
        if (!phys) return;
        copy_page((uint64_t)phys, user_blob_start + off, len);
        mmu_map_user(USER_CODE_BASE + off, (uint64_t)phys, 0);
    }

    for (int i = 1; i <= USER_STACK_PAGES; i++) {
        uintptr_t phys = pmm_alloc_page();
        if (!phys) return;
        copy_page((uint64_t)phys, 0, 0);
        mmu_map_user(USER_TOP - (uint64_t)i * 4096, (uint64_t)phys, 1);
    }
}

uint64_t user_entry_point(void) {
    return USER_CODE_BASE;
}

uint64_t user_stack_top(void) {
    return USER_TOP - 16;
}
