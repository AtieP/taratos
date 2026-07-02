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

section .text
global vcpu_svm_exec_asm
; vcpu_svm_exec_asm - starts execution in the VCPU
; Arguments: RDI:
;
;       paddr_t                 *vmcb_ptr               [rdi + 0]
;       paddr_t                 *host_vmcb_ptr          [rdi + 8]
;       x86_vcpu_register_state *regs_ptr               [rdi + 16]
; Returns: nothing
vcpu_svm_exec_asm:
        push rbp
        mov rbp, rsp

        ; Save caller registers
        push rbx
        push r12
        push r13
        push r14
        push r15

        ; Load vmcb_ptr
        mov rax, [rdi + 0]

        ; Load from the VMCB some state, including:
        ; FS, GS, TR, LDTR (and all hidden state)
        ; KernelGsBase, STAR, LSTAR, CSTAR, SFMASK, SYSENTER_CS, SYSENTER_ESP, SYSENTER_EIP
        vmload                  ; implicit [rax]

        ; Load host_vmcb_ptr
        mov rbx, [rdi + 8]

        ; Save host VMCB
        push rbx

        ; Save guest VMCB
        push rax

        ; Load regs_ptr, which contain the guest registers (except for RAX and RSP)
        mov rdi, [rdi + 16]

        ; Save regs_ptr
        push rdi

        mov rbx, [rdi + 8 * 1]
        mov rcx, [rdi + 8 * 2]
        mov rdx, [rdi + 8 * 3]
        mov rbp, [rdi + 8 * 4]
        mov rsi, [rdi + 8 * 7]
        mov r8,  [rdi + 8 * 8]
        mov r9,  [rdi + 8 * 9]
        mov r10, [rdi + 8 * 10]
        mov r11, [rdi + 8 * 11]
        mov r12, [rdi + 8 * 12]
        mov r13, [rdi + 8 * 13]
        mov r14, [rdi + 8 * 14]
        mov r15, [rdi + 8 * 15]
        mov rdi, [rdi + 8 * 6]

        ; This will save the host ES, CS, SS, DS selectors, GDTR, IDTR, EFER,
        ; CR0, CR3, CR4, RFLAGS, RIP, RSP and RAX in the HSAVE area.
        ; Then, it will load from the VMCB the intercept vector, TSC offset,
        ; interrupt control, EVENTINJ field, ASID, nCR3, full ES, CS, SS, DS, GDTR,
        ; IDTR, EFER, CR0, CR3, CR4, CR2, gPAT, RFLAGS, RIP, RSP, RAX, DR7, DR6, CPL,
        ; and interrupt shadow. There is also some more stuff which will be saved
        ; if Last Branch Records virtualization is set, but we don't do that.
        ; When this instruction returns, the previously mentioned guest state will
        ; be saved, the host state will be loaded, and some other stuff will be set
        ; in the VMCB.
        ; Check out the APM for more details.
        vmrun                   ; implicit [rax]

        ; At this point, GIF = 0. So, nothing can interrupt us, not even NMIs,
        ; SMIs, and INIT and STARTUP IPIs.

        ; Load regs_ptr
        pop rax

        ; Save guest registers
        mov [rax + 8 * 1],  rbx
        mov [rax + 8 * 2],  rcx
        mov [rax + 8 * 3],  rdx
        mov [rax + 8 * 4],  rbp
        mov [rax + 8 * 6],  rdi
        mov [rax + 8 * 7],  rsi
        mov [rax + 8 * 8],  r8
        mov [rax + 8 * 9],  r9
        mov [rax + 8 * 10], r10
        mov [rax + 8 * 11], r11
        mov [rax + 8 * 12], r12
        mov [rax + 8 * 13], r13
        mov [rax + 8 * 14], r14
        mov [rax + 8 * 15], r15

        ; Guest VMCB
        pop rax
        vmsave

        ; Host VMCB
        pop rax
        vmload

        ; Restore caller registers
        pop r15
        pop r14
        pop r13
        pop r12
        pop rbx
        pop rbp

        ret

