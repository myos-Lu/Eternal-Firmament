#include "pmm.h"

#define NULL ((void*)0)

static uint32_t *bitmap = NULL;
static size_t total_frames = 0;
static size_t total_memory = 0;
static size_t used_memory = 0;
static uintptr_t first_free_frame = 0;
static uintptr_t bitmap_frames = 0;

#define PAGE_SIZE 4096
#define PAGE_SHIFT 12

#define INDEX(b)  ((b) >> 5)
#define OFFSET(b) ((b) & 31)

static void bitmap_set(uintptr_t frame) {
    if (frame >= total_frames) return;
    uint32_t mask = 1 << OFFSET(frame);
    bitmap[INDEX(frame)] |= mask;
}

static void bitmap_clear(uintptr_t frame) {
    if (frame >= total_frames) return;
    uint32_t mask = 1 << OFFSET(frame);
    bitmap[INDEX(frame)] &= ~mask;
    if (frame < first_free_frame) first_free_frame = frame;
}

static int bitmap_test(uintptr_t frame) {
    if (frame >= total_frames) return 1;
    uint32_t mask = 1 << OFFSET(frame);
    return !!(bitmap[INDEX(frame)] & mask);
}

static uintptr_t bitmap_find_free(void) {
    for (size_t i = INDEX(first_free_frame); i < INDEX(total_frames); i++) {
        if (bitmap[i] != 0xFFFFFFFF) {
            for (size_t j = 0; j < 32; j++) {
                uintptr_t frame = (i << 5) + j;
                if (frame >= total_frames) return (uintptr_t)-1;
                if (!(bitmap[i] & (1 << j))) {
                    first_free_frame = frame + 1;
                    return frame;
                }
            }
        }
    }
    return (uintptr_t)-1;
}

#define EFI_CONVENTIONAL_MEMORY 7

static void pmm_mark_ranges(void) {
    first_free_frame = 0;
    total_memory = 0;
    used_memory  = 0;
    for (size_t i = 0; i < total_frames; i++) {
        if (!bitmap_test(i)) total_memory += PAGE_SIZE;
        else used_memory += PAGE_SIZE;
    }
}

static void bitmap_reserve_kernel(void) {
    extern char kernel_phys_end[];
    uintptr_t kernel_end_addr = (uintptr_t)kernel_phys_end;
    uintptr_t kernel_end_page = (kernel_end_addr + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

    for (uintptr_t addr = 0x100000; addr < kernel_end_page; addr += PAGE_SIZE) {
        bitmap_set(addr >> PAGE_SHIFT);
    }
    for (uintptr_t addr = 0; addr < 0x100000; addr += PAGE_SIZE) {
        bitmap_set(addr >> PAGE_SHIFT);
    }
}

void pmm_init_uefi(void *memory_map, uint64_t map_size, uint64_t desc_size) {
    EFI_MEMORY_DESCRIPTOR *desc = (EFI_MEMORY_DESCRIPTOR*)memory_map;
    uint64_t entries = map_size / desc_size;

    uintptr_t max_phys = 0;
    for (uint64_t i = 0; i < entries; i++) {
        EFI_MEMORY_DESCRIPTOR *d = (EFI_MEMORY_DESCRIPTOR*)((uint8_t*)desc + i * desc_size);
        uintptr_t end = d->phys_start + (d->num_pages << 12);
        if (end > max_phys) max_phys = end;
    }

    total_frames = max_phys >> 12;
    bitmap_frames = (total_frames / 8 + PAGE_SIZE - 1) / PAGE_SIZE;

    extern char end[];
    bitmap = (uint32_t*)(((uintptr_t)&end + 0x1FFF) & ~0xFFF);
    for (size_t i = 0; i < bitmap_frames * PAGE_SIZE / sizeof(uint32_t); i++) {
        bitmap[i] = 0xFFFFFFFF;
    }

    for (uint64_t i = 0; i < entries; i++) {
        EFI_MEMORY_DESCRIPTOR *d = (EFI_MEMORY_DESCRIPTOR*)((uint8_t*)desc + i * desc_size);
        if (d->type == EFI_CONVENTIONAL_MEMORY) {
            for (uint64_t page = d->phys_start; page < d->phys_start + (d->num_pages << 12); page += PAGE_SIZE) {
                bitmap_clear(page >> PAGE_SHIFT);
            }
        }
    }

    bitmap_reserve_kernel();
    pmm_mark_ranges();
}

void pmm_init_hardcoded(void) {
    total_memory = 256 * 1024 * 1024;
    total_frames = total_memory / PAGE_SIZE;

    bitmap_frames = (total_frames / 8 + PAGE_SIZE - 1) / PAGE_SIZE;

    extern char end[];
    bitmap = (uint32_t*)(((uintptr_t)&end + 0x1FFF) & ~0xFFF);

    for (size_t i = 0; i < total_frames / 8; i++) {
        bitmap[i] = 0xFFFFFFFF;
    }

    bitmap_reserve_kernel();

    extern char kernel_phys_end[];
    uintptr_t kernel_end_addr = (uintptr_t)kernel_phys_end;
    uintptr_t kernel_end = (kernel_end_addr + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

    uintptr_t usable_start = kernel_end;
    for (uintptr_t addr = usable_start; addr < total_memory; addr += PAGE_SIZE) {
        bitmap_clear(addr >> PAGE_SHIFT);
    }

    pmm_mark_ranges();
}

uintptr_t pmm_alloc_page(void) {
    uintptr_t frame = bitmap_find_free();
    if (frame == (uintptr_t)-1) return 0;
    bitmap_set(frame);
    used_memory += PAGE_SIZE;
    { extern void sched_proc_account_pages(int); sched_proc_account_pages(1); }
    return frame << PAGE_SHIFT;
}

uintptr_t pmm_alloc_pages(size_t n) {
    if (n == 0) return 0;
    if (n == 1) return pmm_alloc_page();
    size_t start = first_free_frame;
    while (start + n <= total_frames) {
        size_t i = 0;
        while (i < n && !bitmap_test(start + i)) i++;
        if (i == n) {
            for (size_t j = 0; j < n; j++) bitmap_set(start + j);
            used_memory += PAGE_SIZE * n;
            { extern void sched_proc_account_pages(int); sched_proc_account_pages((int)n); }
            first_free_frame = start + n;
            return start << PAGE_SHIFT;
        }
        start += i + 1;
    }
    return 0;
}

void pmm_free_pages(uintptr_t phys, size_t n) {
    for (size_t i = 0; i < n; i++) pmm_free_page(phys + i * PAGE_SIZE);
}

void pmm_free_page(uintptr_t phys) {
    uintptr_t frame = phys >> PAGE_SHIFT;
    bitmap_clear(frame);
    if (used_memory >= PAGE_SIZE) used_memory -= PAGE_SIZE;
}

size_t pmm_total_memory(void) { return total_memory; }
size_t pmm_used_memory(void)  { return used_memory; }
