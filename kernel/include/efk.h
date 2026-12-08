#ifndef EFK_H
#define EFK_H

typedef unsigned char      uint8_t;
typedef unsigned short     uint16_t;
typedef unsigned int       uint32_t;
typedef unsigned long long uint64_t;
typedef unsigned long      size_t;
typedef unsigned long long uintptr_t;

#ifndef NULL
#define NULL ((void*)0)
#endif

#define PAGE_SIZE      4096
#define PAGE_SHIFT     12
#define PAGE_MASK      0xFFFFFFFFFFFFF000ULL
#define PAGE_ALIGN_UP(addr)   (((addr) + PAGE_SIZE - 1) & PAGE_MASK)
#define PAGE_ALIGN_DOWN(addr) ((addr) & PAGE_MASK)

#define MIN(a,b) ((a) < (b) ? (a) : (b))
#define MAX(a,b) ((a) > (b) ? (a) : (b))
#define ALIGN_UP(x, align)   (((x) + (align) - 1) & ~((align) - 1))
#define ALIGN_DOWN(x, align) ((x) & ~((align) - 1))

#define BIT(n)          (1ULL << (n))
#define BIT_SET(v, n)   ((v) |= BIT(n))
#define BIT_CLEAR(v, n) ((v) &= ~BIT(n))
#define BIT_TEST(v, n)  (((v) >> (n)) & 1)

#define ARRAY_SIZE(arr) (sizeof(arr) / sizeof((arr)[0]))
#define TRUE  1
#define FALSE 0

typedef struct task_struct task_t;

struct regs {
    uint64_t rax, rbx, rcx, rdx, rbp, rsi, rdi, r8;
    uint64_t r9, r10, r11, r12, r13, r14, r15;
    uint64_t int_no, err_code;
    uint64_t rip, cs, rflags, rsp, ss;
} __attribute__((packed));

void serial_write(const char *s);
void serial_print_hex(uint64_t val);

void pmm_init_uefi(void *memory_map, uint64_t map_size, uint64_t desc_size);
struct task_info {
    uint64_t id;
    uint64_t state;
    uint64_t pillar;
    uint64_t dip;
    char name[16];
} __attribute__((packed));

struct task_stat {
    uint64_t id;
    uint64_t strength;
    uint64_t dip;
    uint64_t standing[4];
    uint64_t guard_left;
    uint64_t run_ticks;
    char name[16];
} __attribute__((packed));

void pmm_init_hardcoded(void);
uintptr_t pmm_alloc_page(void);
uintptr_t pmm_alloc_pages(size_t n);
void pmm_free_page(uintptr_t phys);
void pmm_free_pages(uintptr_t phys, size_t n);
void pmm_free_page(uintptr_t phys);
size_t pmm_total_memory(void);
size_t pmm_used_memory(void);

void mmu_map_page(uint64_t virt_addr, uint64_t phys_addr, uint64_t flags);
void mmu_unmap_page(uint64_t virt_addr);
void mmu_map_user(uint64_t virt_addr, uint64_t phys_addr, int writable);
void tss_set_rsp0(uint64_t rsp);
task_t *create_user_task(const char *name, uint64_t entry, uint64_t stack_top);
int sched_snapshot(struct task_info *out, int max);
void sched_task_stat(struct task_stat *out);
void user_image_load(void);
void user_image_unload(void);
uint64_t mmu_virt_to_phys(uint64_t virt_addr);
void mmu_init_page_tables(void);
void mmu_invalidate_page(uint64_t virt_addr);
void mmu_page_fault_handler(uint64_t fault_addr, uint64_t error_code);

void idt_install(void);

void sched_init(void);
void schedule(struct regs *r);
void switch_task(struct regs *r);
task_t *create_task(const char *name, void (*entry)(void));
void sched_tick(struct regs *r);
void mark_interactive(task_t *task);
task_t *sched_get_current(void);
void task_sleep(struct regs *r, uint64_t ticks);
void pic_init(void);
void pit_init(void);

void syscall_handler(struct regs *r);

void *memset(void *s, int c, size_t n);
void *memcpy(void *dst, const void *src, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);

#endif
