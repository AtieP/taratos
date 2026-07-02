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
#include <lib/refcount.h>


/*
 * Conventions:
 * - frequencies are specified in Hz.
 * - periods are specified in us.
 */

#define US 1000000


/*
 * Timer one shot mode: fires IRQ when count is 0, requires count to be
 * reset manually.
 */
#define TIMER_ONE_SHOT (1 << 0)

/*
 * Timer periodic mode: fires IRQ when count is 0, count is reset automatically.
 */
#define TIMER_PERIODIC (1 << 1)

/*
 * Timer deadline mode: fires IRQ when internal timer count is equal to count.
 */
#define TIMER_DEADLINE (1 << 2)

/*
 * The timer runs at a fixed frequency.
 */
#define TIMER_FIXED_FREQUENCY (1 << 3)

/*
 * The timer uses a fixed count.
 */
#define TIMER_FIXED_COUNT (1 << 4)

/*
 * The timer features an IRQ.
 */
#define TIMER_IRQ (1 << 5)

/*
 * The timer does not perform additional configuration for IRQs.
 */
#define TIMER_NOT_CONFIGURES_IRQS (1 << 6)

/*
 * The timer uses MSIs.
 */
#define TIMER_USES_MSI (1 << 7)

/*
 * The timer uses some other IRQ mechanism, oblivious to our IRQ system
 * (Used for the APIC timer)
 */
#define TIMER_IRQ_OTHER (1 << 8)

/*
 * The timer counter increases with time. DO NOT set this for deadline counters,
 * since deadline counters are expected to increase.
 */
#define TIMER_COUNTER_INCREASES (1 << 9)

/*
 * The timer counter decreases with time.
 */
#define TIMER_COUNTER_DECREASES (0 << 9)

/*
 * The timer is local to a CPU.
 */
#define TIMER_CPU (1 << 10)


struct timer;
struct timer_ops {
        int (*configure)(struct timer *, unsigned int mode);
        u64 (*count_get)(struct timer *);
        void (*release)(struct timer *);

        /* Only relevant if TIMER_FIXED_COUNT is not set */        
        int (*count_set)(struct timer *, u64 count);

        /* Only relevant if TIMER_FIXED_FREQUENCY is not set */
        int (*freq_set)(struct timer *, unsigned int divisor);

        /* Only relevant if TIMER_IRQ is set, and TIMER_IRQ_OTHER is not set */
        int (*irq_flags_get)(struct timer *, unsigned int mode);

        /*
         * Only relevant if TIMER_IRQ is set and TIMER_NOT_CONFIGURES_IRQS is not set.
         * For TIMER_IRQ_OTHER, cpu, type and vec may be ignored. If it is not
         * possible to retrieve their appropiate values, passing a 0 is valid.
         */
        int (*irq_configure)(struct timer *, int cpu, unsigned int type, unsigned int vec);

        /* Only relevant if TIMER_IRQ is set and TIMER_NOT_CONFIGURES_IRQS is not set */
        int (*irq_enable)(struct timer *);
        int (*irq_disable)(struct timer *);
};


struct timer {
        /* Fields managed by the timer subsystem */
        struct dlist_node entry;
        refcount_t refcount;

        /* Filled by auxiliary functions */
        unsigned int cur_mode;
        u64 cur_freq;

        /* Filled by timer */
        const char *name;
        struct timer_ops *ops;
        unsigned int features;
        u64 max_freq;
        u64 max_count;
        unsigned int irq; /* Relevant if TIMER_USES_MSI and TIMER_IRQ_OTHER are not set */
        unsigned int cpu; /* Relevant if TIMER_CPU is set */

        /* Divisors relevant if TIMER_FIXED_FREQUENCY is not set */
        unsigned int nr_divisors;
        u64 *divisors;

        void *private_data;
};


static inline i64
timer_counter_delta(const struct timer *timer, u64 start, u64 end)
{
        i64 s = start, e = end;
        if (timer->features & TIMER_COUNTER_INCREASES) {
                return e >= s ? e - s : ((i64) timer->max_count - s + e);
        } else {
                return s >= e ? s - e : ((i64) timer->max_count - e + s);
        }
}


u64 timer_min_freq(struct timer *timer);
u64 timer_max_period(struct timer *timer);

void timers_init(void);
struct timer *timer_get_acquire(unsigned int features);
bool timer_acquire(struct timer *timer);
void timer_release(struct timer *timer);
void timer_register(struct timer *timer, bool acquire);
void timer_unregister(struct timer *timer);


static inline int
timer_irq_configure(struct timer *timer, int cpu, unsigned int type, unsigned int vec)
{
        if (timer->ops->irq_configure) {
                return timer->ops->irq_configure(timer, cpu, type, vec);
        }
        return 0;
}


static inline int
timer_irq_enable(struct timer *timer)
{
        if (timer->ops->irq_enable) {
                return timer->ops->irq_enable(timer); 
        }
        return 0;
}


static inline int
timer_irq_disable(struct timer *timer)
{
        if (timer->ops->irq_disable) {
                return timer->ops->irq_disable(timer);
        }
        return 0;
}


static inline int
timer_configure(struct timer *timer, unsigned int mode)
{
        int ret = timer->ops->configure(timer, mode);
        if (!ret) {
                timer->cur_mode = mode;
        }
        return ret;
}


static inline u64
timer_count_get(struct timer *timer)
{
        return timer->ops->count_get(timer);
}


static inline int
timer_count_set(struct timer *timer, u64 count)
{
        return timer->ops->count_set(timer, count);
}


static inline int
timer_freq_set(struct timer *timer, u64 divisor)
{
        int ret = timer->ops->freq_set(timer, divisor);
        if (ret == 0) {
                timer->cur_freq = timer->max_freq / divisor;
        }
        return ret;
}


static inline u64
time_freq_to_count(u64 base_freq, u64 freq)
{
       return base_freq / freq;
}



extern u64 ms_since_boot;


/*
 * Timer events: callbacks to be executed once a timer reaches a count.
 * Only CPU-local timers are supported.
 * The callbacks are executed in IRQ context. It is preferrable to keep them
 * as short as possible. If more work has to be done once a timer is expired,
 * it's better to use a separate thread for that.
 */

struct timer_event {
        struct dlist_node node;
        unsigned long ticks;      /* Absolute value, relative to the current CPU's tick count */
        void (*cb)(void *);
        void *private_data;
        refcount_t refcount;
        atomic_bool_t cancelled;
};


int timer_event_add(unsigned long ms_future, void (*cb)(void *), void *private_data);

/*
 * @timer_event_add_cancellable - add timer which has the possibility to be cancelled
 * @timer_event_put             - drop reference to timer.
 * @timer_event_cancel          - cancel timer. Also drops reference to the timer.
 */
struct timer_event *timer_event_add_cancellable(unsigned long ms_future, void (*cb)(void *), void *private_data);
void timer_event_put(struct timer_event *event);
void timer_event_cancel(struct timer_event *event);

void timer_cpu_tick(void);

void timer_sleep(unsigned long ms);
