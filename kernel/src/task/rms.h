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


struct rms_task_ctx {
        unsigned int exec;
        unsigned char period;   /* Power of two. */

        struct dlist_node rms_tasks_node;
        struct dlist_node rms_runqueue_node;

        bool registered : 1;    /* The runqueue is aware of the task. */
        bool blocked : 1;       /* Task is dequeued, without the purpose of being migrated. */
        bool expired : 1;       /* Task has expired execution. */
        bool yielded : 1;       /* Task has yielded the rest of its execution time. */

        unsigned int cur_exec;
};


#define RMS_NR_PRIOS 16


struct runqueue_rms {
        atomic_uint_t load;

        u64 last_tick;

        u32 active_mask;
        struct dlist_node active_tasks[RMS_NR_PRIOS];

        u32 expired_mask;
        struct dlist_node expired_tasks[RMS_NR_PRIOS];

        u32 blocked_mask;
        struct dlist_node blocked_tasks[RMS_NR_PRIOS];

        u32 tasks_mask;
        struct dlist_node tasks[RMS_NR_PRIOS];
};


extern struct sched rms_sched;

void sched_enter_rms_sched(void);
void sched_exit_rms_sched(void);

