#include "sched.h"

#define NULL ((void*)0)

extern void serial_write(const char *s);
extern uintptr_t pmm_alloc_page(void);

static void outb(unsigned short port, unsigned char val) {
    __asm__ volatile ("outb %0, %1" : : "a"(val), "Nd"(port));
}

static task_t *task_table[MAX_TASKS];
static int task_count = 0;
static int wait_cursor = 0;
task_t *current_task = NULL;
static uint64_t g_ticks = 0;

static const uint8_t up_quota[UP_SRC_MAX] = { 5, 4, 1, 0 };
static const uint64_t up_cool[UP_SRC_MAX]  = { 5, 100, 1000, 20 };

#define KSTACK_SIZE 16384

static void idle_task(void) {
    extern void wm_frame(void);
    while (1) {
        __asm__ volatile ("sti; hlt");
        wm_frame();
    }
}

void pic_init(void) {
    outb(0x20, 0x11);
    outb(0x21, 0x20);
    outb(0x21, 0x04);
    outb(0x21, 0x01);

    outb(0xA0, 0x11);
    outb(0xA1, 0x28);
    outb(0xA1, 0x02);
    outb(0xA1, 0x01);

    outb(0x21, 0xFC);
    outb(0xA1, 0xFF);
}

void pit_init(void) {
    uint32_t divisor = 1193180 / 100;
    outb(0x43, 0x36);
    outb(0x40, divisor & 0xFF);
    outb(0x40, (divisor >> 8) & 0xFF);
}

static task_t *alloc_task_slot(const char *name, void (*entry)(void), int is_idle) {
    int slot = -1;
    for (int i = 0; i < MAX_TASKS; i++) {
        if (task_table[i] == NULL) { slot = i; break; }
    }
    if (slot < 0) return NULL;

    task_t *task = (task_t*)pmm_alloc_page();
    if (!task) return NULL;

    uint64_t *stack_alloc = (uint64_t*)pmm_alloc_pages(KSTACK_SIZE / 4096);
    if (!stack_alloc) return NULL;
    uint64_t stack_top = (uint64_t)stack_alloc + KSTACK_SIZE;

    task->id = (uint64_t)slot;
    for (int i = 0; i < TASK_NAME_LEN; i++) task->name[i] = 0;
    for (int i = 0; i < TASK_NAME_LEN - 1 && name[i]; i++) task->name[i] = name[i];
    task->name[TASK_NAME_LEN - 1] = '\0';
    task->state = TASK_READY;
    task->stack = (uint64_t*)stack_top;

    struct regs *ctx = &task->saved_context;
    for (size_t i = 0; i < sizeof(struct regs) / sizeof(uint64_t); i++)
        ((uint64_t*)ctx)[i] = 0;

    ctx->rip    = (uint64_t)entry;
    ctx->cs     = 0x08;
    ctx->rflags = 0x202;
    ctx->rsp    = stack_top;
    ctx->ss     = 0x10;

    task->pillar_height = is_idle ? PILLAR_MIN : PILLAR_INIT;
    task->ticks_without_response = 0;

    task->grant_top = 0;
    task->dip_levels = 0;
    for (int i = 0; i < PILLAR_MAX; i++) task->grant_stack[i] = 0;
    for (int i = 0; i < UP_SRC_MAX; i++) {
        task->standing[i] = 0;
        task->last_raise_tick[i] = (uint64_t)0 - up_cool[i];
    }

    task->enqueue_time = g_ticks;
    task->wake_tick = 0;
    task->block_tick = 0;
    task->run_start_tick = g_ticks;
    task->last_change_tick = g_ticks;
    task->last_event_tick = (uint64_t)-1;
    task->guard_until = 0;
    task->cpu_ticks = 0;
    task->mem_pages = 2;
    task->is_idle = is_idle;
    task->is_user = 0;

    task_table[slot] = task;
    if (slot + 1 > task_count) task_count = slot + 1;
    return task;
}

void sched_init(void) {
    for (int i = 0; i < MAX_TASKS; i++) task_table[i] = NULL;
    task_count = 0;
    wait_cursor = 0;
    current_task = NULL;
    g_ticks = 0;
    alloc_task_slot("idle", idle_task, 1);
}

task_t *create_task(const char *name, void (*entry)(void)) {
    return alloc_task_slot(name, entry, 0);
}

task_t *create_user_task(const char *name, uint64_t entry, uint64_t stack_top) {
    task_t *t = alloc_task_slot(name, NULL, 0);
    if (!t) return NULL;
    t->is_user = 1;
    t->saved_context.rip = entry;
    t->saved_context.cs = 0x1B;
    t->saved_context.ss = 0x23;
    t->saved_context.rsp = stack_top;
    t->saved_context.rflags = 0x202;
    t->mem_pages += 16;
    return t;
}

void task_raise(task_t *task, int src) {
    if (!task) return;
    if (task->is_idle) return;
    if (src < 0 || src >= UP_SRC_MAX) return;
    if (task->pillar_height >= PILLAR_MAX) return;
    if (g_ticks - task->last_change_tick < RISE_GAP_TICKS) return;
    if (task->standing[src] >= up_quota[src]) return;
    if (g_ticks - task->last_raise_tick[src] < up_cool[src]) return;

    if (task->dip_levels > 0) {
        task->dip_levels--;
    } else {
        if (task->grant_top >= PILLAR_MAX) return;
        task->grant_stack[task->grant_top++] = (uint8_t)src;
        task->standing[src]++;
    }

    task->pillar_height++;
    task->ticks_without_response = 0;
    task->guard_until = g_ticks + GUARD_TICKS;
    task->last_change_tick = g_ticks;
    task->last_raise_tick[src] = g_ticks;
}

void task_lower(task_t *task) {
    if (!task) return;
    if (task->is_idle) return;
    if (task->pillar_height <= PILLAR_MIN) return;
    if (g_ticks < task->guard_until) return;

    if (task->pillar_height > PILLAR_INIT && task->grant_top > 0) {
        uint8_t src = task->grant_stack[--task->grant_top];
        if (src < UP_SRC_MAX && task->standing[src] > 0) task->standing[src]--;
    } else {
        task->dip_levels++;
    }

    task->pillar_height--;
    task->last_change_tick = g_ticks;
}

void task_set_state(task_t *task, task_state_t new_state) {
    if (!task) return;

    task->state = new_state;

    if (new_state == TASK_READY) {
        task->enqueue_time = g_ticks;
    } else if (new_state == TASK_RUNNING) {
        task->enqueue_time = g_ticks;
        task->run_start_tick = g_ticks;
    }
}

static int sched_has_work(void) {
    for (int i = 0; i < task_count; i++) {
        task_t *t = task_table[i];
        if (!t || t->is_idle) continue;
        if (t->state == TASK_READY) return 1;
        if (t->state == TASK_BLOCKED && t->wake_tick > 0) return 1;
    }
    return 0;
}

static void reap_dead_tasks(void) {
    for (int i = 0; i < MAX_TASKS; i++) {
        task_t *t = task_table[i];
        if (!t || t == current_task) continue;
        if (t->state != TASK_DEAD) continue;
        if (t->is_idle) continue;

        int others = 0;
        for (int j = 0; j < MAX_TASKS; j++) {
            task_t *o = task_table[j];
            if (o && o != t && o->is_user && o->state != TASK_DEAD) others = 1;
        }
        uintptr_t stack_base = (uintptr_t)t->stack - KSTACK_SIZE;
        if (t->is_user && !others) user_image_unload();
        task_table[i] = NULL;
        pmm_free_pages(stack_base, KSTACK_SIZE / 4096);
        pmm_free_page((uintptr_t)t);
    }
}

static task_t *pick_highest(void) {
    task_t *best = NULL;
    int best_is_idle = 1;

    for (int i = 0; i < task_count; i++) {
        task_t *t = task_table[i];
        if (!t || t->state != TASK_READY) continue;

        if (best_is_idle && !t->is_idle) { best = t; best_is_idle = 0; continue; }
        if (best_is_idle) {
            if (best == NULL || t->enqueue_time < best->enqueue_time) best = t;
            continue;
        }

        if (t->pillar_height > best->pillar_height) { best = t; continue; }
        if (t->pillar_height == best->pillar_height) {
            if (t->enqueue_time < best->enqueue_time) { best = t; continue; }
            if (t->enqueue_time == best->enqueue_time && t->id < best->id) best = t;
        }
    }
    return best;
}

void schedule(struct regs *r) {
    if (task_count == 0) { current_task = NULL; return; }

    reap_dead_tasks();

    task_t *best = pick_highest();

    if (current_task && current_task->state == TASK_RUNNING) {
        if (!best) return;

        if (current_task->is_idle) {
            current_task->saved_context = *r;
            task_set_state(current_task, TASK_READY);
        } else if (current_task->pillar_height > best->pillar_height) {
            return;
        } else if (current_task->pillar_height < best->pillar_height) {
            current_task->saved_context = *r;
            task_set_state(current_task, TASK_READY);
        } else {
            if (g_ticks - current_task->run_start_tick >= (uint64_t)DECAY_TICKS) {
                current_task->saved_context = *r;
                task_set_state(current_task, TASK_READY);
            } else {
                return;
            }
        }
    }

    if (!best) { current_task = NULL; return; }

    current_task = best;
    tss_set_rsp0((uint64_t)best->stack);
    task_set_state(best, TASK_RUNNING);
    *r = best->saved_context;
}

void task_tick(task_t *task) {
    if (!task) return;
    task->ticks_without_response++;
    if (task->ticks_without_response >= DECAY_TICKS) {
        task_lower(task);
        task->ticks_without_response = 0;
    }
}

void task_event(task_t *task) {
    if (!task) return;
    if (task->last_event_tick == g_ticks) return;
    task->last_event_tick = g_ticks;
    task->ticks_without_response = 0;
    task_raise(task, UP_RESPONSE);
}

void mark_interactive(task_t *task) {
    task_event(task);
}

void task_wake_now(task_t *task) {
    if (!task) return;
    task->wake_tick = 0;
    task_set_state(task, TASK_READY);
}

void task_wake(task_t *task) {
    if (!task) return;

    if (task->block_tick && g_ticks - task->block_tick >= (uint64_t)SLEEP_LONG_TICKS)
        task_raise(task, UP_SLEEP);

    task->ticks_without_response = 0;
    task->wake_tick = 0;
    task_set_state(task, TASK_READY);
}

void task_block(struct regs *r, uint64_t ticks) {
    if (!current_task || current_task->state != TASK_RUNNING) return;

    current_task->saved_context = *r;
    current_task->ticks_without_response = 0;
    current_task->block_tick = g_ticks;
    current_task->wake_tick = ticks ? (g_ticks + ticks) : 0;
    task_set_state(current_task, TASK_BLOCKED);

    schedule(r);
}

void task_yield(struct regs *r) {
    if (!current_task || current_task->state != TASK_RUNNING) return;

    current_task->saved_context = *r;
    current_task->ticks_without_response = 0;
    task_set_state(current_task, TASK_READY);

    schedule(r);
}

void task_sleep(struct regs *r, uint64_t ticks) {
    task_block(r, ticks);
}

void switch_task(struct regs *r) {
    if (task_count == 0) return;
    task_yield(r);
}

static void wait_compensate(void) {
    if (task_count <= 0) return;

    if (wait_cursor >= task_count) wait_cursor = 0;
    task_t *t = task_table[wait_cursor];
    wait_cursor++;
    if (wait_cursor >= task_count) wait_cursor = 0;

    if (!t || t->is_idle || t->state != TASK_READY) return;
    if (t == current_task) return;
    if (g_ticks - t->enqueue_time < (uint64_t)WAIT_RISE_TICKS) return;
    task_raise(t, UP_FAIR);
}

void sched_tick(struct regs *r) {
    g_ticks++;

    for (int i = 0; i < task_count; i++) {
        task_t *t = task_table[i];
        if (t && t->state == TASK_BLOCKED && t->wake_tick > 0 && g_ticks >= t->wake_tick)
            task_wake(t);
    }

    if (current_task && current_task->state == TASK_RUNNING) {
        current_task->cpu_ticks++;
        task_tick(current_task);
    }

    wait_compensate();

    for (int i = 0; i < task_count; i++) {
        task_t *t = task_table[i];
        if (!t || t->is_idle || t == current_task) continue;
        if (t->pillar_height <= PILLAR_INIT) continue;
        if (g_ticks - t->last_change_tick < (uint64_t)IDLE_DECAY_TICKS) continue;
        task_lower(t);
    }

    schedule(r);
}

task_t *sched_get_current(void) {
    return current_task;
}

int sched_snapshot(struct task_info *out, int max) {
    int n = 0;
    for (int i = 0; i < MAX_TASKS && n < max; i++) {
        task_t *t = task_table[i];
        if (!t) continue;
        out[n].id = (uint64_t)i;
        out[n].state = (uint64_t)t->state;
        out[n].pillar = (uint64_t)t->pillar_height;
        out[n].dip = (uint64_t)t->dip_levels;
        for (int k = 0; k < 16; k++) out[n].name[k] = 0;
        for (int k = 0; k < 15 && t->name[k]; k++) out[n].name[k] = t->name[k];
        n++;
    }
    return n;
}

void sched_task_stat(struct task_stat *out) {
    task_t *t = current_task;
    for (int i = 0; i < 16; i++) out->name[i] = 0;
    if (!t) { out->id = 0; out->strength = 0; return; }

    out->id = t->id;
    out->strength = (uint64_t)t->pillar_height;
    out->dip = (uint64_t)t->dip_levels;
    for (int i = 0; i < UP_SRC_MAX; i++) out->standing[i] = (uint64_t)t->standing[i];
    out->guard_left = t->guard_until > g_ticks ? t->guard_until - g_ticks : 0;
    out->run_ticks = g_ticks - t->run_start_tick;
    for (int k = 0; k < 15 && t->name[k]; k++) out->name[k] = t->name[k];
}

uint64_t sched_ticks(void) {
    return g_ticks;
}

int sched_proc_list(struct kproc *out, int max) {
    int n = 0;
    for (int i = 0; i < MAX_TASKS && n < max; i++) {
        task_t *t = task_table[i];
        if (!t) continue;
        out[n].id = (uint64_t)i;
        out[n].cpu_ticks = t->cpu_ticks;
        out[n].mem_pages = t->mem_pages;
        out[n].pillar = (uint64_t)t->pillar_height;
        out[n].state = (int)t->state;
        out[n].is_idle = t->is_idle;
        out[n].is_user = t->is_user;
        for (int k = 0; k < 16; k++) out[n].name[k] = 0;
        for (int k = 0; k < 15 && t->name[k]; k++) out[n].name[k] = t->name[k];
        n++;
    }
    return n;
}

int sched_kill(uint64_t id) {
    if (id >= MAX_TASKS) return -1;
    task_t *t = task_table[id];
    if (!t || t->is_idle) return -1;
    if (t->state == TASK_DEAD) return -1;
    t->state = TASK_DEAD;
    if (t == current_task) return 0;
    return 0;
}

int sched_proc_alive(uint64_t id) {
    if (id >= MAX_TASKS) return 0;
    task_t *t = task_table[id];
    return t && t->state != TASK_DEAD ? 1 : 0;
}

void sched_proc_account_pages(int pages) {
    if (current_task && pages > 0) current_task->mem_pages += (uint64_t)pages;
}

uint64_t sched_idle_ticks(void) {
    for (int i = 0; i < task_count; i++) {
        task_t *t = task_table[i];
        if (t && t->is_idle) return t->cpu_ticks;
    }
    return 0;
}

uint64_t sched_active_ticks(void) {
    uint64_t idle = sched_idle_ticks();
    return g_ticks > idle ? g_ticks - idle : 0;
}
