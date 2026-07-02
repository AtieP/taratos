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


#include <lib/print.h>
#include <panic.h>
#include <cpu.h>
#include "x86.h"
#include <arch.h>
#include <mm/mm.h>


#define EXCEPTION(name) \
void exception_##name (struct int_frame __unused *frame)


void
backtrace(void)
{
        void **frame_ptr = (void **) __builtin_frame_address(0),
             **next_frame, *return_addr;

        print("-- Backtrace --\n");

        while (frame_ptr) {
                return_addr = frame_ptr[1];             /* Get RIP */
                print("- %p\n", return_addr);
                next_frame = (void **) *frame_ptr;      /* Get RBP */

                if (next_frame <= frame_ptr) {
                        break;
                }

                frame_ptr = next_frame;
        }
}


EXCEPTION(divide_by_zero) {
        panic("div by 0 at %p\n", frame->rip);
}


EXCEPTION(debug) {
        panic("debug at %p\n", frame->rip);
}


EXCEPTION(nmi) {
        print("nmi at %p\n", frame->rip);
}


EXCEPTION(breakpoint) {
        panic("breakpoint at %p\n", frame->rip);
}


EXCEPTION(overflow) {
        panic("overflow at %p\n", frame->rip);
}


EXCEPTION(bound_range_exceeded) {
        panic("bound range exceeded at %p\n", frame->rip);
}


EXCEPTION(undefined_opcode) {
        panic("undefined opcode at %p\n", frame->rip);
}


EXCEPTION(device_not_available) {

}


EXCEPTION(double_fault) {
        panic("double fault at %p\n", frame->rip);
}


EXCEPTION(coprocessor_segment_overrun) {

}


EXCEPTION(invalid_tss) {

}


EXCEPTION(segment_not_present) {

}


EXCEPTION(stack_segment_fault) {

}


EXCEPTION(general_protection_fault) {
        panic("gpf at %p\n", frame->rip);

}


EXCEPTION(page_fault) {

        struct address_space_fault fault;
        u64 err = frame->error_code;

        if (err & (1 << 3)) {
                panic("x86: a reserved bit has been set in the translation of virtual "
                      "address %p\n", cr2_read());
        }

        fault.fault_addr = cr2_read();
        fault.fault_pc = frame->rip;
        fault.present = err & 1;
        fault.read = !(err & (1 << 1));
        fault.write = err & (1 << 1);
        fault.user = err & (1 << 2);
        fault.exec = err & (1 << 4);

        address_space_current_handle_fault(&fault);
}


EXCEPTION(math_fault) {

}


EXCEPTION(alignment_check) {

}


EXCEPTION(machine_check) {
        panic("machine check exception at %p\n", frame->rip);
}


EXCEPTION(simd_exception) {

}


EXCEPTION(control_protection_exception) {

}


EXCEPTION(intel_virtualization_exception) {

}


EXCEPTION(amd_hypervisor_injection_exception) {

}


EXCEPTION(amd_vmm_communication_exception) {

}


EXCEPTION(amd_security_exception) {

}


EXCEPTION(scheduler_tick) {
        cpu_get()->arch_cpu_data.apic_ops->eoi();
        timer_cpu_tick();
}


EXCEPTION(panic_interrupt) {
        cpu_play_dead();
}


EXCEPTION(ignore) {
        print("unknown\n");
}


EXCEPTION(apic_error) {
        apic_error_handle();
}


EXCEPTION(apic_spurious) {
}

