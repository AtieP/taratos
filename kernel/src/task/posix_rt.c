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
#include <task/posix_rt.h>
#include <task/sched.h>
#include <task/task.h>


static int
posix_rt_sched_init(struct runqueue *runqueue)
{
        struct runqueue_posix_rt *prt_rq = &runqueue->posix_rt;
        unsigned int i;

        prt_rq->fifo_mask = 0;
        prt_rq->rr_mask = 0;

        for (i = 0; i < POSIX_RT_NR_PRIOS; i++) {
                dlist_init(&prt_rq->fifo[i]);
                dlist_init(&prt_rq->rr[i]);
        }

        return 0;
}


static int
posix_rt_sched_init_task(struct task *task)
{
        struct posix_rt_task_ctx *prt_t = &task->posix_rt;

        dlist_init(&prt_t->runqueue_node);

        return 0;
}


static void
posix_rt_sched_deinit_task(struct task *task)
{
        (void) task;
        return;
}


static void
enqueue_fifo_task(struct runqueue_posix_rt *prt_rq, struct posix_rt_task_ctx *prt_t, bool tail)
{
        prt_rq->fifo_mask |= 1U << prt_t->priority;
        if (tail) {
                dlist_add_tail(&prt_rq->fifo[prt_t->priority], &prt_t->runqueue_node);
        } else {
                dlist_add_head(&prt_rq->fifo[prt_t->priority], &prt_t->runqueue_node);
        }
}


static unsigned int
rr_priority_to_timeslice(unsigned char priority)
{
        return (32 - priority) * 2;
}


static void
enqueue_rr_task(struct runqueue_posix_rt *prt_rq, struct posix_rt_task_ctx *prt_t, bool tail)
{
        prt_t->timeslice = rr_priority_to_timeslice(prt_t->priority);
        prt_rq->rr_mask |= 1U << prt_t->priority;
        if (tail) {
                dlist_add_tail(&prt_rq->rr[prt_t->priority], &prt_t->runqueue_node);
        } else {
                dlist_add_head(&prt_rq->rr[prt_t->priority], &prt_t->runqueue_node);
        }
}


static void
enqueue_task(struct runqueue_posix_rt *prt_rq, struct posix_rt_task_ctx *prt_t, bool tail)
{
        switch (prt_t->type) {
                case POSIX_RT_FIFO:
                        enqueue_fifo_task(prt_rq, prt_t, tail);
                        break;
                case POSIX_RT_RR:
                        enqueue_rr_task(prt_rq, prt_t, tail);
                        break;
                default:
                        __unreachable();
        }
}


static void
dequeue_fifo_task(struct runqueue_posix_rt *prt_rq, struct posix_rt_task_ctx *prt_t)
{
        dlist_del(&prt_t->runqueue_node);
        if (dlist_empty(&prt_rq->fifo[prt_t->priority])) {
                prt_rq->fifo_mask &= ~(1U << prt_t->priority);
        }
}


static void
dequeue_rr_task(struct runqueue_posix_rt *prt_rq, struct posix_rt_task_ctx *prt_t)
{
        dlist_del(&prt_t->runqueue_node);
        if (dlist_empty(&prt_rq->rr[prt_t->priority])) {
                prt_rq->rr_mask &= ~(1U << prt_t->priority);
        }
}


static void
dequeue_task(struct runqueue_posix_rt *prt_rq, struct posix_rt_task_ctx *prt_t)
{
        switch (prt_t->type) {
                case POSIX_RT_FIFO:
                        return dequeue_fifo_task(prt_rq, prt_t);
                case POSIX_RT_RR:
                        return dequeue_rr_task(prt_rq, prt_t);
                default:
                        __unreachable();
        }
}


static void
requeue_fifo_task(struct runqueue_posix_rt *prt_rq, struct posix_rt_task_ctx *prt_t, bool tail)
{
        dequeue_fifo_task(prt_rq, prt_t);
        enqueue_fifo_task(prt_rq, prt_t, tail);
}


static void
requeue_rr_task(struct runqueue_posix_rt *prt_rq, struct posix_rt_task_ctx *prt_t, bool tail)
{
        dequeue_rr_task(prt_rq, prt_t);
        enqueue_rr_task(prt_rq, prt_t, tail);
}


static void
requeue_task(struct runqueue_posix_rt *prt_rq, struct posix_rt_task_ctx *prt_t, bool tail)
{
        switch (prt_t->type) {
                case POSIX_RT_FIFO:
                        requeue_fifo_task(prt_rq, prt_t, tail);
                        break;
                case POSIX_RT_RR:
                        requeue_rr_task(prt_rq, prt_t, tail);
                        break;
                default:
                        __unreachable();
        }
}


static void
posix_rt_sched_enqueue_task(struct runqueue *runqueue, struct task *task)
{
        struct runqueue_posix_rt *prt_rq = &runqueue->posix_rt;
        struct posix_rt_task_ctx *prt_t = &task->posix_rt;

        enqueue_task(prt_rq, prt_t, true);
}


static void
posix_rt_sched_dequeue_task(struct runqueue *runqueue, struct task *task, bool migrating)
{
        (void) migrating;
        struct runqueue_posix_rt *prt_rq = &runqueue->posix_rt;
        struct posix_rt_task_ctx *prt_t = &task->posix_rt;

        dequeue_task(prt_rq, prt_t);
}


static struct task *
posix_rt_sched_next_task(struct runqueue *runqueue, struct task *cur_task)
{
        (void) cur_task;
        struct runqueue_posix_rt *prt_rq = &runqueue->posix_rt;
        struct posix_rt_task_ctx *prt_t;
        struct dlist_node *node;
        struct task *task;
        unsigned int list;

        if (prt_rq->fifo_mask) {
                list = ffs(prt_rq->fifo_mask) - 1;
                node = prt_rq->fifo[list].next;
        } else if (prt_rq->rr_mask) {
                list = ffs(prt_rq->rr_mask) - 1;
                node = prt_rq->rr[list].next;
        } else {
                return nullptr;
        }

        prt_t = dlist_entry(node, struct posix_rt_task_ctx, runqueue_node);
        return container_of(prt_t, struct task, posix_rt);
}


static void
posix_rt_sched_yield_task(struct runqueue *runqueue, struct task *task)
{
        struct runqueue_posix_rt *prt_rq = &runqueue->posix_rt;
        struct posix_rt_task_ctx *prt_t = &task->posix_rt;
        
        requeue_task(prt_rq, prt_t, true);
}


static void
tick_fifo_task(struct runqueue *runqueue, struct task *task)
{
        struct runqueue_posix_rt *prt_rq = &runqueue->posix_rt;
        struct posix_rt_task_ctx *prt_t = &task->posix_rt;

        if (ffs(prt_rq->fifo_mask) - 1 < prt_t->priority) {
                sched_preempt_needed_runqueue(runqueue);
        }
}


static void
tick_rr_task(struct runqueue *runqueue, struct task *task)
{
        struct runqueue_posix_rt *prt_rq = &runqueue->posix_rt;
        struct posix_rt_task_ctx *prt_t = &task->posix_rt;

        if (--prt_t->timeslice == 0) {
                requeue_rr_task(prt_rq, prt_t, true);
                sched_preempt_needed_runqueue(runqueue);
        } else if (ffs(prt_rq->rr_mask) - 1 < prt_t->priority) {
                sched_preempt_needed_runqueue(runqueue);
        }
}


static void
posix_rt_sched_tick(struct runqueue *runqueue, struct task *task)
{
        struct posix_rt_task_ctx *prt_t = &task->posix_rt;

        switch (prt_t->type) {
                case POSIX_RT_FIFO:
                        tick_fifo_task(runqueue, task);
                        break;
                case POSIX_RT_RR:
                        tick_rr_task(runqueue, task);
                        break;
                default:
                        __unreachable();
        }

        return;
}


struct sched posix_rt_sched = {
        .init = posix_rt_sched_init,
        .init_task = posix_rt_sched_init_task,
        .deinit_task = posix_rt_sched_deinit_task,
        .enqueue_task = posix_rt_sched_enqueue_task,
        .dequeue_task = posix_rt_sched_dequeue_task,
        .next_task = posix_rt_sched_next_task,
        .yield_task = posix_rt_sched_yield_task,
        .tick = posix_rt_sched_tick,
        .pick_runqueue_and_enqueue = sched_pick_runqueue_and_enqueue_generic
};

