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


#include <task/task.h>
#include <task/wait.h>


struct semaphore {
        atomic_uint_t count;
        struct wait_queue wq;
};


static inline void
semaphore_init(struct semaphore *sem, unsigned int initial_count)
{
        sem->count = initial_count;
        wait_queue_init(&sem->wq);
}


bool semaphore_down(struct semaphore *sem, bool interruptible);
bool semaphore_trydown(struct semaphore *sem);
bool semaphore_down_timed(struct semaphore *sem, unsigned long ms);
void semaphore_up(struct semaphore *sem);


/* Kinda awkward function, implemented here for uacpi */
static inline void
semaphore_reset(struct semaphore *sem)
{
        atomic_write(&sem->count, 0, memory_order_release);
        /* No need to wake up any tasks, they will not get to acquire the semaphore */
}
