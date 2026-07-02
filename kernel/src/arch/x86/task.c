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


#include <arch.h>
#include <cpu.h>
#include <lib/string.h>
#include <task/task.h>

#include <lib/print.h>


struct task_create_frame {
        u64 r15, r14, r13, r12, rbp, rbx, rip;
};


void
arch_task_create(struct task *task)
{
        struct arch_task_data *arch_task_data = &task->arch_task_data;
        struct task_create_frame *frame;

        frame = task->kernel_stack - sizeof(struct task_create_frame);
        
        arch_task_data->rsp = (u64) frame;
        memset(frame, 0, sizeof(*frame));
        frame->rip = (u64) tasks_after_switch_new;
}


extern struct task *tasks_switch_asm(struct task *task_new, struct task *task_prev);


struct task *
arch_tasks_switch(struct task *task_new, struct task *task_prev)
{
        task_prev = tasks_switch_asm(task_new, task_prev);
        return task_prev;
}

