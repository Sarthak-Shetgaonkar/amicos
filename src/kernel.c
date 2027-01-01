#include <string.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/exception.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "hardware/structs/scb.h"
#include "hardware/structs/systick.h"
#include "kernel.h"
#include "board.h"

#define CANARY     0xC0DEC0DEu
#define FILL       0xA5A5A5A5u
#define IRQ_WORDS  1024

typedef struct {
    uint32_t *sp;
    volatile bool used, sleeping, kill;
    uint64_t wake_us;
    uint64_t cpu_us;
    char name[16];
} tcb_t;

static tcb_t tasks[MAX_TASKS];
static uint32_t stacks[MAX_TASKS][STACK_WORDS] __attribute__((aligned(8)));
static uint32_t irq_stack[IRQ_WORDS] __attribute__((aligned(8)));
static volatile int current = TASK_IDLE;
static uint64_t last_switch_us;

static void pend_switch(void) {
    scb_hw->icsr = 1u << 28;          /* PENDSVSET */
    __dsb();
    __isb();
}

/* Called from the PendSV handler with the outgoing task's stack pointer. */
uint32_t *kernel_switch(uint32_t *sp) {
    tcb_t *t = &tasks[current];
    t->sp = sp;
    if (current != TASK_IDLE && stacks[current][0] != CANARY)
        board_panic();                /* stack overflow */

    uint64_t now = time_us_64();
    t->cpu_us += now - last_switch_us;
    last_switch_us = now;

    int next = TASK_IDLE;
    for (int i = 1; i <= MAX_TASKS; i++) {
        int j = (current + i) % MAX_TASKS;
        tcb_t *c = &tasks[j];
        if (j == TASK_IDLE || !c->used) continue;
        if (c->sleeping && (c->kill || now >= c->wake_us)) c->sleeping = false;
        if (!c->sleeping) { next = j; break; }
    }
    current = next;
    return tasks[next].sp;
}

void isr_systick(void) { pend_switch(); }

static void task_exit(void) {
    uint32_t s = save_and_disable_interrupts();
    tasks[current].used = false;
    pend_switch();
    restore_interrupts(s);
    for (;;) tight_loop_contents();
}

void kernel_init(void) {
    tasks[TASK_IDLE].used = true;
    strcpy(tasks[TASK_IDLE].name, "idle");
    last_switch_us = time_us_64();

    /* Threads run on PSP; interrupts get their own MSP stack. */
    __asm volatile(
        "mrs r0, msp      \n"
        "msr psp, r0      \n"
        "movs r0, #2      \n"
        "msr control, r0  \n"
        "isb              \n"
        "msr msp, %0      \n"
        : : "r"(irq_stack + IRQ_WORDS) : "r0", "memory");

    exception_set_priority(PENDSV_EXCEPTION, PICO_LOWEST_IRQ_PRIORITY);
    exception_set_priority(SYSTICK_EXCEPTION, PICO_LOWEST_IRQ_PRIORITY);
    systick_hw->rvr = clock_get_hz(clk_sys) / 1000 - 1;
    systick_hw->cvr = 0;
    systick_hw->csr = 7;              /* core clock, interrupt, enable */
}

int task_free_slot(void) {
    for (int i = 1; i < MAX_TASKS; i++)
        if (!tasks[i].used) return i;
    return -1;
}

int task_spawn(const char *name, task_fn fn, void *arg) {
    uint32_t s = save_and_disable_interrupts();
    int id = task_free_slot();
    if (id < 0) { restore_interrupts(s); return -1; }

    for (int i = 0; i < STACK_WORDS; i++) stacks[id][i] = FILL;
    stacks[id][0] = CANARY;
    uint32_t *sp = stacks[id] + STACK_WORDS - 16;   /* r4-r11 + exception frame */
    memset(sp, 0, 16 * sizeof(uint32_t));
    sp[8]  = (uint32_t)arg;                          /* r0 */
    sp[13] = (uint32_t)task_exit;                    /* lr */
    sp[14] = (uint32_t)fn & ~1u;                     /* pc */
    sp[15] = 0x01000000u;                            /* xPSR: Thumb */

    tcb_t *t = &tasks[id];
    t->sp = sp;
    t->sleeping = t->kill = false;
    t->cpu_us = 0;
    strncpy(t->name, name, sizeof t->name - 1);
    t->name[sizeof t->name - 1] = 0;
    t->used = true;
    restore_interrupts(s);
    return id;
}

int task_self(void) { return current; }
void task_yield(void) { pend_switch(); }
bool task_killed(void) { return tasks[current].kill; }

void task_sleep(uint32_t ms) {
    if (current == TASK_IDLE) { busy_wait_ms(ms); return; }
    uint32_t s = save_and_disable_interrupts();
    if (!tasks[current].kill) {
        tasks[current].wake_us = time_us_64() + (uint64_t)ms * 1000;
        tasks[current].sleeping = true;
    }
    pend_switch();
    restore_interrupts(s);      /* the switch happens here */
}

bool task_kill(int id) {
    if (id <= TASK_DISPLAY || id >= MAX_TASKS || !tasks[id].used) return false;
    tasks[id].kill = true;
    return true;
}

bool task_info(int id, task_info_t *out) {
    if (id < 0 || id >= MAX_TASKS || !tasks[id].used) return false;
    out->used = true;
    out->sleeping = tasks[id].sleeping;
    out->name = tasks[id].name;
    out->cpu_ms = (uint32_t)(tasks[id].cpu_us / 1000);
    out->stack_free = 0;
    if (id != TASK_IDLE) {
        int i = 1;
        while (i < STACK_WORDS && stacks[id][i] == FILL) i++;
        out->stack_free = (i - 1) * 4;
    }
    return true;
}

void kmutex_lock(kmutex_t *m) {
    int me = current + 1;
    for (;;) {
        uint32_t s = save_and_disable_interrupts();
        if (m->owner == 0 || m->owner == me) {
            m->owner = me;
            m->depth++;
            restore_interrupts(s);
            return;
        }
        restore_interrupts(s);
        /* Not task_sleep(): a task that is being killed must still wait its turn. */
        task_yield();
    }
}

void kmutex_unlock(kmutex_t *m) {
    uint32_t s = save_and_disable_interrupts();
    if (--m->depth == 0) m->owner = 0;
    restore_interrupts(s);
}
