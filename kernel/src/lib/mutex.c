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
 * Almost the same code as semaphore.c (in fact, I wrote the code for them
 * first).
 * 
 * TODO:
 *      - priority inheritance
 */

#include <lib/atomic.h>
#include <task/task.h>
#include <task/wait.h>
#include <lib/mutex.h>
#include <time.h>


static inline bool
mutex_lock_fast(struct mutex *mutex)
{
        if (atomic_read(&mutex->count, memory_order_acquire) != 0) {
                return false;
        }

        return atomic_exchange(&mutex->count, 1, memory_order_acquire) == 0;
}


static inline void
mutex_lock_slow(struct mutex *mutex, bool interruptible, bool *acquired, bool *interrupted)
{
        bool irq_flags;

        *acquired = false;
        *interrupted = false;

        wait_queue_block_wakers(&mutex->wq, &irq_flags);
        if (mutex_lock_fast(mutex)) {
                wait_queue_unblock_wakers(&mutex->wq, &irq_flags);
                *acquired = true;
                return;
        }

        *interrupted = !wait_queue_wait_locked(&mutex->wq, interruptible);

        if (irq_flags) {
                arch_cpu_irqs_enable();
        }
}


bool
mutex_lock(struct mutex *mutex, bool interruptible)
{
        bool acquired, interrupted;

        while (!(acquired = mutex_lock_fast(mutex))) {
                mutex_lock_slow(mutex, interruptible, &acquired, &interrupted);
                if (acquired || interrupted) {
                        break;
                }
        }

        return acquired;
}


bool
mutex_trylock(struct mutex *mutex)
{
        return mutex_lock_fast(mutex);
}



static void
mutex_wake_task(void *task)
{
        wait_queue_wake_task(task);
}


bool
mutex_lock_timed(struct mutex *mutex, unsigned long ms)
{
        bool irq_flags, locked;
        struct timer_event *timer;
        struct task *task = current_task();

        irq_flags = arch_cpu_irqs_enabled();
        arch_cpu_irqs_disable();

        timer = timer_event_add_cancellable(ms, mutex_wake_task, task);
        locked = mutex_lock(mutex, true);
        timer_event_cancel(timer);

        if (irq_flags) {
                arch_cpu_irqs_enable();
        }

        return locked;
}


void
mutex_unlock(struct mutex *mutex)
{
        atomic_write(&mutex->count, 0, memory_order_release);
        wait_queue_wake_tasks(&mutex->wq, 1);
}

