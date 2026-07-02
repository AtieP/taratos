/*
 *    Copyright (C) 2026  Daniel Paziyski
 *
 *    This program is free software; you can redistribute it and/or modify
 *    it under the terms of the GNU General Public License as published by
 *    the Free Software Foundation; either version 2 of the License, or
 *    (at your option) any later version.
 *
 *    This program is distributed in the hope that it will be useful,
 *    but WITHOUT ANY WARRANTY; without even the implied warranty of
 *    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *    GNU General Public License for more details.
 *
 *    You should have received a copy of the GNU General Public License along
 *    with this program; if not, see <https://www.gnu.org/licenses/>.
 */


#pragma once


#include <lib/defs.h>
#include <lib/lists.h>
#include <lib/spinlock.h>
#include <task/sched.h>
#include <task/wait.h>
#include <lib/cpuset.h>
#include <mm/mm.h>


/*
 * Task types.
 */
enum TaskType {
        TASK_KERNEL,            /* Kernel thread */
        TASK_USER,              /* User thread */
        TASK_VCPU,              /* Virtual CPU (running a guest) */
        TASK_IDLE               /* Idle task */
};


/*
 * Task states.
 * The scheduler does not care much about them. The most notable exception is
 * in the tick handler. These states are used by the task management code.
 */
enum TaskState {
        TASK_CREATING,
        TASK_RUNNABLE,
        TASK_BLOCKED,                   /* Implies the task is waiting on a waitqueue */
        TASK_BLOCKED_INTERRUPTIBLE,     /* ... */
        TASK_FREEZED,
        TASK_EXITING,
        TASK_DEAD
};


struct task_kernel {
        void (*fn)(void *);
        void *private_data;
};


typedef int pid_t;


struct numa_policy;
struct task_callback;
struct wait_queue;
struct task {
        /* We have this at the top, so that it is easier to do the asm context switch */
        struct arch_task_data arch_task_data;

        refcount_t refcount;

        /* General task information */
        spinlock_t lock;
        pid_t pid;
        struct dlist_node tasks_list_node;
        const char *comm;

        /* Task state information */
        enum TaskType task_type;
        enum TaskState task_state;
        enum SchedType sched_type;

        /*
         * Waitqueue associated to the task. Can be used for task-type dependant
         * purposes: for instance, it is used in the percpu tasks so that if the
         * task does not have anything what to do, it can sleep on itself, and
         * then woken up by somebody else.
         */
        struct wait_queue task_wait_queue;

        /* Callback information (aka DPCs/APCs/dispatching required) */       
        bool preempt_needed;
        unsigned int preempt_count;
        /* Callbacks to be executed when going from kernel mode to user/guest context */
        union {
                bool user_callbacks_pending;
                bool vcpu_callbacks_pending;
        };
        union {
                struct dlist_node user_callbacks;
                struct dlist_node vcpu_callbacks;
        };
        /*
         * Callbacks to be executed when being in kernel mode. Can also be used
         * to queue the so-famous DPCs/softirqs.
         */
        bool kernel_callbacks_pending;
        struct dlist_node kernel_callbacks;

        /* Memory state information */
        struct address_space *address_space;
        void *kernel_stack;

        /* Wait information (blocked on a waitqueue, mutex, ...) */
        spinlock_t wait_lock;
        struct wait_queue *wait_queue;
        struct dlist_node wait_queue_node;
        bool wait_interruptible_wake;

        /* CPU affinity information */
        CPUSET_STATIC_STRUCT_MEMBER(cpu_affinity);

        /* NUMA information */
        struct numa_policy numa_policy;

        /* Scheduling information */
        struct runqueue *runqueue;
        struct sched *sched;
        union {
                struct posix_rt_task_ctx posix_rt;
                struct rms_task_ctx rms;
        };

        /* Information relevant only on task creation/exit */
        union {
                struct task_kernel task_kernel_data;
        };
} __cacheline_aligned;


struct task_callback {
        void (*fn)(struct task *task, void *private_data);
        void *private_data;
};

extern struct dlist_node tasks;
extern spinlock_t tasks_lock;


struct task_create_cpu_affinity {
        CPUSET_STATIC_STRUCT_MEMBER(cpu_affinity);
};


struct task_create_sched {
        enum SchedType sched_type;
        union {
                struct posix_rt_task_ctx posix_rt;
                struct rms_task_ctx rms;
        };
};


struct task_create_numa_policy {
        enum NumaPolicyType numa_policy;
        nodeset_t nodeset;
};


struct task_create {
        struct task_create_cpu_affinity *cpu_affinity;
        struct task_create_sched *sched;
        struct task_create_numa_policy *numa_policy;
        bool acquire;
};

void task_idle_init(struct cpu *cpu);
struct task *task_create_kernel(const char *name, void (*fn)(void *), void *private_data, struct task_create *task_data);
struct task *task_create_vcpu(const char *name, void (*fn)(void *), void *private_data, struct task_create *task_data);

struct task *tasks_switch(struct task *task_new, struct task *task_prev);
void tasks_after_switch(struct task *task_new, struct task *task_prev);
void tasks_after_switch_new(struct task *task_new, struct task *task_prev);

void task_exit(void);
void task_free(struct task *task);

void tasks_init(void);

/*
 * Why is the preemption counter a task local, and not a CPU local?
 * It is hard (or well, non-portable) to increment atomically a CPU-local
 * counter. We could instead disable interrupts with the purpose of safely
 * incrementing it, but well, that defeats the point of having a cheap primitive
 * for informing to the current CPU that preemption is not allowed. We could also
 * store the task struct data in a fixed virtual memory location, so that we could
 * increment atomically the counter and even get rid of current_task(), but then
 * we would have to always switch page tables on any task transition (even kernel
 * to kernel, where for now at least, kernel maps don't change between tasks), which implies
 * flushing a lot of TLB cached information and other performance impacting shenanigans.
 * Therefore, keep it simple and just put the preemption counter in the task struct,
 * which is always guaranteed to be the same during the execution on a thread
 * (otherwise, the whole system would be broken, wouldn't it?)
 */

#define current_task() arch_cpu_get_current_task()

static inline void
task_preempt_enable(void)
{
        current_task()->preempt_count++;
}


static inline void
task_preempt_disable(void)
{
        current_task()->preempt_count--;
        rmb();
}


static inline void
task_preempt_needed_set(void)
{
        current_task()->preempt_needed = true;
}


static inline bool
task_preempt_needed_get(void)
{
        return current_task()->preempt_needed;
}


static inline void
task_acquire(struct task *task)
{
        refcount_inc(&task->refcount);
}


static inline void
task_release(struct task *task)
{
        if (refcount_dec(&task->refcount) == 0) {
                task_free(task);
        }
}

