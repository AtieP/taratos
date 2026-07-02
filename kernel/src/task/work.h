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


#include <cpu.h>
#include <lib/lists.h>
#include <lib/semaphore.h>
#include <task/task.h>


struct work_queue_work {
        struct slist_node entry;
        void (*callback)(void *);
        void *private_data;
};


static inline void
work_init(struct work_queue_work *work, void (*callback)(void *), void *private_data)
{
        slist_init(&work->entry);
        work->callback = callback;
        work->private_data = private_data;
}


struct work_queue {
        const char *name;
        struct semaphore sem;
        struct slist_node *work_queue_items;
        struct task *task;
        void (*work_destroy)(struct work_queue *, struct work_queue_work *);
};


struct work_queue_create_cpu_affinity {
        CPUSET_STATIC_STRUCT_MEMBER(cpu_affinity);
};


struct work_queue_create {
        const char *name;
        void *private_data;
        struct work_queue_create_cpu_affinity *cpu_affinity;
        void (*work_destroy)(struct work_queue *, struct work_queue_work *);
};


struct work_queue *work_queue_create(struct work_queue_create *work_queue_create);
void work_queue_enqueue_work(struct work_queue *work_queue, struct work_queue_work *work);


void work_queue_barrier(struct work_queue *work_queue);


/*
 * The correct way to destroy a work queue is:
 * - Disable work queue work sources
 * - Issue a work_queue_destroy
 */


void work_queue_destroy(struct work_queue *work_queue);
