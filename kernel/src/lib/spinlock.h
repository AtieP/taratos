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
#include <lib/atomic.h>


typedef struct {
        atomic_uint_t flag;
} spinlock_t;


#define SPINLOCK_INIT { .flag = 0 }


static inline void
spinlock_init(spinlock_t *lock)
{
        lock->flag = 0;
}


static inline void
spinlock(spinlock_t *lock)
{
        while (true) {
                while (atomic_read(&lock->flag, memory_order_relaxed)) {
                        arch_cpu_relax();
                }

                if (atomic_exchange(&lock->flag, 1, memory_order_acquire) == 0) {
                        return;
                }
        }
}


static inline bool
spintrylock(spinlock_t *lock)
{
        return !atomic_exchange(&lock->flag, 1, memory_order_acquire);
}


static inline bool
spintrylock_irq(spinlock_t *lock, bool *irqs_enabled)
{
        bool ret;
        *irqs_enabled = arch_cpu_irqs_enabled();
        arch_cpu_irqs_disable();
        if (!(ret = spintrylock(lock)) && *irqs_enabled) {
                arch_cpu_irqs_enable();
        }
        return ret;
}


static inline void
spinunlock(spinlock_t *lock)
{
        atomic_write(&lock->flag, 0, memory_order_release);
}


static inline void
spinlock_irq(spinlock_t *lock, bool *irqs_enabled)
{
        *irqs_enabled = arch_cpu_irqs_enabled();
        arch_cpu_irqs_disable();
        spinlock(lock);
}


static inline void
spinunlock_irq(spinlock_t *lock, bool *irqs_enabled)
{
        spinunlock(lock);
        if (*irqs_enabled) {
                arch_cpu_irqs_enable();
        }
}
