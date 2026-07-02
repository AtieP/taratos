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
#include <task/sched.h>


static struct task *
idle_next_task(struct runqueue *runqueue, struct task *cur_task)
{
        (void) cur_task;
        return &cpu_runqueue(runqueue)->idle_task;
}


static void
idle_tick(struct runqueue *runqueue, struct task *task)
{
        (void) runqueue;
        (void) task;
        return;
}


struct sched idle_sched = {
        .next_task = idle_next_task,
        .tick = idle_tick
};

