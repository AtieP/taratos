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


#include <task/task.h>
#include <task/work.h>


#define WORK_QUEUE_BARRIER ((void *) 0x10)
#define WORK_QUEUE_EXIT    ((void *) 0x20)


static void
work_queue_fn(void *ptr)
{
        struct work_queue *work_queue = ptr;
        struct work_queue_work *work;
        struct slist_node *work_entry;
        bool exit = false;

        while (!exit) {
                semaphore_down(&work_queue->sem, false);

                while ((work_entry = slist_del_head_atomic(&work_queue->work_queue_items))) {
                        work = slist_entry(work_entry, struct work_queue_work, entry);
                        if (work->callback == WORK_QUEUE_BARRIER) {
                                wait_queue_wake_tasks(work->private_data, WAKE_ALL_TASKS);
                        } else if (work->callback == WORK_QUEUE_EXIT) {
                                exit = true;
                        } else {
                                work->callback(work->private_data);
                                work_queue->work_destroy(work_queue, work);
                        }
                }
        }
}


struct work_queue *
work_queue_create(struct work_queue_create *work_queue_create)
{
        int err;
        struct work_queue *work_queue;
        struct task_create work_queue_task_create;
        struct task_create_cpu_affinity work_queue_task_create_cpu_affinity;
        
        work_queue = malloc(sizeof(struct work_queue), OBJECT_ALLOC_ZERO);
        if (!work_queue) {
                err = -ERROR_OUT_OF_MEMORY;
                goto malloc_fail;
        }

        work_queue->name = work_queue_create->name;
        semaphore_init(&work_queue->sem, 0);
        slist_init_head(&work_queue->work_queue_items);
        work_queue->work_destroy = work_queue_create->work_destroy;

        work_queue_task_create.acquire = true;
        if (work_queue_create->cpu_affinity) {
                work_queue_task_create.cpu_affinity = &work_queue_task_create_cpu_affinity;
                CPUSET_STATIC_STRUCT_MEMBER_INIT(&work_queue_task_create_cpu_affinity, cpu_affinity);
                cpuset_copy(&work_queue_task_create_cpu_affinity.cpu_affinity,
                            &work_queue_create->cpu_affinity->cpu_affinity);
        } else {
                work_queue_task_create.cpu_affinity = false;
        }
        work_queue_task_create.numa_policy = nullptr;
        work_queue_task_create.sched = nullptr;

        work_queue->task = task_create_kernel(work_queue->name, work_queue_fn,
                                              work_queue, &work_queue_task_create);
        if (IS_ERR_PTR(work_queue->task)) {
                err = PTR_ERR(work_queue->task);
                goto task_create_fail;
        }

        return work_queue;

task_create_fail:
        free(work_queue);
malloc_fail:
        return ERR_PTR(err);
}


void
work_queue_enqueue_work(struct work_queue *work_queue, struct work_queue_work *work)
{
        slist_add_head_atomic(&work_queue->work_queue_items, &work->entry);
        semaphore_up(&work_queue->sem);
}


void
work_queue_barrier(struct work_queue *work_queue)
{
        struct work_queue_work *work_barrier;
        struct wait_queue wq;
        bool irq_flags;

        wait_queue_init(&wq);

        work_barrier = malloc(sizeof(struct work_queue_work), OBJECT_ALLOC_ZERO | OBJECT_ALLOC_NO_FAIL);
        work_init(work_barrier, WORK_QUEUE_BARRIER, &wq);

        wait_queue_block_wakers(&wq, &irq_flags);
        work_queue_enqueue_work(work_queue, work_barrier);
        wait_queue_wait_locked(&wq, false);
        if (irq_flags) {
                arch_cpu_irqs_enable();
        }

        free(work_barrier);
}


void
work_queue_destroy(struct work_queue *work_queue)
{
        struct work_queue_work *work_exit;
        bool irq_flags;

        work_exit = malloc(sizeof(struct work_queue_work), OBJECT_ALLOC_ZERO | OBJECT_ALLOC_NO_FAIL);
        work_init(work_exit, WORK_QUEUE_EXIT, nullptr);

        wait_queue_block_wakers(&work_queue->task->task_wait_queue, &irq_flags);
        work_queue_enqueue_work(work_queue, work_exit);
        wait_queue_wait_locked(&work_queue->task->task_wait_queue, false);
        if (irq_flags) {
                arch_cpu_irqs_enable();
        }

        /* Task has exited. */
        task_release(work_queue->task);
        free(work_exit);
        free(work_queue);
}

