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


#include "x86.h"
#include "features.h"
#include "arch.h"
#include <irq.h>

struct idt_desc {
        u16 offset_low;
        u16 cs;
        struct {
                u16 ist : 3;
                u16 null1 : 5;
                u16 type : 4;
                u16 null2 : 1;
                u16 dpl : 2;
                u16 present : 1;
        } __packed;
        u16 offset_mid;
        u32 offset_hi;
        u32 reserved;
} __packed;


static struct idt_desc idt_table[256];


struct {
        u16 limit;
        u64 base;
} __packed idt_reg = {
        .limit = sizeof(idt_table) - 1,
        .base = (u64) idt_table
};


void
idt_interrupt_set(u8 vec, u64 fn, u8 dpl, u8 ist, u8 type)
{
        struct idt_desc *desc = &idt_table[vec];
        desc->offset_low = (u16) fn;
        desc->cs = KERNEL_CS;
        desc->ist = ist;
        desc->null1 = 0;
        desc->type = type;
        desc->null2 = 0;
        desc->dpl = dpl;
        desc->present = 1;
        desc->offset_mid = (u16) (fn >> 16);
        desc->offset_hi = (u32) (fn >> 32);
}


void
idt_interrupt_gate_set(u8 vec, u64 fn, u8 dpl, u8 ist)
{
        idt_interrupt_set(vec, fn, dpl, ist, 0x0e);
}

void
idt_trap_gate_set(u8 vec, u64 fn, u8 dpl, u8 ist)
{
        idt_interrupt_set(vec, fn, dpl, ist, 0x0f);
}


void
idt_load(void)
{
        asm volatile("lidt (%0)" :: "r"(&idt_reg) : "memory");
}


#define exc_ref(name) ((u64) asm_##name )
#define ext_exc_decl(name)   \
extern void asm_##name () \


ext_exc_decl(divide_by_zero);
ext_exc_decl(debug);
ext_exc_decl(nmi);
ext_exc_decl(breakpoint);
ext_exc_decl(overflow);
ext_exc_decl(bound_range_exceeded);
ext_exc_decl(undefined_opcode);
ext_exc_decl(device_not_available);
ext_exc_decl(double_fault);
ext_exc_decl(coprocessor_segment_overrun);
ext_exc_decl(invalid_tss);
ext_exc_decl(segment_not_present);
ext_exc_decl(stack_segment_fault);
ext_exc_decl(general_protection_fault);
ext_exc_decl(page_fault);
ext_exc_decl(math_fault);
ext_exc_decl(alignment_check);
ext_exc_decl(machine_check);
ext_exc_decl(simd_exception);
ext_exc_decl(control_protection_exception);

ext_exc_decl(intel_virtualization_exception);

ext_exc_decl(amd_hypervisor_injection_exception);
ext_exc_decl(amd_vmm_communication_exception);
ext_exc_decl(amd_security_exception);

ext_exc_decl(ignore);
ext_exc_decl(scheduler_tick);
ext_exc_decl(panic_interrupt);
ext_exc_decl(apic_error);
ext_exc_decl(apic_spurious);

extern u64 irq_vec_start[];

void
idt_init(void)
{
        unsigned int i;

        for (i = 0; i < 256; i++) {
                idt_interrupt_gate_set(i, exc_ref(ignore), 0, 0);
        }

        for (i = IRQ_VEC_START; i < IRQ_VEC_END; i++) {
                idt_interrupt_gate_set(i, irq_vec_start[i - IRQ_VEC_START], 0, 0);
        }

        idt_trap_gate_set(0, exc_ref(divide_by_zero), 0, 0);
        idt_interrupt_gate_set(1, exc_ref(debug), 0, 4);
        idt_interrupt_gate_set(2, exc_ref(nmi), 0, 1);
        idt_interrupt_gate_set(3, exc_ref(breakpoint), 0, 4);
        idt_trap_gate_set(4, exc_ref(overflow), 0, 0);
        idt_trap_gate_set(5, exc_ref(bound_range_exceeded), 0, 0);
        idt_trap_gate_set(6, exc_ref(undefined_opcode), 0, 0);
        idt_trap_gate_set(7, exc_ref(device_not_available), 0, 0);
        idt_interrupt_gate_set(8, exc_ref(double_fault), 0, 2);
        idt_trap_gate_set(9, exc_ref(coprocessor_segment_overrun), 0, 0);
        idt_interrupt_gate_set(10, exc_ref(invalid_tss), 0, 0);
        idt_interrupt_gate_set(11, exc_ref(segment_not_present), 0, 0);
        idt_interrupt_gate_set(12, exc_ref(stack_segment_fault), 0, 0);
        idt_trap_gate_set(13, exc_ref(general_protection_fault), 0, 0);
        idt_trap_gate_set(14, exc_ref(page_fault), 0, 0);
        idt_trap_gate_set(16, exc_ref(math_fault), 0, 0);
        idt_trap_gate_set(17, exc_ref(alignment_check), 0, 0);
        idt_interrupt_gate_set(18, exc_ref(machine_check), 0, 3);
        idt_trap_gate_set(19, exc_ref(simd_exception), 0, 0);
        idt_interrupt_gate_set(21, exc_ref(control_protection_exception), 0, 0);

        idt_interrupt_gate_set(INT_SCHEDULER_TICK, exc_ref(scheduler_tick), 0, 0);
        idt_interrupt_gate_set(INT_PANIC, exc_ref(panic_interrupt), 0, 0);
        idt_interrupt_gate_set(INT_APIC_ERROR, exc_ref(apic_error), 0, 0);
        idt_interrupt_gate_set(INT_SPURIOUS, exc_ref(apic_spurious), 0, 0);

        if (cpu_vendor == CPU_VENDOR_INTEL) {
                idt_interrupt_gate_set(20, exc_ref(intel_virtualization_exception), 0, 0);
        }

        if (cpu_vendor == CPU_VENDOR_AMD) {
                idt_interrupt_gate_set(28, exc_ref(amd_hypervisor_injection_exception), 0, 0);
                idt_interrupt_gate_set(29, exc_ref(amd_vmm_communication_exception), 0, 0);
                idt_interrupt_gate_set(30, exc_ref(amd_security_exception), 0, 0);
        }
}
