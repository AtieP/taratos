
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
#include "apic.h"
#include "x86.h"
#include "io.h"
#include <panic.h>
#include <lib/print.h>
#include <acpi/acpi.h>
#include <time.h>
#include <irq.h>


#define APIC_ID 0x20

#define APIC_VERSION 0x30
#define APIC_TPR 0x80
#define APIC_EOI 0xb0
#define APIC_SPURIOUS 0xf0
#define APIC_ISR 0x100
#define APIC_TMR 0x180
#define APIC_IRR 0x200
#define APIC_ESR 0x280
#define APIC_ICR 0x300

#define APIC_LVT_TIMER 0x320
#define APIC_LVT_LINT0 0x350
#define APIC_LVT_LINT1 0x360
#define APIC_LVT_ERROR 0x370

#define APIC_LVT_MASK (1 << 16)

#define APIC_TIMER_INITIAL_COUNT 0x380
#define APIC_TIMER_CURRENT_COUNT 0x390
#define APIC_TIMER_DIVIDE 0x3e0


#define apic_state() &(cpu_get()->arch_cpu_data.apic)


static void
madt_nmi_callback(void *ent, void *private_data)
{
        struct apic_state *apic = private_data;
        struct acpi_entry_hdr *ent_hdr = ent;
        struct acpi_madt_lapic_nmi *xapic_nmi;
        struct acpi_madt_x2apic_nmi *x2apic_nmi;
        unsigned int lint, flags;
        bool level, low;

        /* Linux ignores these entries */

        switch (ent_hdr->type) {
                case ACPI_MADT_ENTRY_TYPE_LAPIC_NMI:
                        xapic_nmi = ent;
                        if (xapic_nmi->uid == cpu_get_acpi_uid()
                            || xapic_nmi->uid == 0xff) {
                                lint = xapic_nmi->lint;
                                flags = xapic_nmi->flags;
                                break;
                        }
                        return;
                case ACPI_MADT_ENTRY_TYPE_LOCAL_X2APIC_NMI:
                        x2apic_nmi = ent;
                        if (x2apic_nmi->uid == cpu_get_acpi_uid()
                            || x2apic_nmi->uid == 0xffffffff) {
                                lint = x2apic_nmi->lint;
                                flags = x2apic_nmi->flags;
                                break;
                        }
                        return;
                default:
                        return;
        }

        switch ((flags >> 2) & 0x03) {
                case 0:         /* NMI must always be edge sensitive */
                case 1:
                        level = false;
                        break;
                case 3:
                        print("x86: invalid NMI LINT %u trigger: must be edge, is level\n");
                        return;
                default:
                        print("x86: unknown NMI LINT %u trigger %u\n",
                              lint, (flags >> 2) & 0x03);
                        return;
        }

        switch (flags & 0x03) {
                case 0:
                case 1:
                        low = false;
                        break;
                case 3:
                        low = true;
                        break;
                default:
                        print("x86: unknown NMI LINT %u polarity %u\n",
                              lint, flags & 0x03);
                        return;
        }

        switch (lint) {
                case 0:
                        apic->lint0_nmi = true;
                        apic->lint0_low = low;
                        apic->lint0_level = level;
                        break;
                case 1:
                        apic->lint1_nmi = true;
                        apic->lint1_low = low;
                        apic->lint1_level = level;
                        break;
                default:
                        print("x86: invalid NMI LINT %u\n", lint);
                        return;
        }
}


static void
apic_init(struct apic_state *apic)
{
        apic->lint0_nmi = false;
        apic->lint1_nmi = false;

        if (
            acpi_madt_entries_iter(ACPI_MADT_ENTRY_TYPE_LAPIC_NMI, madt_nmi_callback, apic) < 0 ||
            acpi_madt_entries_iter(ACPI_MADT_ENTRY_TYPE_LOCAL_X2APIC_NMI, madt_nmi_callback, apic) < 0) {
                panic("x86: MADT not found for APIC initialization\n");
        }

        /* Masks all LVTs too */
        apic->write(apic, APIC_SPURIOUS, 0);
}


static void
apic_enable(struct apic_state *apic)
{
        /*
         * This is kinda funny. If we don't software enable the APIC before
         * configuring the LVT entries, attempting to clear the LVT masks
         * will do nothing at all.
         * QEMU KVM vs TCG has been biting me with this: KVM (obviously)
         * does this, while TCG does not.
         */
        apic->write(apic, APIC_SPURIOUS, (1 << 8) | INT_SPURIOUS);

        if (apic->lint0_nmi) {
                apic->write(apic, APIC_LVT_LINT0,
                        (apic->lint0_level << 15)
                        | (apic->lint0_low << 13)
                        | (APIC_INT_TYPE_NMI << 8));
        }
        
        if (apic->lint1_nmi) {
                apic->write(apic, APIC_LVT_LINT1,
                        (apic->lint1_level << 15)
                        | (apic->lint1_low << 13)
                        | (APIC_INT_TYPE_NMI << 8));
        }

        if (apic->timer_enabled) {
                apic->write(apic, APIC_LVT_TIMER,
                        apic->read(apic, APIC_LVT_TIMER)
                        & ~APIC_LVT_MASK);
        }

        apic->write(apic, APIC_LVT_ERROR, INT_APIC_ERROR);
        apic->write(apic, APIC_TPR, 0);
}


static void
apic_disable(struct apic_state *apic)
{
        /* Software disabling the APIC automatically masks all LVT entries */
        apic->write(apic, APIC_SPURIOUS, 0);
}


static void
apic_eoi(struct apic_state *apic)
{
        apic->write(apic, APIC_EOI, 0);
}


static u64
apic_error_get(struct apic_state *apic)
{
        apic->write(apic, APIC_ESR, 0);
        return apic->read(apic, APIC_ESR);
}


static inline void
xapic_write(struct apic_state *apic, u32 offset, u64 data)
{
        writed(apic->xapic_base + offset, (u32) data);
}


static inline u32
xapic_read(struct apic_state *apic, u32 offset)
{
        return readd(apic->xapic_base + offset);
}


static void
xapic_init(void)
{
        struct apic_state *apic = apic_state();
        apic->x2apic = false;

        /* XAPIC is already mapped during early initialization */
        apic->xapic_base = phys_map(xapic_base_get());
        apic->read = xapic_read;
        apic->write = xapic_write;

        apic_init(apic);
}


static void
xapic_enable(void)
{
        struct apic_state *apic = apic_state();
        apic_enable(apic);
}


static void
xapic_disable(void)
{
        struct apic_state *apic = apic_state();
        apic_disable(apic);
}


static void
xapic_send_ipi(u32 dst, u8 vec, unsigned int type, unsigned int level, unsigned int trigger)
{
        struct apic_state *apic = &(cpu_get()->arch_cpu_data.apic);

        xapic_write(apic, APIC_ICR + 0x10, (dst & 0xff) << 24);
        xapic_write(apic, APIC_ICR, vec | (type << 8) | (level << 14) | (trigger << 15));
}


static void
xapic_eoi(void)
{
        struct apic_state *apic = &(cpu_get()->arch_cpu_data.apic);
        apic_eoi(apic);
}


static u32
xapic_error_get(void)
{
        struct apic_state *apic = &(cpu_get()->arch_cpu_data.apic);
        return apic_error_get(apic);
}


struct apic_ops xapic_ops = {
        .init = xapic_init,
        .enable = xapic_enable,
        .disable = xapic_disable,
        .send_ipi = xapic_send_ipi,
        .eoi = xapic_eoi,
        .error_get = xapic_error_get
};


static inline void
x2apic_write(struct apic_state *apic, u32 offset, u64 data)
{
        (void) apic;
        struct msr_regs regs = {
                .ecx = MSR_X2APIC + (offset >> 4),
                .eax = (u32) data,
                .edx = (u32) (data >> 32)
        };
        wrmsr(&regs);
}


static inline u32
x2apic_read(struct apic_state *apic, u32 offset)
{
        (void) apic;
        struct msr_regs regs = {
                .ecx = MSR_X2APIC + (offset >> 4)
        };
        rdmsr(&regs);
        return regs.eax;
}


static void
x2apic_init(void)
{
        struct apic_state *apic = &(cpu_get()->arch_cpu_data.apic);
        struct msr_regs regs = {
                .ecx = MSR_APIC_BASE
        };

        apic->x2apic = true;
        apic->read = x2apic_read;
        apic->write = x2apic_write;

        rdmsr(&regs);
        regs.eax |= (1 << 10);  /* x2APIC enable */
        wrmsr(&regs);

        apic_init(apic);
}


static void
x2apic_enable(void)
{
        struct apic_state *apic = &(cpu_get()->arch_cpu_data.apic);
        apic_enable(apic);
}


static void
x2apic_disable(void)
{
        struct apic_state *apic = &(cpu_get()->arch_cpu_data.apic);
        apic_disable(apic);
}


static void
x2apic_send_ipi(u32 dst, u8 vec, unsigned int type, unsigned int level, unsigned int trigger)
{
        struct apic_state *apic = &(cpu_get()->arch_cpu_data.apic);
        x2apic_write(apic, APIC_ICR,
                ((u64) dst << 32) | vec | (type << 8) | (level << 14) | (trigger << 15));
}


static void
x2apic_eoi(void)
{
        struct apic_state *apic = &(cpu_get()->arch_cpu_data.apic);
        apic_eoi(apic);
}


static u32
x2apic_error_get(void)
{
        struct apic_state *apic = &(cpu_get()->arch_cpu_data.apic);
        return apic_error_get(apic);
}


struct apic_ops x2apic_ops = {
        .init = x2apic_init,
        .enable = x2apic_enable,
        .disable = x2apic_disable,
        .send_ipi = x2apic_send_ipi,
        .eoi = x2apic_eoi,
        .error_get = x2apic_error_get
};


static void
configure_xapic(void)
{
        print("x86: using XAPIC for CPU %d\n\n", cpu_get_id());
        cpu_get()->arch_cpu_data.apic_ops = &xapic_ops;
}


static void
configure_x2apic(void)
{
        print("x86: using X2APIC for CPU %d\n", cpu_get_id());
        cpu_get()->arch_cpu_data.apic_ops = &x2apic_ops;
}


static bool
x2apic_enabled(void)
{
        struct msr_regs msr_regs = {
                .ecx = MSR_APIC_BASE
        };
        rdmsr(&msr_regs);
        return msr_regs.eax & (1 << 10);
}


static void
apic_read_sequential_registers(struct apic_state *apic, u32 regs[8], unsigned int offset)
{
        int i;
        for (i = 0; i < 8; i++) {
                regs[i] = apic->read(apic, offset + 0x10 * i);
        }
}


void
apic_error_handle(void)
{
        /*
         * I have a laptop which, after enabling interrupts on a CPU
         * for the first time, receives an APIC error because someone
         * is sending an interrupt with a vector 0-15.
         * TODO: look further on why this happens.
         */
        struct cpu *cpu = cpu_get();
        unsigned int cpu_id = cpu->id;
        u32 apic_id = cpu->hw_id;
        struct apic_state *apic = &cpu->arch_cpu_data.apic;
        u32 isr[8], tmr[8], irr[8];

        apic_read_sequential_registers(apic, isr, APIC_ISR);
        apic_read_sequential_registers(apic, tmr, APIC_TMR);
        apic_read_sequential_registers(apic, irr, APIC_IRR);

        apic->write(apic, APIC_ESR, 0);

        print("x86: APIC error on CPU %d (APIC ID %u), code %u\n"
              "     ISR: %08x-%08x-%08x-%08x-%08x-%08x-%08x-%08x\n"
              "     TMR: %08x-%08x-%08x-%08x-%08x-%08x-%08x-%08x\n"
              "     IRR: %08x-%08x-%08x-%08x-%08x-%08x-%08x-%08x\n",
                cpu_id, apic_id, apic->read(apic, APIC_ESR),
                isr[0], isr[1], isr[2], isr[3], isr[4], isr[5], isr[6], isr[7],
                tmr[0], tmr[1], tmr[2], tmr[3], tmr[4], tmr[5], tmr[6], tmr[7],
                irr[0], irr[1], irr[2], irr[3], irr[4], irr[5], irr[6], irr[7]);
        
        apic_eoi(apic);
}


void
apic_configure_ops(void)
{
        if (cpu_x2apic_available || x2apic_enabled()) {
                configure_x2apic();
        } else {
                configure_xapic();
        }
}


/*
 * Retrieve the APIC ID of the processor which is executing this function.
 * Meant to be used before the APIC is configured and the kernel GS base is set.
 */
u32
apic_get_self_id_early(void)
{
        struct msr_regs msr_regs;
        void *xapic_base;
        /* Avoid mapping the XAPIC memory region multiple times during SMP bringup */
        static bool xapic_base_mapped = false;
        static void *xapic_bsp_base;

        msr_regs.ecx = MSR_APIC_BASE;
        rdmsr(&msr_regs);

        if (!(msr_regs.eax & (1 << 11))) {
                panic("x86: APIC was expected to be enabled by firmware\n");
        }

        if (cpu_x2apic_available && msr_regs.eax & (1 << 10)) {
                /* Use x2APIC */
                msr_regs.ecx = MSR_X2APIC + (APIC_ID >> 4);
                rdmsr(&msr_regs);
                return msr_regs.eax;
        } else {
                /* Use XAPIC */
                xapic_base = (void *) xapic_base_get();
                if (!xapic_base_mapped) {
                        kernel_address_space_map_io(
                                (vaddr_t) phys_map(xapic_base),
                                (vaddr_t) phys_map(xapic_base) + PAGE_SIZE,
                                (paddr_t) xapic_base,
                                (paddr_t) (xapic_base + PAGE_SIZE),
                                AS_REGION_READ | AS_REGION_WRITE);
                        xapic_base_mapped = true;
                        xapic_bsp_base = xapic_base;
                } else {
                        if (xapic_base != xapic_bsp_base) {
                                panic("x86: BSP APIC address is %llx, our APIC address is %llx\n",
                                      xapic_bsp_base, xapic_base);
                        }
                }
                return (readd(phys_map(xapic_base) + APIC_ID) >> 24) & 0xff;
        }
}


static u64 apic_timer_divisors[] = {
        2, 4, 8, 16, 32, 64, 128, 1
};


static int
apic_timer_configure(struct timer *timer, unsigned int mode)
{
        (void) timer;
        struct apic_state *apic = &(cpu_get()->arch_cpu_data.apic);
        unsigned int value;

        switch (mode) {
                case TIMER_ONE_SHOT:
                        value = 0x00;
                        break;
                case TIMER_PERIODIC:
                        value = 0x01;
                        break;
                case TIMER_DEADLINE:
                        value = 0x02;
                        break;
                default:
                        return -ERROR_INVALID_VALUE;
        }


        apic->write(apic, APIC_LVT_TIMER, (apic->read(apic, APIC_LVT_TIMER)
                    & ~(0x03 << 17)) | (value << 17));
        return 0;
}


static u64
apic_timer_count_get(struct timer *timer)
{
        (void) timer;
        struct apic_state *apic = &(cpu_get()->arch_cpu_data.apic);
        return apic->read(apic, APIC_TIMER_CURRENT_COUNT);
}


static int
apic_timer_count_set(struct timer *timer, u64 count)
{
        (void) timer;
        struct apic_state *apic = &(cpu_get()->arch_cpu_data.apic);
        apic->write(apic, APIC_TIMER_INITIAL_COUNT, count);
        return 0;
}


static int
apic_timer_freq_set(struct timer *timer, unsigned int divisor)
{
        (void) timer;
        struct apic_state *apic = &(cpu_get()->arch_cpu_data.apic);
        size_t val;

        for (val = 0; val < array_size(apic_timer_divisors); val++) {
                if (apic_timer_divisors[val] == divisor) {
                        break;
                }
        }

        if (val >= array_size(apic_timer_divisors)) {
                return -ERROR_INVALID_VALUE;
        }

        apic->write(apic, APIC_TIMER_DIVIDE, ((val & 0x04) << 1) | (val & 0x03));
        return 0;
}


int 
apic_timer_irq_configure(struct timer *timer, int cpu, unsigned int type, unsigned int vec)
{
        (void) timer;
        (void) cpu;
        (void) type;
        struct apic_state *apic = &(cpu_get()->arch_cpu_data.apic);
        apic->write(apic, APIC_LVT_TIMER,
                (apic->read(apic, APIC_LVT_TIMER) & ~0xff) | vec);
        return 0;
}


static int
apic_timer_irq_enable(struct timer *timer)
{       
        (void) timer;
        struct apic_state *apic = &(cpu_get()->arch_cpu_data.apic);
        apic->write(apic, APIC_LVT_TIMER,
                (apic->read(apic, APIC_LVT_TIMER) & ~APIC_LVT_MASK));
        return 0;    
}


static int
apic_timer_irq_disable(struct timer *timer)
{        
        (void) timer;
        struct apic_state *apic = &(cpu_get()->arch_cpu_data.apic);
        apic->write(apic, APIC_LVT_TIMER,
                (apic->read(apic, APIC_LVT_TIMER) | APIC_LVT_MASK));
        return 0;    
}


static struct timer_ops apic_timer_ops = {
        .configure = apic_timer_configure,
        .count_get = apic_timer_count_get,
        .count_set = apic_timer_count_set,
        .freq_set = apic_timer_freq_set,
        .irq_configure = apic_timer_irq_configure,
        .irq_enable = apic_timer_irq_enable,
        .irq_disable = apic_timer_irq_disable
};


static struct timer apic_timer_template = {
        .name = "APIC Timer",
        .ops = &apic_timer_ops,
        /* TIMER_DEADLINE might be set at runtime */
        .features = TIMER_ONE_SHOT | TIMER_PERIODIC | TIMER_IRQ | TIMER_IRQ_OTHER
                    | TIMER_COUNTER_DECREASES | TIMER_CPU,
        .max_count = 0xffffffff,
        /* max_freq set at runtime */
        .nr_divisors = array_size(apic_timer_divisors),
        .divisors = apic_timer_divisors
};


int
apic_timer_register(void)
{
        struct timer *apic_timer = malloc(sizeof(struct timer), PAGES_ALLOC_KERNEL_ZERO);
        u64 tsc_start, tsc_end, tsc_freq = cpu_get_arch_data()->tsc_freq, ms = 10,
            apic_count_start, apic_count_end, apic_freq;

        if (!apic_timer) {
                print("x86: could not register APIC timer for CPU %d (Out of memory)\n",
                      cpu_get_id());
                return -ERROR_OUT_OF_MEMORY;
        }

        memcpy(apic_timer, &apic_timer_template, sizeof(struct timer));

        timer_irq_disable(apic_timer);
        timer_configure(apic_timer, TIMER_ONE_SHOT);
        timer_freq_set(apic_timer, 1);
        timer_count_set(apic_timer, apic_timer->max_count);

        apic_count_start = apic_timer->max_count;
        tsc_start = rdtsc();
        while ((tsc_end = rdtsc(), tsc_end - tsc_start < tsc_freq * ms / 1000));
        apic_count_end = timer_count_get(apic_timer);

        apic_freq = (apic_count_start - apic_count_end) * 1000 / ms;

        print("x86: APIC timer frequency for CPU %d is %llu.%llu MHz\n",
               cpu_get_id(), apic_freq / 1000000, apic_freq % 1000000);

        apic_timer->max_freq = apic_freq;
        apic_timer->cpu = cpu_get_id();
        timer_register(apic_timer, false);

        /* Make rdtsc and friends available to any ring */
        cr4_clear(1 << 2);

        return 0;
}


static int
apic_irq_controller_eoi(struct irq_descriptor *)
{
        cpu_get()->arch_cpu_data.apic_ops->eoi();
        return 0;
}


static struct irq_controller_ops apic_irq_controller_ops = {
        .ack_irq = apic_irq_controller_eoi,
        .eoi_irq = apic_irq_controller_eoi
};


static struct irq_controller apic_irq_controller = {
        .name = "APIC",
        .ops = &apic_irq_controller_ops,
        .nr_irqs = 0
};

void
apic_irq_controller_register(void)
{
        irq_root_controller_set(&apic_irq_controller);
}


