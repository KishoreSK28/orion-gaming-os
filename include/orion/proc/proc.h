/* ORION Process Management & Round-Robin Scheduler
 *
 * Supports both Ring 0 kernel tasks and isolated Ring 3 user processes
 * with per-process PML4 address spaces, TSS RSP0 switching, and safe
 * user-fault containment.
 */

#ifndef ORION_PROC_H
#define ORION_PROC_H

#include "orion/types.h"

#define PROC_MAX_TASKS    32
#define PROC_NAME_MAX     32
#define PROC_STACK_SIZE   (16ULL * 1024ULL) /* 16 KiB per-task kernel stack */

typedef enum {
    TASK_UNUSED = 0,
    TASK_READY,
    TASK_RUNNING,
    TASK_TERMINATED
} task_state_t;

typedef void (*proc_entry_t)(void *arg);

struct orion_task {
    uint64_t     pid;
    char         name[PROC_NAME_MAX];
    task_state_t state;
    bool         is_user;
    bool         faulted;
    uint64_t    *rsp;
    void        *stack_base;
    size_t       stack_size;
    uint64_t     kstack_top;
    uint64_t     pml4_phys;
    proc_entry_t entry;
    void        *arg;
    uint64_t     user_entry;
    uint64_t     user_rsp;
    uint64_t     yield_count;
};

struct proc_stats {
    uint64_t total_spawned;
    uint64_t total_switches;
    uint64_t active_tasks;
    uint64_t terminated_tasks;
    uint64_t user_faults_killed;
};

/* Initialize process table and register the bootstrap kernel task (PID 0). */
int proc_init(void);

/* Spawn a Ring 0 kernel task with its own isolated 16 KiB stack. */
uint64_t proc_spawn(const char *name, proc_entry_t entry, void *arg);

/* Spawn a Ring 3 user task with its own isolated PML4, entry RIP, and user RSP.
 * Ownership of pml4_phys transfers to the task (reaped on exit/fault).
 */
uint64_t proc_spawn_user(const char *name, uint64_t pml4_phys,
                         uint64_t entry_rip, uint64_t user_rsp);

/* Voluntarily yield the CPU to the next READY task (round-robin). */
void proc_yield(void);

/* Terminate the current task and switch to the next runnable task. */
void proc_exit(void);

/* Terminate the currently executing Ring 3 task due to a CPU fault (#PF/#GP). */
void proc_kill_current_fault(uint64_t vector, uint64_t error_code, uint64_t cr2);

/* Run all READY tasks until every spawned task has terminated, then reap
 * their stacks and user PML4s and return control to PID 0.
 */
void proc_schedule_all(void);

/* Return pointer to currently executing task. */
struct orion_task *proc_current(void);

/* Return scheduler statistics. */
void proc_get_stats(struct proc_stats *out);

#endif /* ORION_PROC_H */
