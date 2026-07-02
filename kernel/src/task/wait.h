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


#include <arch.h>
#include <lib/lists.h>
#include <lib/spinlock.h>



/*
 * Usage pattern:
 *
 * Producer:
 * 
 *              wait_queue_block_sleepers(wq);
 *              update_state();
 *              wait_queue_wake_tasks_locked(wq);
 *              wait_queue_unblock_sleepers(wq);
 * 
 * Consumers:
 * 
 *              wait_on_queue_if(wq, interruptible, condition);
 *              if (condition) {
 *                      do_stuff();
 *              }
 * 
 * wait_queue_wait, wait_queue_wait_locked and wait_on_queue_if return
 * true if the task has woken up because the event they're waiting on has
 * really occured, or false if the wait was interruptible and the task
 * was interrupted.
 */


struct wait_queue {
        spinlock_t lock;
        struct dlist_node tasks;
};


static inline void
wait_queue_init(struct wait_queue *wq)
{
        spinlock_init(&wq->lock);
        dlist_init(&wq->tasks);
}


bool wait_queue_wait(struct wait_queue *wq, bool interruptible);

/* Implicitly releases @wq->lock */
bool wait_queue_wait_locked(struct wait_queue *wq, bool interruptible);

#define WAKE_ALL_TASKS 0
void wait_queue_wake_tasks(struct wait_queue *wq, unsigned int count);
void wait_queue_wake_tasks_locked(struct wait_queue *wq, unsigned int count);

/* Wakes a specific task, if it is interruptible. */
void wait_queue_wake_task(struct task *task);
void wait_queue_wake_task_locked(struct task *task);


#define wait_on_queue_if(wq, interruptible, condition) ({                       \
        bool __irqs_enabled, __interrupted;                                     \
        spinlock_irq(&((wq)->lock), &__irqs_enabled);                           \
        if ((condition)) {                                                      \
                /* Function below unlocks the wait queue lock */                \
                __interrupted = wait_queue_wait_locked(wq, interruptible);      \
        } else {                                                                \
                spinunlock(&((wq)->lock));                                      \
        }                                                                       \
        if (__irqs_enabled) {                                                   \
                arch_cpu_irqs_enable();                                         \
        }                                                                       \
        __interrupted;                                                          \
})


/*
 * Prevent any tasks from blocking on @wq.
 */
static inline void
wait_queue_block_sleepers(struct wait_queue *wq, bool *irq_flags)
{
        spinlock_irq(&wq->lock, irq_flags);
}


/*
 * Allow tasks to block on @wq.
 */
static inline void
wait_queue_unblock_sleepers(struct wait_queue *wq, bool *irq_flags)
{
        spinunlock_irq(&wq->lock, irq_flags);
}


/*
 * Prevent any tasks from waking tasks on @wq.
 */
static inline void
wait_queue_block_wakers(struct wait_queue *wq, bool *irq_flags)
{
        spinlock_irq(&wq->lock, irq_flags);
}


/*
 * Allow tasks to wake tasks on @wq.
 */
static inline void
wait_queue_unblock_wakers(struct wait_queue *wq, bool *irq_flags)
{
        spinunlock_irq(&wq->lock, irq_flags);
}


void wait_queue_task_after_switch(struct task *task);

