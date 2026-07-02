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


#include <vm/vobject.h>
#include <lib/semaphore.h>
#include <task/task.h>


struct vcpu {
        struct vobject parent;

        spinlock_t lock;
        struct semaphore launch_sem;
        struct task *task;

        /* Task creation */
        struct task_create_cpu_affinity vcpu_task_create_cpu_affinity;
        struct task_create_sched vcpu_task_create_sched;
        struct task_create vcpu_task_create;
};


struct vcpu_interface {
        int (*exec)(struct vcpu *vcpu);
};
