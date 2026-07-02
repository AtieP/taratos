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


#define MSR_APIC_BASE 0x1b
#define MSR_X2APIC 0x800

#define MSR_FS_BASE 0xc0000100
#define MSR_GS_BASE 0xc0000101
#define MSR_KERNEL_GS_BASE 0xc0000102

#define MSR_EFER 0xc0000080
#define MSR_PAT 0x277


struct msr_regs {
        u32 ecx, edx, eax;
};


static inline void
rdmsr(struct msr_regs *regs)
{
        asm volatile("rdmsr"
                : "=a"(regs->eax), "=d"(regs->edx)
                : "c"(regs->ecx)
                : "memory");
}


static inline void
wrmsr(struct msr_regs *regs)
{
        asm volatile("wrmsr"
                :: "a"(regs->eax), "d"(regs->edx), "c"(regs->ecx));
}
