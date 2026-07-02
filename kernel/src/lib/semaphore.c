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


#include <lib/atomic.h>
#include <lib/semaphore.h>
#include <task/wait.h>
#include <task/task.h>
#include <time.h>


static inline bool
semaphore_down_fast(struct semaphore *sem)
{
        unsigned int old_count, new_count;

        old_count = atomic_read(&sem->count, memory_order_relaxed);
        do {
                if (old_count == 0) {
                        return false;
                }
                new_count = old_count - 1;
        } while (!atomic_compare_exchange_strong(&sem->count, &old_count, new_count,
                                                 memory_order_acquire, memory_order_relaxed));

        return true;
}


static inline void
semaphore_down_slow(struct semaphore *sem, bool interruptible, bool *acquired, bool *interrupted)
{
        bool irq_flags;

        *acquired = false;
        *interrupted = false;

        wait_queue_block_wakers(&sem->wq, &irq_flags);
        if (semaphore_down_fast(sem)) {
                wait_queue_unblock_wakers(&sem->wq, &irq_flags);
                *acquired = true;
                return;
        }

        *interrupted = !wait_queue_wait_locked(&sem->wq, interruptible);

        if (irq_flags) {
                arch_cpu_irqs_enable();
        }

        return;
}


bool
semaphore_down(struct semaphore *sem, bool interruptible)
{
        bool acquired, interrupted;

        while (!(acquired = semaphore_down_fast(sem))) {
                semaphore_down_slow(sem, interruptible, &acquired, &interrupted);
                if (acquired || interrupted) {
                        break;
                }
        }

        return acquired;
}


bool
semaphore_trydown(struct semaphore *sem)
{
        return semaphore_down_fast(sem);
}


static void
semaphore_wake_task(void *task)
{
        wait_queue_wake_task(task);
}


/*
 * Acquires a semaphore. Blocks at most @ms ms. Blocking is interruptible,
 * so that we can catch timeouts.
 */
bool
semaphore_down_timed(struct semaphore *sem, unsigned long ms)
{
        struct timer_event *timer_event;
        bool ret, irqs;

        irqs = arch_cpu_irqs_enabled();
        arch_cpu_irqs_disable();
        timer_event = timer_event_add_cancellable(ms, semaphore_wake_task, current_task());
        ret = semaphore_down(sem, true);
        timer_event_cancel(timer_event);

        if (irqs) {
                arch_cpu_irqs_enable();
        }

        return ret;
}


void
semaphore_up(struct semaphore *sem)
{
        unsigned int count = atomic_fetch_inc(&sem->count, memory_order_release);
        if (count == 0) {
                wait_queue_wake_tasks(&sem->wq, WAKE_ALL_TASKS);
        }
}

