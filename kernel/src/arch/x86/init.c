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


#include <acpi/acpi.h>
#include <panic.h>
#include <cpu.h>
#include <lib/print.h>
#include <lib/string.h>
#include <lib/spinlock.h>
#include <mm/mm.h>
#include <time.h>


#include "arch.h"
#include "apic.h"
#include "x86.h"
#include "msr.h"
#include "io.h"
#include "features.h"
#include "vm/amd/amd.h"


static void
smap_smep_umip_wp_setup(void)
{
        if (cpu_smap_available) {
                cr4_set(CR4_SMAP);
        }

        if (cpu_smep_available) {
                cr4_set(CR4_SMEP);
        }

        if (cpu_umip_available) {
                cr4_set(CR4_UMIP);
        }

        cr0_set(CR0_WP);
}


static void
pse_pge_setup(void)
{
        /*
         * We enable these bits in the SMP trampoline, but we cannot leave the 
         * BSP without these bits enabled
         */
        cr4_set(CR4_PSE | CR4_PGE);
}


static void
pat_setup(void)
{
        /*
         * Use the same PAT configuration as the one provided by Limine:
         *
         * PA0: WB
         * PA1: WT
         * PA2: UC-
         * PA3: UC
         * PA4: WP
         * PA5: WC
         * 
         * PA6 and PA7 are unspecified, so set their values as the ones following
         * power-up or reset:
         * 
         * PA6: UC-
         * PA7: UC
         * 
         * We don't use PA6 or PA7 anywhere in the kernel. PA5 is only
         * changed from WT to WC, so flushing the entire TLB shall be enough.
         */

        unsigned int uc = 0, wc = 1, wt = 4, wp = 5, wb = 6, uc_minus = 7;

        struct msr_regs regs = {
                .ecx = MSR_PAT,
                .eax = (wb) | (wt << 8) | (uc_minus << 16) | (uc << 24),
                .edx = (wp) | (wc << 8) | (uc_minus << 16) | (uc << 24)
        };

        wrmsr(&regs);

        /* At this point, we have global pages enabled, so we can flip its cr4 bit to flush the TLB */
        cr4_clear(CR4_PGE);
        cr4_set(CR4_PGE);
}


int
arch_cpu_init(bool bsp)
{
        struct cpu **cpu;
        u32 apic_id = apic_get_self_id_early();
        cpu = cpu_get_by_hw_id(apic_id);

        if (!cpu) {
                print("x86: could not map APIC ID %u to firmware-provided CPU\n",
                      apic_id);
                goto fail_apic_id;
        }

        if (bsp) {
                cpu_boot_id = (*cpu)->id;
        }

        gdt_load(*cpu);
        idt_load();

        gs_base_write((u64) *cpu);
        kernel_gs_base_write((u64) *cpu);

        pse_pge_setup();
        pat_setup();
        smap_smep_umip_wp_setup();
        sse_setup();

        if (cpu_xsave_available) {
                xsave_setup();
                xcr0_features_set();
        }

        apic_configure_ops();
        cpu_get()->arch_cpu_data.apic_ops->init();
        cpu_get()->arch_cpu_data.apic_ops->enable();
        cpu_get()->arch_cpu_data.tsc_freq = tsc_frequency();
        apic_timer_register();

        struct timer *apic_timer = timer_get_acquire(TIMER_CPU);
        if (!apic_timer) {
                panic("x86: could not retrieve APIC timer\n");
        }

        (*cpu)->timer = apic_timer;

        timer_configure(apic_timer, TIMER_PERIODIC);
        timer_irq_configure(apic_timer, 0, 0, INT_SCHEDULER_TICK);

        cpu_rt_mode_set();

        cpu_topology_detect();

        if (cpu_svm_available) {
                amd_svm_enable();
        }

        return 0;

fail_apic_id:
        if (bsp) {
                panic("x86: could not initialize BSP\n");
        }
        return -ERROR_INVALID_VALUE;
}



void
arch_init(void)
{
        arch_cpu_init(true);
}


void
arch_cpu_data_init(struct cpu *cpu)
{
        gdt_init(cpu);
}


extern struct cpu init_cpu;


void
arch_early_init(void)
{
        idt_init();
        idt_load();

        gs_base_write((u64) &init_cpu);
        kernel_gs_base_write((u64) &init_cpu);
}

