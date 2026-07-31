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
#include <lib/lists.h>
#include <task/task.h>


/* TODO: implement RCU and stop using the spinlock for working with the tasks list. */
struct dlist_node tasks;
spinlock_t tasks_lock = SPINLOCK_INIT;
pid_t tasks_cur_pid;
size_t tasks_count;
static struct object_cache tasks_cache;


static int
task_create_alloc_kernel_stacks(struct task *task)
{       
        task->kernel_stack = pages_alloc_task_map(task, KERNEL_STACK_SIZE_ORDER,
                                              PAGES_ALLOC_KERNEL_ZERO);
        if (!task->kernel_stack) {
                return -ERROR_OUT_OF_MEMORY;
        }

        task->kernel_stack += KERNEL_STACK_SIZE;

        return 0;
}


static void
task_free_kernel_stacks(struct task *task)
{
        pages_free_map(task->kernel_stack - KERNEL_STACK_SIZE);
}


static void
task_create_init_structure(struct task *task)
{
        /* All fields are zero-initialized when allocating the task */
        task->refcount = 1;

        spinlock_init(&task->lock);

        task->task_state = TASK_CREATING;
        wait_queue_init(&task->task_wait_queue);

        spinlock_init(&task->wait_lock);

        CPUSET_STATIC_STRUCT_MEMBER_INIT(task, cpu_affinity);
        cpuset_zero(&task->cpu_affinity);
}


static int
task_create_setup_data(struct task *task, struct task_create *task_data)
{
        struct task_create_cpu_affinity *cpu_affinity = nullptr;
        struct task_create_sched *sched = nullptr;
        struct task_create_numa_policy *numa_policy = nullptr;

        if (task_data) {
                cpu_affinity = task_data->cpu_affinity;
                sched = task_data->sched;
                numa_policy = task_data->numa_policy;
        }

        if (cpu_affinity) {
                cpuset_copy(&task->cpu_affinity, &cpu_affinity->cpu_affinity);
        } else {
                cpuset_fill(&task->cpu_affinity);
        }

        if (sched) {
                task->sched_type = sched->sched_type;
                switch (sched->sched_type) {
                        case SCHED_RMS:
                                memcpy(&task->rms, &sched->rms, sizeof(struct rms_task_ctx));
                                break;
                        case SCHED_POSIX_RT:
                                memcpy(&task->posix_rt, &sched->posix_rt, sizeof(struct posix_rt_task_ctx));
                                break;
                        case SCHED_FAIR:
                                /* XXX: remove this */
                                goto fair;
                        default:
                                return -ERROR_INVALID_VALUE;
                }
        } else {
                /* TODO: switch to SCHED_FAIR once it is implemented. */
fair:
                task->sched_type = SCHED_POSIX_RT;
                task->posix_rt.type = POSIX_RT_RR;
                task->posix_rt.priority = 31;
        }

        switch (task->sched_type) {
                case SCHED_RMS:
                        task->sched = &rms_sched;
                        break;
                case SCHED_POSIX_RT:
                        task->sched = &posix_rt_sched;
                        break;
                case SCHED_IDLE:
                        task->sched = &idle_sched;
                        break;
                default:
                        __unreachable();
        }

        if (numa_policy) {
                task->numa_policy.policy = numa_policy->numa_policy;
                switch (numa_policy->numa_policy) {
                        case NUMA_POLICY_DEFAULT:
                                break;
                        case NUMA_POLICY_BIND:
                        case NUMA_POLICY_INTERLEAVE:
                        case NUMA_POLICY_PREFERRED:
                                task->numa_policy.nodeset = numa_policy->nodeset;
                                break;
                        default:
                                return -ERROR_INVALID_VALUE;
                }
        } else {
                task->numa_policy.policy = NUMA_POLICY_DEFAULT;
                nodeset_zero(&task->numa_policy.nodeset);
        }
        task->numa_policy.last_node = 0;

        if (task_data && task_data->acquire) {
                refcount_inc(&task->refcount);
        }

        return 0;
}


static void
task_create_assign_pid_and_link(struct task *task)
{
        spinlock(&tasks_lock);
        task->pid = tasks_cur_pid++;
        tasks_count++;
        dlist_add_tail(&tasks, &task->tasks_list_node);
        spinunlock(&tasks_lock);
}


static struct task *
task_create_prepare(enum TaskType type, const char *name, struct task_create *task_data)
{
        int err;
        struct task *task;

        task = object_cache_alloc(&tasks_cache, OBJECT_ALLOC_ZERO);
        if (!task) {
                err = -ERROR_OUT_OF_MEMORY;
                goto fail_alloc;
        }

        task->comm = name;
        task->task_type = type;

        task_create_init_structure(task);
        if ((err = task_create_setup_data(task, task_data))) {
                goto fail_setup_data;
        }

        if ((err = task_create_alloc_kernel_stacks(task))) {
                goto fail_stacks_alloc;
        }

        arch_task_create(task);

        return task;

fail_stacks_alloc:
fail_setup_data:
        object_cache_free(&tasks_cache, task);
fail_alloc:
        return ERR_PTR(err);
}


static void
task_create_prepare_undo(struct task *task)
{
        task_free_kernel_stacks(task);
        object_cache_free(&tasks_cache, task);
}


static int
task_create_run(struct task *task)
{
        int err;

        err = task->sched->init_task(task);
        if (err) {
                return err;
        }

        task_create_assign_pid_and_link(task);

        task->task_state = TASK_RUNNABLE;
        task->sched->pick_runqueue_and_enqueue(task);

        return 0;
}


struct task *
task_create_kernel(const char *name, void (*fn)(void *), void *private_data, struct task_create *task_data)
{
        struct task *task;
        int err;
        
        task = task_create_prepare(TASK_KERNEL, name, task_data);
        if (IS_ERR_PTR(task)) {
                return task;
        }

        task->task_kernel_data.fn = fn;
        task->task_kernel_data.private_data = private_data;

        address_space_get(&kernel_address_space);
        task->address_space = &kernel_address_space;

        err = task_create_run(task);
        if (err) {
                task_create_prepare_undo(task);
                return ERR_PTR(err);
        }

        return task;
}


struct task *
task_create_vcpu(const char *name, void (*fn)(void *), void *private_data, struct task_create *task_data)
{
        struct task *task;
        struct address_space *as;
        int err;
        
        task = task_create_prepare(TASK_VCPU, name, task_data);
        if (IS_ERR_PTR(task)) {
                return task;
        }

        as = address_space_alloc(task);
        if (IS_ERR_PTR(as)) {
                task_create_prepare_undo(task);
                return ERR_PTR(PTR_ERR(as));
        }

        task->address_space = as;
        task->task_kernel_data.fn = fn;
        task->task_kernel_data.private_data = private_data;

        err = task_create_run(task);
        if (err) {
                task_create_prepare_undo(task);
                return ERR_PTR(err);
        }

        return task;
}


struct task *
tasks_switch(struct task *task_new, struct task *task_prev)
{
        task_prev = arch_tasks_switch(task_new, task_prev);
        tasks_after_switch(task_new, task_prev);
        return task_prev;
}


void
tasks_after_switch(struct task *task_new, struct task *task_prev)
{
        (void) task_new;

        if (task_prev->task_state == TASK_DEAD) {
                task_release(task_prev);
        }

        /*
         * Has the previous task been blocked on a wait queue?
         * (See comment on wait.c)
         */
        if (task_prev->task_state == TASK_BLOCKED
            || task_prev->task_state == TASK_BLOCKED_INTERRUPTIBLE) {
                wait_queue_task_after_switch(task_prev);
        }
}


void
tasks_after_switch_new(struct task *task_new, struct task *task_prev)
{
        tasks_after_switch(task_new, task_prev);
        sched_after_task_switch_new(task_new, task_prev);
        
        if (task_new->task_type == TASK_KERNEL || task_new->task_type == TASK_VCPU) {
                task_new->task_kernel_data.fn(task_new->task_kernel_data.private_data);
                task_exit();
        } else {
                task_exit();
        }
}


void
task_exit(void)
{
        struct task *task = current_task();

        task->task_state = TASK_EXITING;

        arch_cpu_irqs_disable();
        sched_dequeue(task);
        task->task_state = TASK_DEAD;
        sched_irqs_disabled();
}


void
task_free(struct task *task)
{
        bool irq_flags;

        spinlock_irq(&tasks_lock, &irq_flags);
        tasks_count--;
        dlist_del(&task->tasks_list_node);
        spinunlock_irq(&tasks_lock, &irq_flags);

        task_free_kernel_stacks(task);
        object_cache_free(&tasks_cache, task);
}


void
tasks_init(void)
{
        object_cache_init(&tasks_cache, "tasks", sizeof(struct task),
                          CPU_CACHELINE_SIZE, nullptr, nullptr, OBJECT_ALLOC_ZERO);
        dlist_init(&tasks);
}


void
task_idle_init(struct cpu *cpu)
{
        struct task *idle_task = &cpu->idle_task;
        struct task_create idle_task_create;
        struct task_create_cpu_affinity idle_task_cpu_affinity;
        struct task_create_sched idle_task_sched;
        struct task_create_numa_policy idle_task_numa_policy;

        /*
         * We explicitely initialize the idle task with these specific
         * values because it will act as a staple for per-CPU tasks.
         */

        CPUSET_STATIC_STRUCT_MEMBER_INIT(&idle_task_cpu_affinity, cpu_affinity);
        cpuset_zero(&idle_task_cpu_affinity.cpu_affinity);
        cpuset_set(&idle_task_cpu_affinity.cpu_affinity, cpu->id);

        idle_task_sched.sched_type = SCHED_IDLE;

        idle_task_numa_policy.numa_policy = NUMA_POLICY_PREFERRED;
        nodeset_copy(&idle_task_numa_policy.nodeset, &cpu->nodeset);

        idle_task_create.cpu_affinity = &idle_task_cpu_affinity;
        idle_task_create.sched = &idle_task_sched;
        idle_task_create.numa_policy = &idle_task_numa_policy;
        idle_task_create.acquire = true;

        task_create_init_structure(idle_task);
        task_create_setup_data(idle_task, &idle_task_create);

        address_space_get(&kernel_address_space);
        idle_task->address_space = &kernel_address_space;

        idle_task->comm = "Idle";
        idle_task->task_type = TASK_IDLE;
        idle_task->sched = &idle_sched;
        idle_task->pid = -1;
        idle_task->task_state = TASK_RUNNABLE;
        idle_task->runqueue = &cpu->runqueue;
}

