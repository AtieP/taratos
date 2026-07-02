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


/*
 * Rate Monotonic Scheduler.
 * 
 * Task periods are powers of two (so that any lower period divides any other
 * higher period), therefore making the tasks set harmonic, making the load
 * computation super easy and also guaranteeing maximum processor utilization.
 * 
 * The tasks will be scheduled on multicore using a partition approach, therefore,
 * the CPU where a task is destined will be determined at creation time, and
 * migrations are not generally allowed.
 */


/*
 * TODO:
 * - make the core picking logic better
 */


#include <cpu.h>
#include <lib/lists.h>
#include <task/task.h>
#include <task/sched.h>

#include <lib/print.h>


#define SCALE 1000000
#define MAX_LOAD (1 * SCALE)


spinlock_t rms_cpus_lock = SPINLOCK_INIT;
static unsigned long rms_max_load = MAX_LOAD;


/*
 * The most basic bound for determining if a set of tasks
 * tau_1, tau_2, ..., tau_n, where tau_i = (C_i, T_i), where
 * C_i is the computation time of the task and T_i is the period of the
 * task, and the list of tasks is ordered by period, such that T_i <= T_i+1,
 * is:
 * 
 *        {n}         {n}  C_n
 *  U  =  sum U_j  =  sum -----  <=  n(2^(1 / n) - 1)
 *       {i=1}       {i=1} T_n
 *
 * , where U_j is the utilization ratio of task j, and U is the processor utilization.
 * 
 * ("Scheduling Algorithms for Multiprogramming in a Hard-Real-Time Environment",
 *  C. L. Liu and James W. Layland)
 * 
 * However, the problem with this bound is that computing the
 * exponent of two is annoying, and this is only a sufficient condition.
 * 
 * 
 * 
 * An alternative method of computing the load and verifying whether
 * the tasks are schedulable is the following:
 * 
 * Define W_i(t) as the utilization (CPU time) required by the tasks
 * tau_1, tau_2, ..., tau_i, ordered ascendingly by period, at an instant t:
 *
 *                            _________
 *                 {i}        |   t   |
 *      W_i(t)  =  sum  C_k * | ----- |
 *                {k=1}       |  T_j  |
 *
 * , and L_i(t) as the utilization ratio required by the previous tasks:
 * 
 *                W_i(t)
 *      L_i(t) =  ------
 *                  t
 * 
 * Tasks tau_1, tau_2, ..., tau_i are schedulable if and only if:
 * 
 *      min(t in S_i) { L_i(t) } <= 1
 * 
 * , where S_i is the set of multiples of the periods T_1, T_2, ..., T_i,
 * the maximum value in the set being T_i.
 * 
 * ("The rate monotonic scheduling algorithm: exact characterization and
 *  average case behavior", J. Lehoczky, L. Sha and Y. Ding)
 * 
 * While this condition is great because it allows a much higher bound
 * than the one in the first condition, and it is both necessary and
 * sufficient, it is computationally expensive if there is a great amount
 * of tasks.
 * 
 * 
 * Another condition for schedulability is the following:
 *
 * 
 * Define S_i = log_2 (T_i) - | log_2 (T_i) |
 *                            ---------------
 *
 * Define b = max (1 <= i <= n) { S_i } - min (1 <= i <= n) { S_i }.
 * 
 * If b < 1 - 1 / n, and the processor utilization ratio U satisfies
 * 
 *      U <= (n - 1)(2^(b / (n - 1)) - 1) + 2^(1 - b) - 1
 * 
 * Or, if b >= 1 - 1 / n, and
 * 
 *      U <= n(2^(1 / n) - 1),
 * 
 * , then the set of tasks is schedulable.
 * 
 * 
 * The computation may seem annoying, but, if the tasks are harmonic
 * (that is, for any two periods T_i and T_j, if T_i <= T_j, then T_i | T_j),
 * or in other words, any period T_i is a ^ k for some a and k (in even simpler
 * words, the periods are just powers of some numbers) for a = 2, then:
 * 
 *      S_i     = 0, for any i  ;
 *      b       = 0             ;
 * 
 *      U <= 1.
 * 
 * So, the only thing that we have to do is to check whether the CPU
 * utilization ratio will be less than or equal to 1, as in with EDF.
 * 
 * ("New strategies for assigning real-time tasks to multiprocessor systems",
 *  A. Burchard, J. Liebeherr, Yingfeng Oh and S. H. Son).
 */



/*
 * Recomputes the load of runqueue @rms, with the addition of @rms_task.
 */
static unsigned int
compute_load_add(struct runqueue_rms *rms, struct rms_task_ctx *rms_task)
{
        return rms->load + SCALE * rms_task->exec / (1 << rms_task->period);
}


/*
 * Recomputes the load of runqueue @rms, with the removal of @rms_task.
 */
static unsigned int
compute_load_sub(struct runqueue_rms *rms, struct rms_task_ctx *rms_task)
{
        return rms->load - SCALE * rms_task->exec / (1 << rms_task->period);
}


/*
 * Initializes the RMS runqueue.
 */
static int
rms_init(struct runqueue *runqueue)
{
        struct runqueue_rms *rms = &runqueue->rms;
        unsigned int i;

        rms->load = 0;
        rms->last_tick = 0;
        rms->active_mask = 0;
        rms->expired_mask = 0;
        rms->blocked_mask = 0;
        rms->tasks_mask = 0;

        for (i = 0; i < RMS_NR_PRIOS; i++) {
                dlist_init(&rms->tasks[i]);
                dlist_init(&rms->active_tasks[i]);
                dlist_init(&rms->expired_tasks[i]);
                dlist_init(&rms->blocked_tasks[i]);
        }

        return 0;
}


/*
 * Prepares @task for execution in an RMS scheduler.
 */
static int
rms_init_task(struct task *task)
{
        struct rms_task_ctx *rms_task = &task->rms;

        rms_task->registered = false;
        rms_task->blocked = false;
        rms_task->expired = false;
        rms_task->yielded = false;

        /* Many functions here assume the linked list nodes are valid. */
        dlist_init(&rms_task->rms_runqueue_node);
        dlist_init(&rms_task->rms_tasks_node);

        return 0;
}


/*
 * Deinitializes @task from executing in an RMS scheduler.
 */
static void
rms_deinit_task(struct task *task)
{
        struct rms_task_ctx *rms_task = &task->rms;
        (void) rms_task;
        return;
}


/*
 * Requeue @rms_task to the runqueue @rms as en expired task (already consumed
 * its execution time in its period)
 */
static void
rms_enqueue_expired(struct runqueue_rms *rms, struct rms_task_ctx *rms_task)
{
        rms_task->expired = true;
        
        dlist_del(&rms_task->rms_runqueue_node);
        if (dlist_empty(&rms->active_tasks[rms_task->period])) {
                rms->active_mask &= ~(1 << rms_task->period);
        }

        dlist_add_tail(&rms->expired_tasks[rms_task->period], &rms_task->rms_runqueue_node);
        rms->expired_mask |= 1 << rms_task->period;
}


/*
 * Move the expired tasks for the current period to the active queue.
 */
static void
rms_splice_expired_tasks_into_active(struct runqueue_rms *rms)
{
        u64 tick = rms->last_tick;
        u32 mask = rms->expired_mask;
        int i = 0;

        while (mask) {
                i = ffs(mask) - 1;

                if (tick % (1 << i) == 0) {
                        dlist_splice(&rms->active_tasks[i], &rms->expired_tasks[i]);
                        rms->expired_mask &= ~(1 << i);
                        rms->active_mask |= (1 << i);
                }

                mask &= ~(1 << i);
        }
}


/*
 * Enqueue @rms_task as a new task in the runqueue @rms. It will be enqueued
 * to the expired tasks queue, so that it starts fresh on its period.
 */
static void
rms_enqueue_new_task(struct runqueue_rms *rms, struct rms_task_ctx *rms_task)
{
        rms_task->registered = true;
        rms->load = compute_load_add(rms, rms_task);
        dlist_add_tail(&rms->tasks[rms_task->period], &rms_task->rms_tasks_node);
        rms_enqueue_expired(rms, rms_task);
}


/*
 * Enqueues the blocked task @rms_task.
 */
static void
rms_enqueue_blocked_task(struct runqueue_rms *rms, struct rms_task_ctx *rms_task)
{
        rms_task->blocked = false;
        dlist_del(&rms_task->rms_runqueue_node);
        if (dlist_empty(&rms->blocked_tasks[rms_task->period])) {
                rms->blocked_mask &= ~(1 << rms_task->period);
        }

        /*
         * We are not sure whether the task will be able to fullfill its execution
         * time over this period, and also if the other tasks will be able to.
         * Enqueue it as an expired task.
         */

        /* @rms_enqueue_expired will call @dlist_del on @rms_task->rms_runqueue_node */
        dlist_init(&rms_task->rms_runqueue_node);
        rms_enqueue_expired(rms, rms_task);
}


/*
 * Enqueues @task to @runqueue.
 */
static void
rms_enqueue(struct runqueue *runqueue, struct task *task)
{
        struct runqueue_rms *rms = &runqueue->rms;
        struct rms_task_ctx *rms_task = &task->rms;

        if (rms_task->blocked) {
                rms_enqueue_blocked_task(rms, rms_task);
        } else if (!rms_task->registered) {
                rms_enqueue_new_task(rms, rms_task);
        } else {
                extern void print(const char *, ...);
                print("Bug: RMS task !blocked && registered : called enqueue?\n");
        }
}


/*
 * Dequeues an active @rms_task from @rms for migration into another RMS runqueue
 */
static void
rms_dequeue_migrating_active_task(struct runqueue_rms *rms, struct rms_task_ctx *rms_task)
{
        if (dlist_empty(&rms->active_tasks[rms_task->period])) {
                rms->active_mask &= ~(1 << rms_task->period);
        }
}


/*
 * Dequeues an expired @rms_task from @rms for migration into another RMS runqueue
 */
static void
rms_dequeue_migrating_expired_task(struct runqueue_rms *rms, struct rms_task_ctx *rms_task)
{
        if (dlist_empty(&rms->expired_tasks[rms_task->period])) {
                rms->expired_mask &= ~(1 << rms_task->period);
        }
}


/*
 * Dequeues a blocked @rms_task from @rms for migration into another RMS runqueue
 */
static void
rms_dequeue_migrating_blocked_task(struct runqueue_rms *rms, struct rms_task_ctx *rms_task)
{
        if (dlist_empty(&rms->blocked_tasks[rms_task->period])) {
                rms->blocked_mask &= ~(1 << rms_task->period);
        }
}


/*
 * Dequeues an @rms_task from @rms for migration into another RMS runqueue
 */
static void
rms_dequeue_migrating_task(struct runqueue_rms *rms, struct rms_task_ctx *rms_task)
{
        rms->load = compute_load_sub(rms, rms_task);
        dlist_del(&rms_task->rms_tasks_node);
        dlist_del(&rms_task->rms_runqueue_node);

        if (dlist_empty(&rms->tasks[rms_task->period])) {
                rms->tasks_mask &= ~(1 << rms_task->period);
        }

        if (rms_task->expired) {
                rms_dequeue_migrating_expired_task(rms, rms_task);
        } else if (rms_task->blocked) {
                rms_dequeue_migrating_blocked_task(rms, rms_task);
        } else {
                rms_dequeue_migrating_active_task(rms, rms_task);
        }

        rms_task->registered = false;
}


/*
 * Dequeues @rms_task for blocking.
 */
static void
rms_dequeue_blocking_task(struct runqueue_rms *rms, struct rms_task_ctx *rms_task)
{
        rms_task->blocked = true;
        dlist_del(&rms_task->rms_runqueue_node);
        
        if (dlist_empty(&rms->active_tasks[rms_task->period])) {
                rms->active_mask &= ~(1 << rms_task->period);
        }

        rms->blocked_mask |= 1 << rms_task->period;

        dlist_add_tail(&rms->blocked_tasks[rms_task->period], &rms_task->rms_runqueue_node);
}


/*
 * Dequeues @task from @runqueue.
 */
static void
rms_dequeue(struct runqueue *runqueue, struct task *task, bool migrating)
{
        struct runqueue_rms *rms = &runqueue->rms;
        struct rms_task_ctx *rms_task = &task->rms;

        /*
         * The task will have its allowed execution time replenished the next
         * time it's elegible for execution.
         */
        rms_task->cur_exec = 0;

        if (migrating) {
                rms_dequeue_migrating_task(rms, rms_task);
        } else {
                rms_dequeue_blocking_task(rms, rms_task);
        }
}


/*
 * Returns the next task that should be executed in the current instant.
 */
static struct task *
rms_next_task(struct runqueue *runqueue, struct task *cur_task)
{
        struct runqueue_rms *rms = &runqueue->rms;
        struct rms_task_ctx *rms_task_next, *rms_task_cur;

        if (!rms->active_mask) {
                /*
                 * No tasks for execution: we want to idle.
                 * Having no active mask implies that, even if @cur_task
                 * is not null, it won't be eligible for execution.
                 */
                return nullptr;
        }

        if (cur_task) {
                rms_task_cur = &cur_task->rms;
                if (!rms_task_cur->yielded && rms_task_cur->cur_exec < rms_task_cur->exec) {
                        /*
                         * Keep executing the same task: it has not exhausted its
                         * execution time, and it does not wish to yield.
                         */
                        return container_of(rms_task_cur, struct task, rms);
                }
        }

        /* Get next highest priority task */
        rms_task_next = dlist_entry(rms->active_tasks[ffs(rms->active_mask) - 1].next,
                               struct rms_task_ctx, rms_runqueue_node);
        rms_task_next->yielded = false;
        
        if (rms_task_next->cur_exec == rms_task_next->exec) {
                rms_task_next->cur_exec = 0;
        }

        /* TODO: remove this */
        // extern u64 start;
        // u64 now = rdtsc();
        // print("next task: %llu ms\n", (now - start) * 1000 / cpu_get()->arch_cpu_data.tsc_freq);

        return container_of(rms_task_next, struct task, rms);
}


/*
 * Yields @task.
 */
static void
rms_yield(struct runqueue *runqueue, struct task *task)
{
        struct runqueue_rms *rms = &runqueue->rms;
        struct rms_task_ctx *rms_task = &task->rms;
        (void) rms;

        rms_task->yielded = true;
        rms_enqueue_expired(rms, rms_task);
}


static void
rms_tick(struct runqueue *runqueue, struct task *task)
{
        struct runqueue_rms *rms = &runqueue->rms;
        struct rms_task_ctx *rms_task;
        bool preempt_needed = false;

        rms->last_tick++;

        if (task) {
                rms_task = &task->rms;
                rms_task->cur_exec++;
                if (rms_task->cur_exec == rms_task->exec) {
                        rms_enqueue_expired(rms, rms_task);
                        preempt_needed = true;
                }
        }

        rms_splice_expired_tasks_into_active(rms);

        if (rms->active_mask) {
                if (!task) {
                        /* No RMS tasks, until now. Preempt unconditionally. */
                        preempt_needed = true;
                } else {
                        /*
                         * Check if there are now higher priority tasks.
                         */

                        /* The compiler complains that rms_task might be used uninitialized */
                        rms_task = &task->rms;
                        if (ffs(rms->active_mask) - 1 < rms_task->period) {
                                preempt_needed = true;
                        }
                }
        }

        if (preempt_needed) {
                sched_preempt_needed_runqueue(runqueue);
        }
}


static int
rms_pick_runqueue_and_enqueue(struct task *task)
{
        struct cpu *cpu;
        bool irqs;

        CPUSET_STATIC(cpuset);
        cpuset_and(&cpuset, &cpus_online, &task->cpu_affinity);

        for_each_cpu(&cpuset, cpu_id) {
                cpu = cpus[cpu_id];
                if (cpu_rt_mode(cpu) && cpu_state_get(cpu) == CPU_ONLINE) {
                        spinlock_irq(&cpu->sched_lock, &irqs);
                        if (compute_load_add(&cpu->runqueue.rms, &task->rms) < rms_max_load) {
                                rms_enqueue(&cpu->runqueue, task);
                                task->runqueue = &cpu->runqueue;
                        }
                        spinunlock_irq(&cpu->sched_lock, &irqs);
                        return 0;
                }
        }

        print("Task unschedulable!\n");

        return -1;
}


struct sched rms_sched = {
        .init = rms_init,
        .init_task = rms_init_task,
        .deinit_task = rms_deinit_task,
        .enqueue_task = rms_enqueue,
        .dequeue_task = rms_dequeue,
        .next_task = rms_next_task,
        .yield_task = rms_yield,
        .tick = rms_tick,
        .pick_runqueue_and_enqueue = rms_pick_runqueue_and_enqueue
};


void
sched_enter_rms_sched(void)
{
        cpu_rt_mode_set();
}


void
sched_exit_rms_sched(void)
{
        cpu_rt_mode_unset();
}

