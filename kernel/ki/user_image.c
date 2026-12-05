#include "efk.h"

#define USER_CODE_BASE 0x400000UL
#define USER_TOP       0x800000UL
#define USER_CODE_RESERVE_PAGES 16
#define USER_STACK_PAGES 16

extern char user_blob_start[];
extern char user_blob_end[];
extern uintptr_t pmm_alloc_page(void);

static uint64_t code_span = 0;

uint64_t user_image_pages(void) {
    return code_span ? (code_span + 4095) / 4096 : 0;
}

static void copy_page(uint64_t phys, char *src, uint64_t len) {
    char *dst = (char *)(uintptr_t)phys;
    for (uint64_t i = 0; i < 4096; i++) dst[i] = 0;
    for (uint64_t i = 0; i < len; i++) dst[i] = src[i];
}

void user_image_load(void) {
    uint64_t size = (uint64_t)(user_blob_end - user_blob_start);

    uint64_t span = size;
    if (span < USER_CODE_RESERVE_PAGES * 4096) span = USER_CODE_RESERVE_PAGES * 4096;
    code_span = span;

    for (uint64_t off = 0; off < span; off += 4096) {
        uint64_t len = 0;
        if (off < size) {
            uint64_t remain = size - off;
            len = remain > 4096 ? 4096 : remain;
        }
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

void user_image_unload(void) {
    if (code_span) {
        for (uint64_t off = 0; off < code_span; off += 4096) {
            uint64_t ph = mmu_virt_to_phys(USER_CODE_BASE + off);
            if (ph) {
                mmu_unmap_page(USER_CODE_BASE + off);
                pmm_free_page((uintptr_t)ph);
            }
        }
        code_span = 0;
    }

    for (int i = 1; i <= USER_STACK_PAGES; i++) {
        uint64_t va = USER_TOP - (uint64_t)i * 4096;
        uint64_t ph = mmu_virt_to_phys(va);
        if (ph) {
            mmu_unmap_page(va);
            pmm_free_page((uintptr_t)ph);
        }
    }
}

uint64_t user_entry_point(void) {
    return USER_CODE_BASE;
}

uint64_t user_stack_top(void) {
    return USER_TOP - 16;
}
