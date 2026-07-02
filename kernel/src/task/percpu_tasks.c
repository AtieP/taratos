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
#include <lib/cpuset.h>
#include <lib/spinlock.h>
#include <lib/print.h>
#include <mm/mm.h>
#include <task/percpu_tasks.h>


struct percpu_task {
        const char *name;
        struct percpu_task_ops *ops;
        struct dlist_node tasks_node;

        /*
         * Pointers to the spawned tasks. In the context of spawning the tasks,
         * having a null pointer means that the task has not been spawned.
         * When shooting down the per-cpu tasks, the tasks themselves will
         * know whether they have to exit or not by checking if the task
         * pointer in this array is null.
         */
        struct task *tasks[CONFIG_CPUS_MAX];
};


/* TODO: replace this with a mutex. */
/* Guards the list of tasks and the CPUs */
static spinlock_t percpu_tasks_lock;

static struct dlist_node percpu_tasks;
CPUSET_STATIC(percpu_tasks_cpus);


static void
percpu_task_fn(void *arg)
{
        struct percpu_task *percpu_task = arg;
        struct task *task = current_task();
        int cpu_id = cpu_get_id();

        print("%s: starting execution on CPU %d\n", percpu_task->name, cpu_id);

        while (true) {
                if (percpu_task->ops->should_run()) {
                        percpu_task->ops->fn();
                }
                wait_on_queue_if(&task->task_wait_queue, true,
                                 percpu_task->tasks[cpu_id] != nullptr);
                if (percpu_task->tasks[cpu_id] == nullptr) {
                        print("Deading! %s, %d\n", percpu_task->name, cpu_id);
                        return;
                }
        }

}


static void
percpu_task_spawn_on_cpu(struct percpu_task *percpu_task, int cpu_id)
{
        struct task *task;
        struct task_create percpu_task_create;
        struct task_create_cpu_affinity percpu_task_cpu_affinity;
        struct task_create_numa_policy percpu_task_numa_policy;

        percpu_task_create.cpu_affinity = &percpu_task_cpu_affinity;
        percpu_task_create.sched = nullptr;
        percpu_task_create.numa_policy = &percpu_task_numa_policy;
        percpu_task_create.acquire = true;

        CPUSET_STATIC_STRUCT_MEMBER_INIT(&percpu_task_cpu_affinity, cpu_affinity);
        cpuset_zero(&percpu_task_cpu_affinity.cpu_affinity);
        cpuset_set(&percpu_task_cpu_affinity.cpu_affinity, cpu_id);

        nodeset_zero(&percpu_task_numa_policy.nodeset);
        percpu_task_numa_policy.numa_policy = cpus[cpu_id]->idle_task.numa_policy.policy;
        nodeset_copy(&percpu_task_numa_policy.nodeset, &cpus[cpu_id]->idle_task.numa_policy.nodeset);

        /* dummy value so that the per-cpu task does not race us and exit prematurely */
        percpu_task->tasks[cpu_id] = (void *) 0xcafe;
        compiler_barrier();

        task = task_create_kernel(percpu_task->name, percpu_task_fn, percpu_task, &percpu_task_create);
        if (!task) {
                print("percpu_tasks: could not spawn task %s for CPU %d\n",
                      percpu_task->name, cpu_id);
        }

        percpu_task->tasks[cpu_id] = task;
}


static void
percpu_task_spawn_on_cpus(struct percpu_task *percpu_task)
{
        for_each_cpu(&percpu_tasks_cpus, cpu_id) {
                percpu_task_spawn_on_cpu(percpu_task, cpu_id);
        }
}


static void
percpu_tasks_destroy_on_cpu(int cpu_id)
{
        struct percpu_task *percpu_task;
        struct task *task;
        bool irq_flags;

        for_each_dlist_entry(&percpu_tasks, task_) {
                percpu_task = dlist_entry(task_, struct percpu_task, tasks_node);
                task = percpu_task->tasks[cpu_id];

                if (!task) {
                        continue;
                }

                /*
                 * Signal the task we want it to exit.
                 */
                wait_queue_block_sleepers(&task->task_wait_queue, &irq_flags);
                percpu_task->tasks[cpu_id] = nullptr;
                wait_queue_wake_tasks_locked(&task->task_wait_queue, WAKE_ALL_TASKS);
                wait_queue_unblock_sleepers(&task->task_wait_queue, &irq_flags);

                /*
                 * Make sure it has exited.
                 */
        }
}


/*
 * Create a new per-cpu task.
 */
int
percpu_task_create(const char *name, struct percpu_task_ops *ops)
{
        struct percpu_task *percpu_task = malloc(sizeof(struct percpu_task), OBJECT_ALLOC_ZERO);
        if (!percpu_task) {
                return -ERROR_OUT_OF_MEMORY;
        }

        percpu_task->name = name;
        percpu_task->ops = ops;

        spinlock(&percpu_tasks_lock);
        dlist_add_tail(&percpu_tasks, &percpu_task->tasks_node);
        percpu_task_spawn_on_cpus(percpu_task);
        spinunlock(&percpu_tasks_lock);

        return 0;
}


/*
 * The current CPU is going online. Spawn the per-cpu tasks on our CPU.
 */
void
percpu_tasks_cpu_online(void)
{
        int cpu_id = cpu_get_id();
        struct percpu_task *task;
        spinlock(&percpu_tasks_lock);
        cpuset_set(&percpu_tasks_cpus, cpu_id);
        for_each_dlist_entry(&percpu_tasks, task_) {
                task = dlist_entry(task_, struct percpu_task, tasks_node);
                percpu_task_spawn_on_cpu(task, cpu_id);
        }
        spinunlock(&percpu_tasks_lock);
}


/*
 * The current CPU is going offline. Destroy the per-cpu tasks on our CPU.
 */
void
percpu_tasks_cpu_offline(void)
{
        spinlock(&percpu_tasks_lock);
        cpuset_clear(&percpu_tasks_cpus, cpu_get_id());
        percpu_tasks_destroy_on_cpu(cpu_get_id());
        spinunlock(&percpu_tasks_lock);
}


/*
 * Initialize the per-cpu tasks system
 */
void
percpu_tasks_init(void)
{
        cpuset_zero(&percpu_tasks_cpus);
        dlist_init(&percpu_tasks);
}

