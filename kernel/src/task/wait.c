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


#include <task/task.h>
#include <task/wait.h>


/*
 * @wq->lock, IRQs disabled
 */
static void
wait_queue_enqueue_task(struct wait_queue *wq, struct task *task, bool interruptible)
{
        task->wait_queue = wq;
        task->wait_interruptible_wake = false;
        dlist_add_tail(&wq->tasks, &task->wait_queue_node);
        sched_dequeue(task);
        
        task->task_state = interruptible ? TASK_BLOCKED_INTERRUPTIBLE : TASK_BLOCKED;
}


/*
 * @task->wait_lock, @task->wait_queue->lock, IRQs disabled
 */
static void
wait_queue_dequeue_task(struct task *task)
{
        task->wait_queue = nullptr;
        dlist_del(&task->wait_queue_node);
        sched_enqueue(task);

        task->task_state = TASK_RUNNABLE;
}


/*
 * @wq->lock, IRQs disabled. Lock is released after returning.
 */
bool
wait_queue_wait_locked(struct wait_queue *wq, bool interruptible)
{
        struct task *task = current_task();

        spinlock(&task->wait_lock);
        wait_queue_enqueue_task(wq, task, interruptible);

        /*
         * When do we release @task->wait_lock and @wq->lock? After we schedule
         * to the next task, but before we start executing it. The purpose of that
         * is to indicate to the other tasks that now we can be woken up safely.
         * If we were to release it before that place, it could be possible
         * for another CPU to grab our task (which is marked as waiting, but
         * nonetheless, still executing until we schedule out), enqueue it
         * to its runqueue, preempt to it, and start executing with a super
         * bogus stack.
         */
        sched_irqs_disabled();

        return !task->wait_interruptible_wake;
}


bool
wait_queue_wait(struct wait_queue *wq, bool interruptible)
{
        bool irqs_enabled, ret;

        spinlock_irq(&wq->lock, &irqs_enabled);
        ret = wait_queue_wait_locked(wq, interruptible);

        /*
         * @task->wait_lock released after scheduling out in @wait_queue_wait_locked
         * -> just restore IRQs
         */
        if (irqs_enabled) {
                arch_cpu_irqs_enable();
        }

        return ret;
}

void
wait_queue_task_after_switch(struct task *task)
{
        /*
         * See comment on @wait_queue_wait_locked.
         */
        spinunlock(&task->wait_lock);
        spinunlock(&task->wait_queue->lock);
}


/*
 * Assumes @wq->lock is locked, and IRQs are disabled.
 */
void
wait_queue_wake_tasks_locked(struct wait_queue *wq, unsigned int count)
{
        struct task *task;
        unsigned int woken_tasks = 0;

        for_each_dlist_entry_safe(&wq->tasks, task_) {
                if (count != WAKE_ALL_TASKS && woken_tasks == count) {
                        break;
                }

                task = dlist_entry(task_, struct task, wait_queue_node);

                /*
                 * If we are not able to lock the task's wait queue information,
                 * then there are concurrent requests for waking up the task
                 * individually.
                 */
                if (!spintrylock(&task->wait_lock)) {
                        continue;
                }

                wait_queue_dequeue_task(task);
                task->wait_interruptible_wake = false;
                spinunlock(&task->wait_lock);

                woken_tasks++;
        }
}


void
wait_queue_wake_tasks(struct wait_queue *wq, unsigned int count)
{
        bool irq_flags;

        spinlock_irq(&wq->lock, &irq_flags);
        wait_queue_wake_tasks_locked(wq, count);
        spinunlock_irq(&wq->lock, &irq_flags);
}


/*
 * Wakes up the task specified in @task.
 * Assumes @task->wait_queue_lock is acquired, and IRQs are disabled.
 */
void
wait_queue_wake_task_locked(struct task *task)
{
        struct wait_queue *wq;
        enum TaskState task_state;

        /* Make sure the task has to be woken up at all. */
        task_state = task->task_state;
        if (task_state != TASK_BLOCKED_INTERRUPTIBLE) {
                return;
        }

        wq = task->wait_queue;
        task->wait_interruptible_wake = true;

        spinlock(&wq->lock);
        wait_queue_dequeue_task(task);
        spinunlock(&wq->lock);
}


void
wait_queue_wake_task(struct task *task)
{
        bool irq_flags;

        spinlock_irq(&task->wait_lock, &irq_flags);
        wait_queue_wake_task_locked(task);
        spinunlock_irq(&task->wait_lock, &irq_flags);
}

