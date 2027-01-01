/* Tiny preemptive round-robin kernel for one Cortex-M0+ core. */
#ifndef KERNEL_H
#define KERNEL_H
#include <stdbool.h>
#include <stdint.h>

#define MAX_TASKS   7      /* idle + shell + display + 4 background */
#define STACK_WORDS 2048   /* 8 KB per task */
#define TASK_IDLE   0
#define TASK_SHELL  1
#define TASK_DISPLAY 2     /* spawned right after the shell */

typedef void (*task_fn)(void *arg);

typedef struct { volatile int owner; volatile int depth; } kmutex_t;  /* owner: task id + 1 */

typedef struct {
    bool used;
    bool sleeping;
    const char *name;
    uint32_t cpu_ms;
    uint32_t stack_free;   /* bytes never touched */
} task_info_t;

void kernel_init(void);                       /* caller becomes the idle task */
int  task_spawn(const char *name, task_fn fn, void *arg);  /* id, or -1 if full */
int  task_free_slot(void);
int  task_self(void);
void task_yield(void);
void task_sleep(uint32_t ms);                 /* returns early if killed */
bool task_kill(int id);                       /* cooperative */
bool task_killed(void);
bool task_info(int id, task_info_t *out);
void kmutex_lock(kmutex_t *m);                /* recursive */
void kmutex_unlock(kmutex_t *m);

#endif
