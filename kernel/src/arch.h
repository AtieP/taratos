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


#ifdef __x86_64__
#include <arch/x86/arch.h>
#else
#error Unknown architecture
#endif


__noreturn static inline void
cpu_play_dead(void)
{
        while (true) {
                arch_cpu_irqs_disable();
                arch_cpu_halt();
        }
}


void arch_irq_init(void);


bool arch_huge_pages_available(void);
bool arch_physical_address_range_can_be_huge_page(paddr_t start);


struct address_space;
struct address_space_region;
struct page;
void arch_kernel_address_space_prepare(void);
int arch_address_space_init(struct task *task, struct address_space *as);
int arch_address_space_region_mem_map(struct task *task, struct address_space_region *region,
                                    vaddr_t vstart, vaddr_t vend);
int arch_address_space_region_mem_unmap(struct task *task, struct address_space_region *region,
                                    vaddr_t vstart, vaddr_t vend);
int arch_address_space_region_anon_map_page(struct task *task, struct address_space_region *region,
                                    vaddr_t vaddr, struct page *page);
int arch_address_space_region_anon_unmap(struct task *task, struct address_space_region *region,
                                    vaddr_t vstart, vaddr_t vend, void (*page_callback)(struct page *page));
void arch_address_space_copy_kernel_page_tables(struct address_space *as);

struct task;
void arch_task_create(struct task *task);
struct task *arch_tasks_switch(struct task *task_new, struct task *task_prev);

static inline void arch_cpu_relax(void);
static inline void arch_cpu_halt(void);
static inline void arch_cpu_irqs_disable(void);
static inline void arch_cpu_irqs_enable(void);
static inline void arch_set_stack_and_jump(void *stack, void *target);
static inline struct cpu *arch_cpu_get(void);
static inline bool arch_cpu_irqs_enabled(void);

void arch_early_init(void);
void arch_init(void);
void arch_cpu_data_init(struct cpu *cpu);
int arch_cpu_init(bool bsp);

void arch_cpu_eoi(void);
void arch_smp_init(void);
void arch_smp_boot_cpu(int id);
