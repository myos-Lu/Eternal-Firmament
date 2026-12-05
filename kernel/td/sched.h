#ifndef SCHED_H
#define SCHED_H

#include "efk.h"

#define TASK_NAME_LEN 32
#define MAX_TASKS     16

#define PILLAR_MIN        0
#define PILLAR_MAX        20
#define PILLAR_INIT       10

#define DECAY_TICKS       10
#define RISE_GAP_TICKS    5
#define WAIT_RISE_TICKS   100
#define SLEEP_LONG_TICKS  500
#define GUARD_TICKS       100
#define IDLE_DECAY_TICKS  200

#define UP_SRC_MAX   4
#define UP_RESPONSE  0
#define UP_FAIR      1
#define UP_SLEEP     2
#define UP_MANUAL    3

typedef enum {
    TASK_RUNNING = 0,
    TASK_READY   = 1,
    TASK_BLOCKED = 2,
    TASK_DEAD    = 3
} task_state_t;

struct task_struct {
    uint64_t id;
    char name[TASK_NAME_LEN];
    task_state_t state;
    uint64_t *stack;
    struct regs saved_context;

    int pillar_height;
    int ticks_without_response;

    uint8_t grant_stack[PILLAR_MAX];
    uint8_t grant_top;
    uint8_t standing[UP_SRC_MAX];
    int dip_levels;

    uint64_t enqueue_time;
    uint64_t wake_tick;
    uint64_t block_tick;
    uint64_t run_start_tick;
    uint64_t last_change_tick;
    uint64_t last_raise_tick[UP_SRC_MAX];
    uint64_t last_event_tick;
    uint64_t guard_until;
    uint64_t cpu_ticks;
    uint64_t mem_pages;
    int is_idle;
    int is_user;
};

struct kproc {
    uint64_t id;
    uint64_t cpu_ticks;
    uint64_t mem_pages;
    uint64_t pillar;
    int state;
    int is_idle;
    int is_user;
    char name[16];
};

int sched_proc_list(struct kproc *out, int max);
int sched_kill(uint64_t id);
int sched_proc_alive(uint64_t id);
void sched_proc_account_pages(int pages);
uint64_t sched_idle_ticks(void);
uint64_t sched_active_ticks(void);

void task_set_state(task_t *task, task_state_t new_state);
void task_raise(task_t *task, int src);
void task_lower(task_t *task);
void task_event(task_t *task);
void task_wake(task_t *task);
void task_wake_now(task_t *task);
void task_block(struct regs *r, uint64_t ticks);
void task_yield(struct regs *r);
void task_tick(task_t *task);
uint64_t sched_ticks(void);

#endif
