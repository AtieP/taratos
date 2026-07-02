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


#include <arch.h>
#include <config.h>
#include <mm/mm.h>
#include <lib/atomic.h>
#include <lib/defs.h>
#include <lib/cpuset.h>
#include <lib/spinlock.h>
#include <lib/lists.h>
#include <task/sched.h>
#include <task/task.h>


struct cpu_irq_data {
        spinlock_t lock;
        unsigned int nr_irqs;
        struct slist_node *irq_descs[IRQS_COUNT];
};


enum CPUState {
        CPU_SHUTDOWN,           /* CPU is powered off. */
        CPU_OFFLINE,            /* CPU is not able to schedule tasks. */
        CPU_ONLINE              /* CPU is able to schedule tasks. */
};


enum CPUGroupLevel {
        CPU_GROUP_CORE,
        CPU_GROUP_SOCKET
};


struct runqueue;
struct cpu {
        struct cpu *self;

        /* Scheduling related information */
        struct task     *current_task;
        spinlock_t      sched_lock;
        enum CPUState   state;
        bool            rt_mode;
        struct task     idle_task;
        struct runqueue runqueue;

        /* Topology information */
        spinlock_t              topo_lock;
        bool                    topo_initialized;
        int                     id;
        u32                     hw_id;
        u32                     acpi_uid;
        struct node             *node;
        nodeset_t               nodeset;              /* Really the same as node->id */
        struct slist_node       topo_group_node;
        unsigned int            topo_group_socket_id;
        unsigned int            topo_group_core_id;
        struct cpu_group        *topo_core_group;
        unsigned int            topo_group_thread_id;
        u32                     topo_group_thread_hw_id;

        /* IRQ information */
        struct cpu_irq_data     irqs;

        /* Timer */
        struct timer            *timer;
        u64                     timer_ticks;
        u64                     tick_freq;
        bool                    timekeeping_cpu;
        spinlock_t              timer_events_lock;
        struct dlist_node       timer_events;

        /* Architecture specific */
        struct arch_cpu_data    arch_cpu_data;
} __cacheline_aligned;


struct cpu_group {
        spinlock_t              lock;
        enum CPUGroupLevel      level;
        unsigned int            id;
        unsigned int            child_next_id;
        u32                     hw_id;
        struct cpu_group        *parent;
        struct slist_node       siblings_node;
        struct slist_node       *children;
};


#define CPU_DATA_ORDER 1
static_assert(sizeof(struct cpu) <= PAGE_SIZE * (1 << CPU_DATA_ORDER));


extern struct cpu *cpus[CONFIG_CPUS_MAX];

/*
 * Special considerations are taken for the boot CPU:
 * - firmware events are handled on this CPUs to avoid firmware bugs
 * - it cannot be shut down
 * - if an IRQ cannot be assigned to any CPU due to its affinity,
 *   it will be placed on it.
 */
extern int cpu_boot_id;

extern u32 cpu_id_hw_id_map[CONFIG_CPUS_MAX];
extern u32 cpu_id_acpi_uid_map[CONFIG_CPUS_MAX];

extern size_t cpus_count;

extern struct slist_node *cpu_sockets_list;


void cpu_topology_init(void);
void cpu_topology_setup(u32 socket_hw_id, u32 core_hw_id, u32 thread_hw_id);


/* (todo) RCU-protected CPU bitmaps */
extern spinlock_t cpus_write_lock;

/* Present CPUs. Includes slots for hot-pluggable CPUs. */
extern cpuset_t cpus_present;

/* Enabled CPUs. These CPUs are physically present in the system. */
extern cpuset_t cpus_enabled;

/* Online CPUs. They're executing code and can schedule tasks. */
extern cpuset_t cpus_online;


static inline struct cpu **
cpu_get_by_hw_id(u32 hw_id)
{
        size_t i;

        for (i = 0; i < cpus_count; i++) {
                if (cpu_id_hw_id_map[i] == hw_id) {
                        return &cpus[i];
                }
        }

        return nullptr;
}


void cpu_data_alloc(int cpu_id, int node_id);

#define cpu_get() arch_cpu_get()

static inline int
cpu_get_id(void)
{
        return cpu_get()->id;
}


static inline u32
cpu_get_hw_id(void)
{
        return cpu_get()->hw_id;
}


static inline u32
cpu_get_acpi_uid(void)
{
        return cpu_get()->acpi_uid;
}


static inline struct cpu_irq_data *
cpu_get_irq_data(void)
{
        return &cpu_get()->irqs;
}


static inline struct arch_cpu_data *
cpu_get_arch_data(void)
{
        return &cpu_get()->arch_cpu_data;
}


static inline void
cpu_state_set_shutdown(void)
{
        atomic_write(&cpu_get()->state, CPU_SHUTDOWN, memory_order_seq_cst);
}


static inline void
cpu_state_set_offline(void)
{
        atomic_write(&cpu_get()->state, CPU_OFFLINE, memory_order_seq_cst);
}


static inline void
cpu_state_set_online(void)
{
        atomic_write(&cpu_get()->state, CPU_ONLINE, memory_order_seq_cst);
}


static inline enum CPUState
cpu_state_get(struct cpu *cpu)
{
        return atomic_read(&cpu->state, memory_order_seq_cst);
}


static inline void
cpu_rt_mode_set(void)
{
        atomic_write(&cpu_get()->rt_mode, true, memory_order_seq_cst);
}


static inline void
cpu_rt_mode_unset(void)
{
        atomic_write(&cpu_get()->rt_mode, false, memory_order_seq_cst);
}


static inline bool
cpu_rt_mode(struct cpu *cpu)
{
        return atomic_read(&cpu->rt_mode, memory_order_relaxed);
}


__noreturn void cpu_panic_all(void);


