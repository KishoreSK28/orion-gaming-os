/* ORION Process Management & Round-Robin Scheduler implementation */

#include "orion/proc/proc.h"
#include "orion/mm/heap.h"
#include "orion/arch/x86_64/paging.h"
#include "orion/arch/x86_64/gdt.h"
#include "orion/drivers/serial.h"
#include "orion/lib/num.h"

/* Assembly helpers in kernel/arch/x86_64/context.asm */
extern void orion_context_switch(uint64_t **old_rsp, uint64_t *new_rsp);
extern void enter_usermode(uint64_t entry_rip, uint64_t user_rsp);

static struct orion_task tasks[PROC_MAX_TASKS];
static int current_idx = 0;
static uint64_t next_pid = 1;
static bool proc_ready = false;
static struct proc_stats stats;

static void copy_name(char *dst, const char *src) {
    size_t i = 0;
    if (src) {
        while (i < PROC_NAME_MAX - 1 && src[i] != '\0') {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

/* Switch from prev_idx to next_idx, updating TSS.rsp0 and CR3 only when needed. */
static void switch_to_task(int prev_idx, int next_idx) {
    struct orion_task *prev = &tasks[prev_idx];
    struct orion_task *next = &tasks[next_idx];

    next->state = TASK_RUNNING;
    current_idx = next_idx;
    stats.total_switches++;

    /* Update TSS RSP0 so Ring 3 -> Ring 0 traps land on next's kernel stack */
    if (next->kstack_top != 0) {
        gdt_set_kernel_stack(next->kstack_top);
    }

    /* Switch CR3 ONLY when address space actually changes (avoids TLB flush) */
    if (next->pml4_phys != prev->pml4_phys && next->pml4_phys != 0) {
        vmm_switch_pml4(next->pml4_phys);
    }

    orion_context_switch(&prev->rsp, next->rsp);
}

/* Entry trampoline for Ring 0 kernel tasks. */
static void proc_trampoline(void) {
    struct orion_task *t = &tasks[current_idx];
    if (t->entry) {
        t->entry(t->arg);
    }
    proc_exit();
}

/* Entry trampoline for Ring 3 user tasks. */
static void proc_user_trampoline(void) {
    struct orion_task *t = &tasks[current_idx];
    gdt_set_kernel_stack(t->kstack_top);
    enter_usermode(t->user_entry, t->user_rsp);
    /* Unreachable */
    proc_exit();
}

int proc_init(void) {
    for (int i = 0; i < PROC_MAX_TASKS; i++) {
        tasks[i].pid = 0;
        tasks[i].name[0] = '\0';
        tasks[i].state = TASK_UNUSED;
        tasks[i].is_user = false;
        tasks[i].faulted = false;
        tasks[i].rsp = NULL;
        tasks[i].stack_base = NULL;
        tasks[i].stack_size = 0;
        tasks[i].kstack_top = 0;
        tasks[i].pml4_phys = 0;
        tasks[i].entry = NULL;
        tasks[i].arg = NULL;
        tasks[i].user_entry = 0;
        tasks[i].user_rsp = 0;
        tasks[i].yield_count = 0;
    }

    /* Slot 0 is the bootstrap kernel task (kmain) */
    tasks[0].pid = 0;
    copy_name(tasks[0].name, "kmain");
    tasks[0].state = TASK_RUNNING;
    tasks[0].is_user = false;
    tasks[0].pml4_phys = vmm_kernel_pml4();

    current_idx = 0;
    next_pid = 1;

    stats.total_spawned = 0;
    stats.total_switches = 0;
    stats.active_tasks = 1;
    stats.terminated_tasks = 0;
    stats.user_faults_killed = 0;

    proc_ready = true;
    return 0;
}

static int alloc_task_slot(void) {
    for (int i = 1; i < PROC_MAX_TASKS; i++) {
        if (tasks[i].state == TASK_UNUSED) {
            return i;
        }
    }
    return -1;
}

static uint64_t *build_initial_frame(void *stack, uint64_t trampoline_rip, uint64_t *out_top) {
    uint64_t stack_top = ((uint64_t)stack + PROC_STACK_SIZE) & ~0xFULL;
    if (out_top) {
        *out_top = stack_top;
    }
    uint64_t *sp = (uint64_t *)stack_top;
    *(--sp) = 0ULL;             /* ABI alignment sentinel (RSP = 16n+8 on entry) */
    *(--sp) = trampoline_rip;   /* RIP popped by ret */
    *(--sp) = 0ULL;             /* rbp */
    *(--sp) = 0ULL;             /* rbx */
    *(--sp) = 0ULL;             /* r12 */
    *(--sp) = 0ULL;             /* r13 */
    *(--sp) = 0ULL;             /* r14 */
    *(--sp) = 0ULL;             /* r15 */
    return sp;
}

uint64_t proc_spawn(const char *name, proc_entry_t entry, void *arg) {
    if (!proc_ready || !entry) {
        return 0;
    }
    int slot = alloc_task_slot();
    if (slot < 0) {
        return 0;
    }
    void *stack = kzalloc(PROC_STACK_SIZE);
    if (!stack) {
        return 0;
    }

    struct orion_task *t = &tasks[slot];
    t->pid = next_pid++;
    copy_name(t->name, name ? name : "ktask");
    t->state = TASK_READY;
    t->is_user = false;
    t->faulted = false;
    t->stack_base = stack;
    t->stack_size = PROC_STACK_SIZE;
    t->rsp = build_initial_frame(stack, (uint64_t)proc_trampoline, &t->kstack_top);
    t->pml4_phys = vmm_kernel_pml4();
    t->entry = entry;
    t->arg = arg;
    t->user_entry = 0;
    t->user_rsp = 0;
    t->yield_count = 0;

    stats.total_spawned++;
    stats.active_tasks++;
    return t->pid;
}

uint64_t proc_spawn_user(const char *name, uint64_t pml4_phys,
                         uint64_t entry_rip, uint64_t user_rsp) {
    if (!proc_ready || pml4_phys == 0 || entry_rip == 0 || user_rsp == 0) {
        return 0;
    }
    int slot = alloc_task_slot();
    if (slot < 0) {
        return 0;
    }
    void *stack = kzalloc(PROC_STACK_SIZE);
    if (!stack) {
        return 0;
    }

    struct orion_task *t = &tasks[slot];
    t->pid = next_pid++;
    copy_name(t->name, name ? name : "utask");
    t->state = TASK_READY;
    t->is_user = true;
    t->faulted = false;
    t->stack_base = stack;
    t->stack_size = PROC_STACK_SIZE;
    t->rsp = build_initial_frame(stack, (uint64_t)proc_user_trampoline, &t->kstack_top);
    t->pml4_phys = pml4_phys;
    t->entry = NULL;
    t->arg = NULL;
    t->user_entry = entry_rip;
    t->user_rsp = user_rsp;
    t->yield_count = 0;

    stats.total_spawned++;
    stats.active_tasks++;
    return t->pid;
}

static int find_next_ready(int from_idx) {
    for (int offset = 1; offset <= PROC_MAX_TASKS; offset++) {
        int idx = (from_idx + offset) % PROC_MAX_TASKS;
        if (tasks[idx].state == TASK_READY) {
            return idx;
        }
    }
    return -1;
}

void proc_yield(void) {
    if (!proc_ready) {
        return;
    }

    int next_idx = find_next_ready(current_idx);
    if (next_idx < 0 || next_idx == current_idx) {
        return;
    }

    int prev_idx = current_idx;
    if (tasks[prev_idx].state == TASK_RUNNING) {
        tasks[prev_idx].state = TASK_READY;
    }
    tasks[prev_idx].yield_count++;

    switch_to_task(prev_idx, next_idx);
}

void proc_exit(void) {
    if (!proc_ready || current_idx == 0) {
        return;
    }

    int prev_idx = current_idx;
    tasks[prev_idx].state = TASK_TERMINATED;
    stats.active_tasks--;
    stats.terminated_tasks++;

    int next_idx = find_next_ready(prev_idx);
    if (next_idx < 0) {
        next_idx = 0;
    }

    switch_to_task(prev_idx, next_idx);

    for (;;) {
        __asm__ volatile ("hlt");
    }
}

void proc_kill_current_fault(uint64_t vector, uint64_t error_code, uint64_t cr2) {
    struct orion_task *cur = &tasks[current_idx];
    serial_puts("[USER FAULT] pid=");
    num_print_dec64(cur->pid);
    serial_puts(" vec=");
    num_print_dec64(vector);
    serial_puts(" err=");
    num_print_hex64(error_code);
    if (vector == 14) {
        serial_puts(" cr2=");
        num_print_hex64(cr2);
    }
    serial_puts(" -> terminating user task\n");

    cur->faulted = true;
    stats.user_faults_killed++;
    proc_exit();
}

static void proc_reap_terminated(void) {
    for (int i = 1; i < PROC_MAX_TASKS; i++) {
        if (tasks[i].state == TASK_TERMINATED) {
            if (tasks[i].is_user && tasks[i].pml4_phys != 0 &&
                tasks[i].pml4_phys != vmm_kernel_pml4()) {
                vmm_destroy_user_pml4(tasks[i].pml4_phys);
                tasks[i].pml4_phys = 0;
            }
            if (tasks[i].stack_base) {
                kfree(tasks[i].stack_base);
                tasks[i].stack_base = NULL;
            }
            tasks[i].state = TASK_UNUSED;
            tasks[i].is_user = false;
            tasks[i].rsp = NULL;
            tasks[i].kstack_top = 0;
            tasks[i].entry = NULL;
            tasks[i].arg = NULL;
        }
    }
}

void proc_schedule_all(void) {
    if (!proc_ready || current_idx != 0) {
        return;
    }

    for (;;) {
        bool any_runnable = false;
        for (int i = 1; i < PROC_MAX_TASKS; i++) {
            if (tasks[i].state == TASK_READY) {
                any_runnable = true;
                break;
            }
        }
        if (!any_runnable) {
            break;
        }
        proc_yield();
    }

    proc_reap_terminated();
}

struct orion_task *proc_current(void) {
    if (!proc_ready) {
        return NULL;
    }
    return &tasks[current_idx];
}

void proc_get_stats(struct proc_stats *out) {
    if (!out) {
        return;
    }
    *out = stats;
}
