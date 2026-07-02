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
#include <lib/bitmap.h>
#include <panic.h>
#include <mm/mm.h>
#include <lib/print.h>


struct cpu *cpus[CONFIG_CPUS_MAX];
int cpu_boot_id;
size_t cpus_count;
u32 cpu_id_hw_id_map[CONFIG_CPUS_MAX];
u32 cpu_id_acpi_uid_map[CONFIG_CPUS_MAX];


spinlock_t cpus_write_lock = SPINLOCK_INIT;
CPUSET_STATIC(cpus_present);
CPUSET_STATIC(cpus_enabled);
CPUSET_STATIC(cpus_online);


static spinlock_t cpu_sockets_lock = SPINLOCK_INIT;
/* Created entries will never disappear. */
struct slist_node *cpu_sockets_list;
static int cpu_socket_next_id = 0;


void
cpu_data_alloc(int cpu_id, int node_id)
{
        struct cpu *cpu;

        cpu = pages_alloc_node_map(node_id, CPU_DATA_ORDER,
                                   PAGES_ALLOC_KERNEL_ZERO | PAGES_ALLOC_NO_WAIT | PAGES_ALLOC_TRY_HARD);
        if (!cpu) {
                panic("cpu: could not allocate CPU %d data\n", cpu_id, node_id);
        }

        cpu->self = cpu;

        spinlock_init(&cpu->sched_lock);
        cpu->state = CPU_OFFLINE;
        cpu->rt_mode = false;
        
        spinlock_init(&cpu->topo_lock);
        cpu->id = cpu_id;
        cpu->hw_id = cpu_id_hw_id_map[cpu_id];
        cpu->acpi_uid = cpu_id_acpi_uid_map[cpu_id];
        cpu->node = &nodes[node_id];
        nodeset_zero(&cpu->nodeset);
        nodeset_set(&cpu->nodeset, node_id);
        
        spinlock_init(&cpu->irqs.lock);
        arch_cpu_data_init(cpu);

        spinlock_init(&cpu->timer_events_lock);
        dlist_init(&cpu->timer_events);
        cpu->timer_ticks = 0;
        cpu->timekeeping_cpu = cpu_id == 0 ? true : false;

        task_idle_init(cpu);

        cpus[cpu_id] = cpu;
}


__noreturn void
cpu_panic_all(void)
{
        struct cpu *cpu;
        int our_cpu_id;

        arch_cpu_irqs_disable();
        our_cpu_id = cpu_get_id();

        for_each_cpu_enabled(cpu_id) {
                cpu = cpus[cpu_id];

                if ((int) cpu_id == our_cpu_id) {
                        continue;
                }

                /* TODO: do not do this. Make a generic IPI layer. */
                if (cpu_get()->arch_cpu_data.apic_ops) {
                        cpu_get()->arch_cpu_data.apic_ops->send_ipi(cpu->hw_id, INT_PANIC, 0, 0, 0);
                }
        }

        cpu_play_dead();
}


void
cpu_topology_init(void)
{
        slist_init_head(&cpu_sockets_list);
}


static struct cpu_group *
cpu_group_alloc(enum CPUGroupLevel level, u32 hw_id, unsigned int id,
                struct cpu_group *parent)
{
        struct cpu_group *group = malloc(sizeof(struct cpu_group), OBJECT_ALLOC_ZERO | OBJECT_ALLOC_NO_FAIL);

        group->level = level;
        group->hw_id = hw_id;
        group->id = id;
        group->parent = parent;
        slist_init_head(&group->children);
        spinlock_init(&group->lock);
        group->child_next_id = 0;
        if (parent) {
                slist_add_head_atomic(&parent->children, &group->siblings_node);
        }

        return group;
}


/*
 * Inserts the CPU in the topology tree. If the nodes do not exist,
 * they will be created.
 */
void
cpu_topology_setup(u32 socket_hw_id, u32 core_hw_id, u32 thread_hw_id)
{
        struct cpu_group *socket_group, *core_group;
        struct cpu *cpu = cpu_get();
        unsigned int socket_id, core_id, thread_id;

        /*
         * If we have already done the process below, simply
         * insert ourselves back again.
         */
        if (cpu->topo_initialized) {
                slist_add_head_atomic(&cpu->topo_core_group->children, &cpu->topo_group_node);
                return;
        }

        spinlock(&cpu_sockets_lock);

        /* Search for such socket */
        for_each_slist_entry_atomic(cpu_sockets_list, socket_group_) {
                socket_group = slist_entry(socket_group_, struct cpu_group, siblings_node);
                if (socket_group->hw_id == socket_hw_id) {
                        socket_id = socket_group->id;
                        spinunlock(&cpu_sockets_lock);
                        goto have_socket_group;
                }
        }

        socket_id = cpu_socket_next_id++;
        spinunlock(&cpu_sockets_lock);

        socket_group = cpu_group_alloc(CPU_GROUP_SOCKET, socket_hw_id, socket_id, nullptr);
        slist_add_head_atomic(&cpu_sockets_list, &socket_group->siblings_node);

have_socket_group:
        /* Inside the socket group, look for such core */
        spinlock(&socket_group->lock);

        for_each_slist_entry_atomic(socket_group->children, core_group_) {
                core_group = slist_entry(core_group_, struct cpu_group, siblings_node);
                if (core_group->hw_id == core_hw_id) {
                        core_id = core_group->id;
                        spinunlock(&socket_group->lock);
                        goto have_core_group;
                }
        }

        core_id = socket_group->child_next_id++;
        spinunlock(&socket_group->lock);

        core_group = cpu_group_alloc(CPU_GROUP_CORE, core_hw_id, core_id, socket_group);

have_core_group:
        /* Finally, inside the core group, insert this CPU. */
        spinlock(&core_group->lock);
        thread_id = core_group->child_next_id++;
        spinunlock(&core_group->lock);

        cpu->topo_group_socket_id = socket_id;
        cpu->topo_group_core_id = core_id;
        cpu->topo_group_thread_id = thread_id;
        cpu->topo_core_group = core_group;
        cpu->topo_initialized = true;
        slist_add_head_atomic(&core_group->children, &cpu->topo_group_node);
}

