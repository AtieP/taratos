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
#include <time.h>
#include <lib/spinlock.h>
#include <lib/print.h>
#include <task/sched.h>


static struct dlist_node timers;
static spinlock_t timers_lock = SPINLOCK_INIT;

/* Updated atomically by the time keeping cpu */
u64 ms_since_boot;


u64
timer_min_freq(struct timer *timer)
{
        int i;
        u64 min_freq, max_divisor = 1;
        for (i = 0; i < timer->nr_divisors; i++) {
                max_divisor = max(max_divisor, timer->divisors[i]);
        }

        min_freq = timer->max_freq / max_divisor;
        return min_freq / timer->max_count;
}


u64
timer_max_period(struct timer *timer)
{       
        int i;
        u64 min_freq, max_divisor = 1;
        for (i = 0; i < timer->nr_divisors && !(timer->features & TIMER_FIXED_FREQUENCY); i++) {
                max_divisor = max(max_divisor, timer->divisors[i]);
        }

        min_freq = timer->max_freq / max_divisor;
        return timer->max_count * US / min_freq;
}


struct timer *
timer_get_acquire(unsigned int features)
{
        struct timer *timer, *ret = nullptr;
        bool irqs_flag;
        spinlock_irq(&timers_lock, &irqs_flag); /* TIMER_CPU */

        for_each_dlist_entry(&timers, timer_) {
                timer = dlist_entry(timer_, struct timer, entry);
                if ((timer->features & features) == features) {
                        if (features & TIMER_CPU && timer->cpu != cpu_get_id()) {
                                continue;
                        }

                        if (!refcount_inc_exclusive(&timer->refcount)) {
                                continue;
                        }

                        ret = timer;
                        break;
                }
        }

        spinunlock_irq(&timers_lock, &irqs_flag);
        return ret;
}


bool
timer_acquire(struct timer *timer)
{
        return refcount_inc_exclusive(&timer->refcount);
}


void
timer_release(struct timer *timer)
{
        if (refcount_dec(&timer->refcount) == 0) {
                timer->ops->release(timer);
        }
}


void
timers_init(void)
{
        dlist_init(&timers);
}


void
timer_register(struct timer *timer, bool acquire)
{
        dlist_init(&timer->entry);
        timer->cur_mode = 0;
        timer->refcount = acquire ? 2 : 1;

        spinlock(&timers_lock);
        dlist_add_tail(&timers, &timer->entry);
        spinunlock(&timers_lock);
}


void
timer_unregister(struct timer *timer)
{
        spinlock(&timers_lock);
        dlist_del(&timer->entry);
        spinunlock(&timers_lock);

        timer_release(timer);
}


static struct timer_event *
timer_event_create(unsigned long ms_future, void (*cb)(void *), void *private_data, bool cancellable)
{
        struct cpu *cpu;
        struct timer_event *event, *prev_event;
        struct dlist_node *prev_event_node;
        bool irq_flags;

        event = malloc(sizeof(struct timer_event), OBJECT_ALLOC_ZERO);
        if (!event) {
                return ERR_PTR(-ERROR_OUT_OF_MEMORY);
        }

        event->cb = cb;
        event->private_data = private_data;
        event->refcount = cancellable ? 2 : 1;

        task_preempt_disable(); /* disable preemption, so that getting this CPU structure is safe */
        cpu = cpu_get();

        spinlock_irq(&cpu->timer_events_lock, &irq_flags);
        event->ticks = cpu->timer_ticks + cpu->tick_freq * ms_future / 1000;
        prev_event_node = &cpu->timer_events;
        /* The list of events is chronologically ordered. */
        for_each_dlist_entry(&cpu->timer_events, prev_event_node_) {
                prev_event = dlist_entry(prev_event_node, struct timer_event, node);
                if (event->ticks <= prev_event->ticks) {
                        prev_event_node = prev_event_node_;
                        break;
                }
        }
        /* Use @prev_event_node, since we might not iterate at all over timer events */
        dlist_add_tail(prev_event_node, &event->node);
        spinunlock_irq(&cpu->timer_events_lock, &irq_flags);

        task_preempt_enable();

        return event;
}


int
timer_event_add(unsigned long ms_future, void (*cb)(void *), void *private_data)
{
        struct timer_event *event = timer_event_create(ms_future, cb, private_data, false);
        if (IS_ERR_PTR(event)) {
                return PTR_ERR(event);
        }
        return 0;
}


struct timer_event *
timer_event_add_cancellable(unsigned long ms_future, void (*cb)(void *), void *private_data)
{
        return timer_event_create(ms_future, cb, private_data, true);
}


/*
 * TODO: make this SMP safe! dlist_del will race nastily
 */
void
timer_event_put(struct timer_event *event)
{
        if (refcount_dec(&event->refcount) == 0) {
                dlist_del(&event->node);
                free(event);
        }
}


void
timer_event_cancel(struct timer_event *event)
{
        atomic_write(&event->cancelled, true, memory_order_release);
        timer_event_put(event);
}


static void
timer_events_call(void)
{
        struct cpu *cpu = cpu_get();
        struct timer_event *event;

        spinlock(&cpu->timer_events_lock);
        cpu->timer_ticks++;
        for_each_dlist_entry_safe(&cpu->timer_events, event_) {
                event = dlist_entry(event_, struct timer_event, node);
                if (cpu->timer_ticks >= event->ticks) {
                        if (!atomic_read(&event->cancelled, memory_order_acquire)) {
                                event->cb(event->private_data);
                        }
                        timer_event_put(event);
                } else {
                        break;
                }
        }
        spinunlock(&cpu->timer_events_lock);
}


static void
timer_sleep_wake(void *task)
{
        wait_queue_wake_task(task);
}


/*
 * TODO: if the timer_event_add family of functions gets to add timers
 * to other CPUs, make sure there is no race condition here.
 * If a moment comes where I do so, fix:
 * 
 *      - lib/mutex.c           - mutex_lock_timed
 *      - lib/semaphore.c       - semaphore_down_timed
 * 
 * The race condition is in the dlist_del, see timer_event_put
 */
void
timer_sleep(unsigned long ms)
{
        bool irqs;
        struct timer_event *event;
        struct task *task = current_task();

        irqs = arch_cpu_irqs_enabled();
        arch_cpu_irqs_disable();

        event = timer_event_add_cancellable(ms, timer_sleep_wake, task);
        if (IS_ERR_PTR(event)) {
                goto cleanup;
        }

        wait_queue_wait(&task->task_wait_queue, true);
        sched_irqs_disabled();
        timer_event_cancel(event);

cleanup:
        if (irqs) {
                arch_cpu_irqs_enable();
        }
}


void
timer_cpu_tick(void)
{
        struct cpu *cpu = cpu_get();

        if (cpu->timekeeping_cpu) {
                volatile_write(ms_since_boot, volatile_read(ms_since_boot) + 1000 / cpu->tick_freq);
        }

        sched_tick();
        timer_events_call();
}
