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


#include <cpu.h>
#include <task/posix_rt.h>
#include <task/rms.h>
#include <task/sched.h>
#include <task/task.h>


#include <lib/print.h>



/*
 * Picks the next task for execution on @runqueue, @curr being the task currently
 * being executed on that runqueue.
 */
static struct task *
sched_next_task(struct runqueue *runqueue, struct task *curr)
{
        struct task *task;
        struct task *rms_task = curr->sched_type == SCHED_RMS ? curr : nullptr,
                    *posix_rt_task = curr->sched_type == SCHED_POSIX_RT ? curr : nullptr,
                    *idle_task = curr->sched_type == SCHED_IDLE ? curr : nullptr;

        if (cpu_rt_mode(cpu_runqueue(runqueue))) {
                if ((task = rms_sched.next_task(runqueue, rms_task))) {
                        return task;
                }
        }

        if ((task = posix_rt_sched.next_task(runqueue, posix_rt_task))) {
                return task;
        }

        return idle_sched.next_task(runqueue, idle_task);
}


/*
 * Call this after a context switch.
 * Releases the lock on the runqueue where @curr and @prev are located.
 */
static void
sched_tasks_switch_end(struct cpu *cpu, struct task *curr, struct task *prev)
{
        (void) prev;
        cpu->current_task = curr;
        spinunlock(&cpu->sched_lock);
}


/*
 * Scheduling loop. Picks the next eligible task for execution, context switches
 * to it, and handles the transition to the original task. Assumes IRQs are
 * disabled.
 */
static inline void
sched_loop(struct cpu *cpu)
{
        struct runqueue *runqueue;
        struct task *prev, *next, *curr;

        runqueue = &cpu->runqueue;
        curr = cpu->current_task;

        do {
                spinlock(&cpu->sched_lock);
                next = sched_next_task(runqueue, curr);
                curr->preempt_needed = false;
                if (next != curr) {
                        prev = tasks_switch(next, curr);
                        sched_tasks_switch_end(cpu, curr, prev); /* Unlocks cpu->sched_lock */
                } else {
                        spinunlock(&cpu->sched_lock);
                }
        } while (curr->preempt_needed);
}


/*
 * Performs a context switch to the highest priority task. Disables interrupts,
 * because the runqueues may be manipulated from interrupt context.
 */
void
sched(void)
{
        arch_cpu_irqs_disable();
        sched_loop(cpu_get());
        arch_cpu_irqs_enable();
}


/*
 * Performs a context switch to the highest priority tasks, with the interrupts
 * already disabled.
 */
void
sched_irqs_disabled(void)
{
        sched_loop(cpu_get());
}


/*
 * Performs a context switch to the highest priority task from IRQ context,
 * where interrupts are disabled.
 */
static void
sched_irq(void)
{
        sched_loop(cpu_get());
}


/*
 * Forces a context switch. The difference between @sched and @sched_yield is that
 * @sched might end up doing no context switch to a different task if the task
 * who requests scheduling is the highest priority task.
 */
void
sched_yield(void)
{
        struct cpu *cpu;

        arch_cpu_irqs_disable();
        cpu = cpu_get();
        spinlock(&cpu->sched_lock);
        cpu->current_task->sched->yield_task(&cpu->runqueue, cpu->current_task);
        spinunlock(&cpu->sched_lock);
        sched_irqs_disabled();
        arch_cpu_irqs_enable();
}


/*
 * Accounts a clock tick in the scheduler. IRQs must be disabled.
 */
void
sched_tick(void)
{
        struct cpu *cpu = cpu_get();
        struct runqueue *runqueue = &cpu->runqueue;
        struct task *current_task = cpu->current_task, *idle_task = &cpu->idle_task;

        spinlock(&cpu->sched_lock);
        
        /*
         * Unconditionally call the RMS tick handler if the CPU is in real-time
         * mode, because we might be entering a new period
         */
        if (cpu_rt_mode(cpu)) {
                rms_sched.tick(runqueue, current_task && current_task->sched_type == SCHED_RMS
                                         ? current_task : nullptr);
        }

        if (current_task && current_task->sched_type != SCHED_RMS) {
                current_task->sched->tick(&cpu->runqueue, current_task);
        }

        spinunlock(&cpu->sched_lock);

        if (current_task->preempt_needed && current_task->preempt_count == 0) {
                sched_irq();
        }
}


/*
 * Callback after switching to a fresh new task.
 */
void
sched_after_task_switch_new(struct task *curr, struct task *prev)
{
        struct cpu *cpu = cpu_get();
        sched_tasks_switch_end(cpu, curr, prev);

        /*
         * During the context switch, IRQs are disabled. We are interested in
         * having the IRQs enabled during the execution of the task.
         */
        arch_cpu_irqs_enable();
}


/*
 * Scheduler idle loop.
 */
void
sched_idle(void)
{
        while (true) {
                task_preempt_needed_set();
                arch_cpu_irqs_enable();
                arch_cpu_halt();
        }
}


/*
 * Enqueues @task to a runqueue.
 * This only locks the runqueue where the task is already located, so the caller
 * must make sure there are no multiple concurrent threads enqueuing the same task
 * naively.
 */
int
sched_enqueue(struct task *task)
{
        bool irqs;

        /*
         * XXX: implement thread migration across CPUs
         */

        spinlock_irq(&cpu_runqueue(task->runqueue)->sched_lock, &irqs);
        task->sched->enqueue_task(task->runqueue, task);
        spinunlock_irq(&cpu_runqueue(task->runqueue)->sched_lock, &irqs);

        return 0;
}


/*
 * Dequeues @task from its runqueue.
 * Use with extreme caution if @task is not equal to current_task().
 */
void
sched_dequeue(struct task *task)
{
        bool irqs;

        task_preempt_disable();
        spinlock_irq(&cpu_runqueue(task->runqueue)->sched_lock, &irqs);
        task->sched->dequeue_task(task->runqueue, task, false);
        spinunlock_irq(&cpu_runqueue(task->runqueue)->sched_lock, &irqs);
        task_preempt_enable();
}


/*
 * Marks the task currently executing on the runqueue @runqueue as needing
 * preemption. Assumes @runqueue is locked.
 */
void
sched_preempt_needed_runqueue(struct runqueue *runqueue)
{
        cpu_runqueue(runqueue)->current_task->preempt_needed = true;
}


void
sched_cpu_online(void)
{
        struct cpu *cpu = cpu_get();
        struct runqueue *runqueue = &cpu->runqueue;
        struct timer *timer = cpu->timer;

        rms_sched.init(runqueue);
        posix_rt_sched.init(runqueue);

        timer_freq_set(timer, 1);
        timer_count_set(timer, timer->cur_freq / CONFIG_SYSTEM_TICK_FREQUENCY);
        timer_irq_enable(timer);
        cpu->tick_freq = CONFIG_SYSTEM_TICK_FREQUENCY;

        spinlock(&cpus_write_lock);
        cpuset_set(&cpus_online, cpu_get_id());
        spinunlock(&cpus_write_lock);

        cpu->current_task = &cpu->idle_task;

        cpu_state_set_online();
}


int
sched_pick_runqueue_and_enqueue_generic(struct task *task)
{
        struct cpu *cpu = nullptr;
        struct runqueue *runqueue;
        bool irqs;
        int ret;
        CPUSET_STATIC(cpuset);
        cpuset_and(&cpuset, &cpus_online, &task->cpu_affinity);

        for_each_cpu(&cpuset, cpu_id) {
                cpu = cpus[cpu_id];
                runqueue = &cpu->runqueue;
                spinlock_irq(&cpu->sched_lock, &irqs);
                task->runqueue = runqueue;
                task->sched->enqueue_task(runqueue, task);
                spinunlock_irq(&cpu->sched_lock, &irqs);
                return 0;
        }

        print("%s unschedulable for now!\n", task->comm);

        return -1;
}
