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
#include <mm/mm.h>
#include <lib/print.h>
#include <task/percpu_tasks.h>
#include <irq.h>


extern sym_t ap_trampoline_start, ap_trampoline_end;
struct ap_trampoline_data {
        u64 up_bitmap;
        void (*cpu_init_fn)(struct ap_trampoline_data *data);
        u64 kernel_cr3;
        u64 *stacks_ptr;
        u64 stack_idx;
        u32 *apic_ids;
        unsigned int apic_ids_count;
};


#define SMP_TRAMPOLINE_ADDR 0x1000


static void
ap_report_alive(struct ap_trampoline_data *data)
{
        u32 apic_id = apic_get_self_id_early();
        for (unsigned int i = 0; i < data->apic_ids_count; i++) {
                if (data->apic_ids[i] == apic_id) {
                        atomic_fetch_or(&data->up_bitmap, (1ULL << i), memory_order_release);
                }
        }
}


/* TODO: move this into init.c. (In the main directory) */
static void
ap_start(struct ap_trampoline_data *data)
{
        ap_report_alive(data);
        arch_cpu_init(false);
        irq_cpu_init();
        sched_cpu_online();
        percpu_tasks_cpu_online();
        sched_idle();
}


static int
boot_aps_map_trampoline(void)
{
        int ret = kernel_address_space_map_mem(
                SMP_TRAMPOLINE_ADDR, SMP_TRAMPOLINE_ADDR + (ap_trampoline_end - ap_trampoline_start),
                SMP_TRAMPOLINE_ADDR, SMP_TRAMPOLINE_ADDR + (ap_trampoline_end - ap_trampoline_start),
                AS_REGION_READ | AS_REGION_WRITE | AS_REGION_CODE
        );

        if (ret < 0) {
                print("x86: could not map memory region for AP startup trampoline\n");
        } else {
                memcpy((void *) SMP_TRAMPOLINE_ADDR, ap_trampoline_start, ap_trampoline_end - ap_trampoline_start);
        }

        return ret;
}


static inline struct ap_trampoline_data *
ap_trampoline_data_get(void)
{
        return (struct ap_trampoline_data *) (0x2000 - sizeof(struct ap_trampoline_data));       
}


static int
boot_aps_unmap_trampoline(void)
{
        int ret = kernel_address_space_unmap(SMP_TRAMPOLINE_ADDR, SMP_TRAMPOLINE_ADDR + (ap_trampoline_end - ap_trampoline_start));

        if (ret < 0) {
                print("x86: could not unmap memory region for AP startup trampoline\n");
        }

        return ret;
}


static void
boot_aps_prepare_trampoline(u64 *stacks_ptr, u32 *apic_ids, unsigned int apic_ids_count)
{
        struct ap_trampoline_data *data = ap_trampoline_data_get();
        data->up_bitmap = 0; 
        data->cpu_init_fn = ap_start;
        data->kernel_cr3 = kernel_address_space.page_tables;
        data->stacks_ptr = stacks_ptr;
        data->stack_idx = 0;
        data->apic_ids = apic_ids;
        data->apic_ids_count = apic_ids_count;
}


static int
boot_aps_allocate_stacks(u64 *stacks, unsigned int cpus_count)
{
        unsigned int i, j;
        int ret = 0;

        for (i = 0; i < cpus_count; i++) {
                stacks[i] = (u64) pages_alloc_map(KERNEL_STACK_SIZE_ORDER, PAGES_ALLOC_KERNEL_ZERO);
                if (!stacks[i]) {
                        print("x86: could not allocate a stack for an AP\n");
                        ret = -ERROR_OUT_OF_MEMORY;
                        break;
                }
                stacks[i] += KERNEL_STACK_SIZE;
        }

        if (ret) {
                for (j = 0; j < i; j++) {
                        pages_free_map((void *) stacks[j] - KERNEL_STACK_SIZE);
                }
        }

        return ret;
}


/*
 * Boot at most 64 CPUs at once. Assumes the trampoline is mapped.
 */
static int
boot_64_cpus(u32 apic_ids[64], unsigned int cpus_count)
{
        unsigned int i;
        int ret;
        u64 stacks[cpus_count], *up_bitmap = &ap_trampoline_data_get()->up_bitmap;
        struct apic_ops *apic_ops = cpu_get_arch_data()->apic_ops;
        u32 apic_id;

        if ((ret = boot_aps_allocate_stacks(stacks, cpus_count))) {
                return ret;
        }

        boot_aps_prepare_trampoline(stacks, apic_ids, cpus_count);

        for (i = 0; i < cpus_count; i++) {
                if (atomic_read(up_bitmap, memory_order_acquire) & (1ULL << i)) {
                        continue;
                }
                apic_id = apic_ids[i];
                apic_ops->send_ipi(apic_id, SMP_TRAMPOLINE_ADDR / 0x1000, APIC_INT_TYPE_INIT, APIC_INT_LEVEL_LOW, APIC_INT_TRIGGER_EDGE);
                apic_ops->send_ipi(apic_id, SMP_TRAMPOLINE_ADDR / 0x1000, APIC_INT_TYPE_STARTUP, APIC_INT_LEVEL_LOW, APIC_INT_TRIGGER_EDGE);
                apic_ops->send_ipi(apic_id, SMP_TRAMPOLINE_ADDR / 0x1000, APIC_INT_TYPE_STARTUP, APIC_INT_LEVEL_LOW, APIC_INT_TRIGGER_EDGE);
        }

        while (atomic_read(up_bitmap, memory_order_acquire) != ((1ULL << cpus_count) - 1)) {
                arch_cpu_relax();
        }

        return 0;
}


/*
 * Boot all enabled processors available from boot.
 */
void
arch_smp_init(void)
{
        u32 apic_ids[64], apic_id;
        unsigned int apic_ids_count = 0, cpus_initialized = 0;
        int ret;

        if ((ret = boot_aps_map_trampoline())) {
                return;
        }

        for_each_cpu_enabled(cpu) {
                apic_id = cpus[cpu]->hw_id;
                if (apic_id == cpu_get_hw_id()) {
                        continue;
                }

                apic_ids[apic_ids_count] = apic_id;
                apic_ids_count++;

                if (apic_ids_count % 64 == 0) {
                        boot_64_cpus(apic_ids, apic_ids_count - cpus_initialized);
                        cpus_initialized += 64;
                }
        }

        if (apic_ids_count != cpus_initialized) {
                boot_64_cpus(apic_ids, apic_ids_count - cpus_initialized);
        }

        boot_aps_unmap_trampoline();
}

