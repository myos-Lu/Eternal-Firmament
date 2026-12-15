#include "paging.h"

#ifndef NULL
#define NULL ((void*)0)
#endif

extern void *memset(void *s, int c, size_t n);
extern void serial_write(const char *s);
extern void serial_print_hex(uint64_t val);

static page_entry_t pml4_table[512] __attribute__((aligned(4096)));
static page_entry_t pdp_table[512]  __attribute__((aligned(4096)));
static page_entry_t pd_table[512]   __attribute__((aligned(4096)));
static page_entry_t pt_tables[32][512] __attribute__((aligned(4096)));

static page_entry_t *kernel_pml4 = NULL;

page_entry_t* mmu_get_pte(uint64_t virt_addr, int make) {
    if (!kernel_pml4) return NULL;

    uint64_t page_addr = virt_addr >> PAGE_SHIFT;
    unsigned int pml4_idx = (page_addr >> 27) & ENTRY_MASK;
    unsigned int pdp_idx  = (page_addr >> 18) & ENTRY_MASK;
    unsigned int pd_idx   = (page_addr >> 9)  & ENTRY_MASK;
    unsigned int pt_idx   = page_addr & ENTRY_MASK;

    page_entry_t *pml4 = kernel_pml4;
    if (!pml4[pml4_idx].bits.present) {
        if (!make) return NULL;
        uint64_t new_page = pmm_alloc_page();
        if (!new_page) return NULL;
        memset((void*)(uintptr_t)new_page, 0, PAGE_SIZE);
        pml4[pml4_idx].raw = new_page | USER_PML_ACCESS;
    }
    page_entry_t *pdp = (page_entry_t*)(uintptr_t)(pml4[pml4_idx].bits.address << PAGE_SHIFT);

    if (!pdp[pdp_idx].bits.present) {
        if (!make) return NULL;
        uint64_t new_page = pmm_alloc_page();
        if (!new_page) return NULL;
        memset((void*)(uintptr_t)new_page, 0, PAGE_SIZE);
        pdp[pdp_idx].raw = new_page | USER_PML_ACCESS;
    }
    if (pdp[pdp_idx].bits.huge) return NULL;
    page_entry_t *pd = (page_entry_t*)(uintptr_t)(pdp[pdp_idx].bits.address << PAGE_SHIFT);

    if (!pd[pd_idx].bits.present) {
        if (!make) return NULL;
        uint64_t new_page = pmm_alloc_page();
        if (!new_page) return NULL;
        memset((void*)(uintptr_t)new_page, 0, PAGE_SIZE);
        pd[pd_idx].raw = new_page | USER_PML_ACCESS;
    }
    if (pd[pd_idx].bits.huge) return NULL;
    page_entry_t *pt = (page_entry_t*)(uintptr_t)(pd[pd_idx].bits.address << PAGE_SHIFT);

    return &pt[pt_idx];
}

static page_entry_t mmio_pd[512] __attribute__((aligned(4096)));

void mmu_map_mmio(uint64_t base, uint64_t size) {
    uint64_t start = base & ~0x1FFFFFULL;
    uint64_t end = base + size;
    unsigned int pdp_idx = (unsigned int)((start >> 30) & ENTRY_MASK);
    page_entry_t *pdp = (page_entry_t *)(uintptr_t)(kernel_pml4[0].bits.address << PAGE_SHIFT);
    if (!pdp[pdp_idx].bits.present) {
        for (int i = 0; i < 512; i++) mmio_pd[i].raw = 0;
        pdp[pdp_idx].raw = ((uint64_t)(uintptr_t)mmio_pd) | KERNEL_PML_ACCESS;
    }
    page_entry_t *pd = (page_entry_t *)(uintptr_t)(pdp[pdp_idx].bits.address << PAGE_SHIFT);
    for (uint64_t a = start; a < end; a += 0x200000) {
        unsigned int idx = (unsigned int)((a >> 21) & ENTRY_MASK);
        pd[idx].raw = (a & 0x000FFFFFFFFFF000ULL) | KERNEL_PML_ACCESS | 0x10 | 0x80;
    }
    mmu_invalidate_page(base);
}

void mmu_map_huge_page(uint64_t virt_addr, uint64_t phys_addr, uint64_t flags) {
    unsigned int pml4_idx = (virt_addr >> 39) & ENTRY_MASK;
    unsigned int pdp_idx  = (virt_addr >> 30) & ENTRY_MASK;
    unsigned int pd_idx   = (virt_addr >> 21) & ENTRY_MASK;
    if (pml4_idx != 0) return;
    page_entry_t *pdp = (page_entry_t *)(uintptr_t)(kernel_pml4[0].bits.address << PAGE_SHIFT);
    if (!pdp[pdp_idx].bits.present) {
        uint64_t new_page = pmm_alloc_page();
        if (!new_page) return;
        memset((void *)(uintptr_t)new_page, 0, PAGE_SIZE);
        pdp[pdp_idx].raw = new_page | KERNEL_PML_ACCESS;
    }
    if (pdp[pdp_idx].bits.huge) return;
    page_entry_t *pd = (page_entry_t *)(uintptr_t)(pdp[pdp_idx].bits.address << PAGE_SHIFT);
    uint64_t phys = phys_addr & 0x000FFFFFFFFFF000ULL;
    pd[pd_idx].raw = phys | flags | 0x80;
    mmu_invalidate_page(virt_addr);
}

void mmu_map_page(uint64_t virt_addr, uint64_t phys_addr, uint64_t flags) {
    page_entry_t *pte = mmu_get_pte(virt_addr, 1);
    if (!pte) return;

    pte->raw = 0;
    pte->bits.present = 1;
    pte->bits.writable = (flags & 0x02) ? 1 : 0;
    pte->bits.user     = (flags & 0x04) ? 1 : 0;
    pte->bits.address  = phys_addr >> PAGE_SHIFT;

    mmu_invalidate_page(virt_addr);
}

static void mark_user_path(uint64_t virt_addr) {
    uint64_t page_addr = virt_addr >> PAGE_SHIFT;
    unsigned int pml4_idx = (page_addr >> 27) & ENTRY_MASK;
    unsigned int pdp_idx  = (page_addr >> 18) & ENTRY_MASK;
    unsigned int pd_idx   = (page_addr >> 9)  & ENTRY_MASK;

    kernel_pml4[pml4_idx].bits.user = 1;
    page_entry_t *pdp = (page_entry_t*)(uintptr_t)(kernel_pml4[pml4_idx].bits.address << PAGE_SHIFT);
    pdp[pdp_idx].bits.user = 1;
    if (pdp[pdp_idx].bits.huge) return;
    page_entry_t *pd = (page_entry_t*)(uintptr_t)(pdp[pdp_idx].bits.address << PAGE_SHIFT);
    pd[pd_idx].bits.user = 1;
}

void mmu_map_user(uint64_t virt_addr, uint64_t phys_addr, int writable) {
    page_entry_t *pte = mmu_get_pte(virt_addr, 1);
    if (!pte) return;
    mark_user_path(virt_addr);

    pte->raw = 0;
    pte->bits.present = 1;
    pte->bits.writable = writable ? 1 : 0;
    pte->bits.user = 1;
    pte->bits.address = phys_addr >> PAGE_SHIFT;

    mmu_invalidate_page(virt_addr);
}

void mmu_unmap_page(uint64_t virt_addr) {
    page_entry_t *pte = mmu_get_pte(virt_addr, 0);
    if (!pte || !pte->bits.present) return;
    pte->raw = 0;
    mmu_invalidate_page(virt_addr);
}

uint64_t mmu_virt_to_phys(uint64_t virt_addr) {
    page_entry_t *pte = mmu_get_pte(virt_addr, 0);
    if (!pte || !pte->bits.present) return 0;
    return ((uint64_t)pte->bits.address << PAGE_SHIFT) | (virt_addr & PAGE_LOW_MASK);
}

void mmu_invalidate_page(uint64_t virt_addr) {
    __asm__ volatile ("invlpg (%0)" : : "r"(virt_addr) : "memory");
}

void mmu_init_page_tables(void) {
    serial_write("Initializing page tables.\r\n");

    kernel_pml4 = pml4_table;
    memset((void*)kernel_pml4, 0, PAGE_SIZE);
    memset((void*)pdp_table, 0, PAGE_SIZE);
    memset((void*)pd_table, 0, PAGE_SIZE);
    memset((void*)pt_tables, 0, sizeof(pt_tables));

    uint64_t pml4_phys = (uint64_t)(uintptr_t)pml4_table;
    uint64_t pdp_phys  = (uint64_t)(uintptr_t)pdp_table;
    uint64_t pd_phys   = (uint64_t)(uintptr_t)pd_table;

    kernel_pml4[0].raw = pdp_phys | KERNEL_PML_ACCESS;
    pdp_table[0].raw   = pd_phys  | KERNEL_PML_ACCESS;
    kernel_pml4[510].raw = pdp_phys | KERNEL_PML_ACCESS;

    serial_write("Setting up identity map, 0x0 - 0x4000000 4K, 0x4000000 - 0x40000000 2M\r\n");
    for (int i = 0; i < 32; i++) {
        uint64_t pt_phys = (uint64_t)(uintptr_t)pt_tables[i];
        pd_table[i].raw = pt_phys | KERNEL_PML_ACCESS;
        for (int j = 0; j < 512; j++) {
            uint64_t phys = ((uint64_t)i << 21) | ((uint64_t)j << 12);
            pt_tables[i][j].raw = phys | KERNEL_PML_ACCESS;
        }
    }
    for (int i = 32; i < 512; i++) {
        uint64_t phys = ((uint64_t)i) << 21;
        pd_table[i].raw = phys | KERNEL_PML_ACCESS | 0x80;
    }

    serial_write("Loading CR3, switching stack\r\n");
    __asm__ volatile (
        "movq %0, %%cr3\n"
        "movq %%cr0, %%rax\n"
        "bts  $31, %%rax\n"
        "movq %%rax, %%cr0\n"
        :
        : "r"(pml4_phys)
        : "rax", "memory"
    );

    serial_write("Paging enabled. Returning to kernel.\r\n");
}

void mmu_page_fault_handler(uint64_t fault_addr, uint64_t error_code) {
    uint64_t page_base = fault_addr & PAGE_MASK;
    uint64_t phys = pmm_alloc_page();
    if (!phys) {
        serial_write("Out of memory in page fault handler\r\n");
        while (1) __asm__ volatile ("hlt");
    }

    unsigned int flags = KERNEL_PML_ACCESS;
    if (error_code & 0x04) {
        flags = USER_PML_ACCESS;
    }
    if (error_code & 0x02) {
        flags |= 0x02;
    }

    serial_write("Page fault at ");
    serial_print_hex(fault_addr);
    serial_write(", mapping to phys ");
    serial_print_hex(phys);
    serial_write("\r\n");

    mmu_map_page(page_base, phys, flags);
}
