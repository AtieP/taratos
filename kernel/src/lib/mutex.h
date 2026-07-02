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


#include <lib/atomic.h>
#include <task/wait.h>


struct mutex {
        atomic_bool_t count;
        struct wait_queue wq;
};


static inline void
mutex_init(struct mutex *mutex)
{
        mutex->count = 0;
        wait_queue_init(&mutex->wq);
}


bool mutex_lock(struct mutex *mutex, bool interruptible);
bool mutex_trylock(struct mutex *mutex);
bool mutex_lock_timed(struct mutex *mutex, unsigned long ms);
void mutex_unlock(struct mutex *mutex);

