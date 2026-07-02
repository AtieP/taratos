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


#define POSIX_RT_NR_PRIOS 32


enum POSIXRTTaskType {
        POSIX_RT_FIFO,
        POSIX_RT_RR
};


struct posix_rt_task_ctx {
        enum POSIXRTTaskType type;
        unsigned char priority; /* 0...31 */

        struct dlist_node runqueue_node;
        unsigned char old_priority;
        unsigned int timeslice;
        bool expired;
};


struct runqueue_posix_rt {
        unsigned int tick_period;

        u32 fifo_mask;
        u32 rr_mask;

        struct dlist_node fifo[32];
        struct dlist_node rr[32];
};


extern struct sched posix_rt_sched;

