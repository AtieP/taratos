;
;     Copyright (C) 2026  Daniel Paziyski
;
;     This program is free software; you can redistribute it and/or modify
;     it under the terms of the GNU General Public License as published by
;     the Free Software Foundation; either version 2 of the License, or
;     (at your option) any later version.
;
;     This program is distributed in the hope that it will be useful,
;     but WITHOUT ANY WARRANTY; without even the implied warranty of
;     MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
;     GNU General Public License for more details.
;
;     You should have received a copy of the GNU General Public License along
;     with this program; if not, see <https://www.gnu.org/licenses/>.
;

bits 64


; Entry points


%macro SAVE_GPR 0
        push r15
        push r14
        push r13
        push r12
        push r11
        push r10
        push r9
        push r8
        push rbp
        push rdi
        push rsi
        push rdx
        push rcx
        push rbx
        push rax
%endmacro


%macro RESTORE_GPR 0
        pop rax
        pop rbx
        pop rcx
        pop rdx
        pop rsi
        pop rdi
        pop rbp
        pop r8
        pop r9
        pop r10
        pop r11
        pop r12
        pop r13
        pop r14
        pop r15
%endmacro

%macro INTERRUPT_HANDLER 1
global asm_%1:function
section .text
extern exception_%1
align 16
asm_%1:
        push qword 0
        SAVE_GPR
 
        mov rdi, rsp
        call exception_%1

        RESTORE_GPR
        add rsp, 8
        iretq
%endmacro


%macro EXCEPTION_HANDLER 1
global asm_%1:function
section .text
extern exception_%1
align 16
asm_%1:
        SAVE_GPR

        mov rdi, rsp
        call exception_%1

        RESTORE_GPR
        add rsp, 8
        iretq
%endmacro


%macro IRQ_HANDLER 1
section .text
extern arch_irq_handle
align 16
asm_irq_handle_%1:
        push qword %1
        SAVE_GPR

        mov rdi, rsp
        call arch_irq_handle

        RESTORE_GPR
        add rsp, 8
        iretq
%endmacro

; Edit this if x86.h is edited too
%define IRQ_VEC_START 0x20
%define IRQ_VEC_END 0xe0

; Generate IRQ handler stubs
%assign i IRQ_VEC_START
%rep (IRQ_VEC_END - IRQ_VEC_START)
IRQ_HANDLER i
%assign i (i + 1)
%endrep

; Generate array of pointers to IRQ handler stubs
global irq_vec_start:data, irq_vec_end:data
irq_vec_start:
%assign i IRQ_VEC_START
%rep (IRQ_VEC_END - IRQ_VEC_START)
dq asm_irq_handle_%[i]
%assign i (i + 1)
%endrep
irq_vec_end:


; Generic exceptions
INTERRUPT_HANDLER divide_by_zero
INTERRUPT_HANDLER debug
INTERRUPT_HANDLER nmi
INTERRUPT_HANDLER breakpoint
INTERRUPT_HANDLER overflow
INTERRUPT_HANDLER bound_range_exceeded
INTERRUPT_HANDLER undefined_opcode
INTERRUPT_HANDLER device_not_available
EXCEPTION_HANDLER double_fault
INTERRUPT_HANDLER coprocessor_segment_overrun
EXCEPTION_HANDLER invalid_tss
EXCEPTION_HANDLER segment_not_present
EXCEPTION_HANDLER stack_segment_fault
EXCEPTION_HANDLER general_protection_fault
EXCEPTION_HANDLER page_fault
INTERRUPT_HANDLER math_fault
EXCEPTION_HANDLER alignment_check
INTERRUPT_HANDLER machine_check
INTERRUPT_HANDLER simd_exception
EXCEPTION_HANDLER control_protection_exception
INTERRUPT_HANDLER ignore

INTERRUPT_HANDLER scheduler_tick
INTERRUPT_HANDLER panic_interrupt
INTERRUPT_HANDLER apic_error
INTERRUPT_HANDLER apic_spurious


; Intel specific exceptions
INTERRUPT_HANDLER intel_virtualization_exception

; AMD specific exceptions
INTERRUPT_HANDLER amd_hypervisor_injection_exception
INTERRUPT_HANDLER amd_vmm_communication_exception
INTERRUPT_HANDLER amd_security_exception


global tasks_switch_asm:function
tasks_switch_asm:
        ; RDI: task_new
        ; RSI: task_prev

        ; Save saved registers
        push rbx
        push rbp
        push r12
        push r13
        push r14
        push r15

        ; Switch stacks
        mov [rsi], rsp
        mov rsp, [rdi]

        ; Restore saved registers of next task
        pop r15
        pop r14
        pop r13
        pop r12
        pop rbp
        pop rbx

        ; RAX is now the previous task.
        mov rax, rsi

        ret

