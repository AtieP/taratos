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


#include <vm/vm.h>
#include <vm/vcpu.h>


struct x86_segment {
        u16 selector;
        u32 base;
        u64 limit;
        u8 access;
        u8 flags;
};

struct x86_vcpu_register_state {
        /* GPRs */
        u64 rax, rbx, rcx, rdx, rbp, rsp, rdi, rsi, r8, r9, r10, r11, r12,
            r13, r14, r15;
        /* Instruction pointer */
        u64 rip;
        /* Flags */
        u64 rflags;
        /* Control registers */
        u64 cr0, cr2, cr3, cr4, cr8;
        /* Debug registers */
        u64 dr0, dr1, dr2, dr3, dr6, dr7;
        /* Some other registers */
        u64 efer;
        u64 smbase;
        u64 xcr0;
        u64 apic;
        u64 pkru;
};


struct x86_vcpu {
        struct vcpu parent;
        struct x86_vcpu_register_state regs;
};


int x86_vcpu_vtype_register(void);
