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

#include <lib/spinlock.h>
#include <task/rms.h>
#include <task/posix_rt.h>
#include <time.h>


enum SchedType {
        SCHED_NONE,     /* just to have a 0 */
        SCHED_RMS,
        SCHED_POSIX_RT,
        SCHED_FAIR,
        SCHED_IDLE,
        SCHED_DEFAULT = SCHED_POSIX_RT
};


struct runqueue {
        struct runqueue_posix_rt posix_rt;
        struct runqueue_rms rms;
};


#define cpu_runqueue(runqueue_) container_of(runqueue_, struct cpu, runqueue)


struct task;
struct sched {
        /* All functions must be called with preemption disabled and the runqueue locked. */

        /* Initializes the runqueue */
        int (*init)(struct runqueue *runqueue);

        /* Initializes a task for enqueuing/dequeuing into a runqueue */
        int (*init_task)(struct task *task);

        /* Deinitializes a task (use before exit/changing scheduler) */
        void (*deinit_task)(struct task *task);

        /*
         * Enqueues a task for execution on the given runqueue.
         * Task must not be in any runqueue.
         */
        void (*enqueue_task)(struct runqueue *runqueue, struct task *task);

        /*
         * Dequeues a task from execution (use before blocking/migrating).
         * The runqueue still owns the task, unless it's going to be migrated.
         */
        void (*dequeue_task)(struct runqueue *runqueue, struct task *task, bool migrating);

        /*
         * Picks the next task for execution on @runqueue.
         * @cur_task is the task currently in execution, or nullptr if the CPU
         * is idle or does not belong to the scheduler.
         */
        struct task *(*next_task)(struct runqueue *runqueue, struct task *cur_task);

        /* Yield the task specified in @task. Might request preemption. */
        void (*yield_task)(struct runqueue *runqueue, struct task *task);

        /*
         * Accounts a tick in @runqueue. @task is the task currently executing
         * under this scheduler, or nullptr if the CPU is idle or executing
         * a task that does not belong to the scheduler.
         */
        void (*tick)(struct runqueue *runqueue, struct task *task);

        /*
         * Picks the best runqueue for the task, and enqueues it to it.
         * Returns < 0 if no runqueue is suitable.
         */
        int (*pick_runqueue_and_enqueue)(struct task *task);
};


extern struct sched idle_sched;


void sched(void);
void sched_irqs_disabled(void);

void sched_tick(void);
void sched_after_task_switch_new(struct task *curr, struct task *prev);
void sched_yield(void);

void sched_cpu_online(void);

void sched_idle(void);

void sched_preempt_needed_runqueue(struct runqueue *runqueue);

int sched_enqueue(struct task *task);
void sched_dequeue(struct task *task);

int sched_pick_runqueue_and_enqueue_generic(struct task *task);

