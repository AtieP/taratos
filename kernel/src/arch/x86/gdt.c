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


#include <lib/defs.h>
#include <panic.h>
#include <lib/print.h>
#include "x86.h"
#include <mm/mm.h>
#include <cpu.h>


struct tss {
        u32 reserved1;
        u64 rsp0, rsp1, rsp2;
        u64 reserved2;
        u64 ist1, ist2, ist3, ist4, ist5, ist6, ist7;
        u64 reserved3;
        u16 reserved4;
        u16 iomap;
} __packed;


static_assert(sizeof(struct tss) == 104);


void
gdt_init(struct cpu *cpu)
{
        u64 *gdt;
        struct tss *tss;

        gdt = pages_alloc_task_map(&cpu->idle_task, KERNEL_IRQ_STACK_SIZE_ORDER,
                                   PAGES_ALLOC_KERNEL_ZERO | PAGES_ALLOC_NO_WAIT | PAGES_ALLOC_TRY_HARD);
        if (!gdt) {
                print("x86: could not allocate GDT/TSS for CPU %d\n", cpu->id);
                goto fail_gdt_alloc;
        }

        tss = (void *) gdt + sizeof(u64) * 8;

        gdt[0] = 0;                             /* Null segment */
        gdt[1] = 0x00a09b0000000000;            /* 64-bit kernel code segment */
        gdt[2] = 0x00c0930000000000;            /* 64-bit kernel data segment */
        gdt[3] = 0x00a0fb0000000000;            /* 64-bit user code segment */
        gdt[4] = 0x00c0f30000000000;            /* 64-bit user data segment */
        
        /* TSS */
        gdt[5] = 0x0080890000000067;
        gdt[6] = (u32) ((u64) tss >> 32);                       /* Base high */
        gdt[5] |= (u32) ((u64) tss & 0xffff) << 16;             /* Base low */
        gdt[5] |= (((u64) tss >> 16) & 0xff) << 32;             /* Base mid 1 */
        gdt[5] |= (((u64) tss >> 24) & 0xff) << 56;             /* Base mid 2 */

        tss->ist1 = (u64) pages_alloc_task_map(&cpu->idle_task, KERNEL_IRQ_STACK_SIZE_ORDER,
                                               PAGES_ALLOC_KERNEL_ZERO | PAGES_ALLOC_NO_WAIT | PAGES_ALLOC_TRY_HARD);
        if (!tss->ist1) {
                print("x86: could not allocate IST1 (NMI interrupt stack) for "
                      "CPU %d\n", cpu->id);
                goto fail_ist1_alloc;
        }

        tss->ist2 = (u64) pages_alloc_task_map(&cpu->idle_task, KERNEL_IRQ_STACK_SIZE_ORDER,
                                               PAGES_ALLOC_KERNEL_ZERO | PAGES_ALLOC_NO_WAIT | PAGES_ALLOC_TRY_HARD);
        if (!tss->ist2) {
                print("x86: could not allocate IST2 (Double fault interrupt stack) "
                      "for CPU %d\n", cpu->id);
                goto fail_ist2_alloc;
        }

        tss->ist3 = (u64) pages_alloc_task_map(&cpu->idle_task, KERNEL_IRQ_STACK_SIZE_ORDER,
                                               PAGES_ALLOC_KERNEL_ZERO | PAGES_ALLOC_NO_WAIT | PAGES_ALLOC_TRY_HARD);
        if (!tss->ist3) {
                print("x86: could not allocate IST3 (Machine check exception "
                      "interrupt stack) for CPU %d\n", cpu->id);
                goto fail_ist3_alloc;
        }

        tss->ist4 = (u64) pages_alloc_task_map(&cpu->idle_task, KERNEL_IRQ_STACK_SIZE_ORDER,
                                               PAGES_ALLOC_KERNEL_ZERO | PAGES_ALLOC_NO_WAIT | PAGES_ALLOC_TRY_HARD);
        if (!tss->ist4) {
                print("x86: could not allocate IST4 (Debug trap interrupt stack) "
                      "for CPU %d\n", cpu->id);
                goto fail_ist4_alloc;
        }

        tss->ist1 += KERNEL_IRQ_STACK_SIZE;
        tss->ist2 += KERNEL_IRQ_STACK_SIZE;
        tss->ist3 += KERNEL_IRQ_STACK_SIZE;
        tss->ist4 += KERNEL_IRQ_STACK_SIZE;

        cpu->arch_cpu_data.gdt_base = (u64) gdt;
        cpu->arch_cpu_data.gdt_limit = sizeof(u64) * 8 - 1;
        cpu->arch_cpu_data.gdt = gdt;

        return;

fail_ist4_alloc:
        pages_free_map((void *) tss->ist3);
fail_ist3_alloc:
        pages_free_map((void *) tss->ist2);
fail_ist2_alloc:
        pages_free_map((void *) tss->ist1);
fail_ist1_alloc:
        pages_free_map(gdt);
        cpu->arch_cpu_data.gdt = nullptr;
fail_gdt_alloc:
        panic("x86: could not initialize GDT for CPU %d\n", cpu->id);
}


void
gdt_load(struct cpu *cpu)
{

        asm volatile(
                "lgdt (%0)\n\t"
                "mov $0x10, %%rax\n\t"
                "mov %%rax, %%ds\n\t"
                "mov %%rax, %%es\n\t"
                "mov %%rax, %%fs\n\t"
                "mov %%rax, %%gs\n\t"
                "mov %%rax, %%ss\n\t"
                "pushq $0x08\n\t"
                "pushq $1f\n\t"
                "lretq\n\t"
                "1:\n\t"
                "mov $0x28, %%eax\n\t"
                "ltr %%eax\n\t"
                :: "r"(&cpu->arch_cpu_data.gdt_limit)
                : "rax", "memory");
}
