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


/*
 * Per-CPU tasks are, as the name implies, tasks spawned for execution on all
 * CPUs on the system. Only kernel tasks are supported.
 */


struct percpu_task_ops {
        bool (*should_run)(void);
        void (*fn)(void);
        void (*exit)(void);
};


int percpu_task_create(const char *name, struct percpu_task_ops *ops);

void percpu_tasks_cpu_online(void);
void percpu_tasks_cpu_offline(void);

void percpu_tasks_init(void);

