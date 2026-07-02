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
#include "msr.h"


struct cpuid_regs {
        u32 eax, ebx, ecx, edx;
};


static inline void
cpuid(struct cpuid_regs *regs)
{
        asm volatile("cpuid"
                : "+a"(regs->eax), "+c"(regs->ecx),
                  "=b"(regs->ebx), "=d"(regs->edx)
                :: "cc", "memory");
}


#define cr_fns(n)                               \
static inline void                              \
cr ## n ## _set(u64 flags)                      \
{                                               \
        asm volatile(                           \
                "mov %%cr" #n ", %%rax\n\t"     \
                "or %0, %%rax\n\t"              \
                "mov %%rax, %%cr" #n "\n\t"     \
                :: "r"(flags)                   \
                : "memory", "rax"               \
        );                                      \
}                                               \
static inline void                              \
cr ## n ## _clear(u64 flags)                    \
{                                               \
        asm volatile(                           \
                "mov %%cr" #n ", %%rax\n\t"     \
                "and %0, %%rax\n\t"             \
                "mov %%rax, %%cr" #n "\n\t"     \
                :: "r"(~flags)                  \
                : "memory", "cc", "rax"         \
        );                                      \
}                                               \
static inline bool                              \
cr ## n ## _test(u64 flags)                     \
{                                               \
        bool ret;                               \
        asm volatile(                           \
                "mov %%cr" #n ", %%rax\n\t"     \
                "test %1, %%rax\n\t"            \
                : "=@ccz"(ret)                  \
                : "r"(flags)                    \
                : "memory", "cc", "rax"         \
        );                                      \
        return ret;                             \
}                                               \
static inline u64                               \
cr ## n ## _read(void)                          \
{                                               \
        u64 ret;                                \
        asm volatile(                           \
                "mov %%cr" #n ", %0\n\t"        \
                : "=r"(ret)                     \
                :: "memory"                     \
        );                                      \
        return ret;                             \
}                                               \
static inline void                              \
cr ## n ## _write(u64 val)                      \
{                                               \
        asm volatile(                           \
                "mov %0, %%cr" #n "\n\t"        \
                :: "r"(val)                     \
                : "memory"                      \
        );                                      \
}

cr_fns(0)
cr_fns(2)
cr_fns(3)
cr_fns(4)
cr_fns(8)

#undef cr_fns

#define CR0_PE (1U << 0)
#define CR0_MP (1U << 1)
#define CR0_EM (1U << 2)
#define CR0_TS (1U << 3)
#define CR0_ET (1U << 4)
#define CR0_NE (1U << 5)
#define CR0_WP (1U << 16)
#define CR0_AM (1U << 18)
#define CR0_NW (1U << 29)
#define CR0_CD (1U << 30)
#define CR0_PG (1U << 31)

#define CR4_VME (1U << 0)
#define CR4_PVI (1U << 1)
#define CR4_TSD (1U << 2)
#define CR4_DE  (1U << 3)
#define CR4_PSE (1U << 4)
#define CR4_PAE (1U << 5)
#define CR4_MCE (1U << 6)
#define CR4_PGE (1U << 7)
#define CR4_PCE (1U << 8)
#define CR4_OSFXSR (1U << 9)
#define CR4_OSXMMEXCPT (1U << 10)
#define CR4_UMIP (1U << 11)
#define CR4_LA57 (1U << 12)
#define CR4_FSGSBASE (1U << 16)
#define CR4_PCIDE (1U << 17)
#define CR4_OSXSAVE (1U << 18)
#define CR4_SMEP (1U << 20)
#define CR4_SMAP (1U << 21)
#define CR4_PKE (1U << 22)
#define CR4_CET (1U << 23)


#define XSAVE_FEAT_X87 (1U << 0)
#define XSAVE_FEAT_SSE (1U << 1)
#define XSAVE_FEAT_AVX (1U << 2)
#define XSAVE_FEAT_AVX512_OPMASK (1U << 5)
#define XSAVE_FEAT_AVX512_ZMM_HI256 (1U << 6)
#define XSAVE_FEAT_AVX512_HI16_ZMM (1U << 7)


#define EFER_SCE (1U << 0)
#define EFER_LME (1U << 8)
#define EFER_LMA (1U << 9)
#define EFER_NXE (1U << 10)
#define EFER_SVME (1U << 12)
#define EFER_LMSLE (1U << 13)
#define EFER_FFXSR (1U << 14)
#define EFER_TCE (1U << 15)
#define EFER_MCOMMIT (1U << 17)
#define EFER_INTWB (1U << 18)
#define EFER_UAIE (1U << 20)
#define EFER_AIBRSE (1U << 21)


#define RFLAGS_CF (1U << 0)
#define RFLAGS_MB1 (1U << 1)
#define RFLAGS_PF (1U << 2)
#define RFLAGS_AF (1U << 4)
#define RFLAGS_ZF (1U << 6)
#define RFLAGS_SF (1U << 7)
#define RFLAGS_TF (1U << 8)
#define RFLAGS_IF (1U << 9)
#define RFLAGS_DF (1U << 10)
#define RFLAGS_OF (1U << 11)
#define RFLAGS_IOPL_SHIFT 12
#define RFLAGS_NT (1U << 14)
#define RFLAGS_RF (1U << 16)
#define RFLAGS_VM (1U << 17)
#define RFLAGS_AC (1U << 18)
#define RFLAGS_VIF (1U << 19)
#define RFLAGS_VIP (1U << 20)
#define RFLAGS_ID (1U << 21)



static inline void
kernel_gs_base_write(u64 kernel_gs_base)
{
        struct msr_regs regs = {
                .ecx = MSR_KERNEL_GS_BASE,
                .eax = (u32) kernel_gs_base,
                .edx = (u32) (kernel_gs_base >> 32)
        };
        wrmsr(&regs);
}


static inline void
gs_base_write(u64 gs_base)
{
        struct msr_regs regs = {
                .ecx = MSR_GS_BASE,
                .eax = (u32) gs_base,
                .edx = (u32) (gs_base >> 32)
        };
        wrmsr(&regs);
}


static inline void
fs_base_write(u64 fs_base)
{
        struct msr_regs regs = {
                .ecx = MSR_FS_BASE,
                .eax = (u32) fs_base,
                .edx = (u32) (fs_base >> 32)
        };
        wrmsr(&regs);
}


static inline u64
rdtsc(void)
{
        u64 edx, eax;
        asm volatile("rdtsc" : "=d"(edx), "=a"(eax) :: "memory");
        return (edx << 32) | (eax & 0xffffffff);
}


struct cpu;

void gdt_init(struct cpu *cpu);
void idt_init(void);

void gdt_load(struct cpu *cpu);
void idt_load(void);
void idt_interrupt_gate_set(u8 vec, u64 fn, u8 dpl, u8 ist);
void idt_trap_gate_set(u8 vec, u64 fn, u8 dpl, u8 ist);

#define KERNEL_CS 0x08
#define KERNEL_DS 0x10
#define USER_CS (0x18 | 3)
#define USER_DS (0x20 | 3)

struct int_frame {
        u64 rax, rbx, rcx, rdx, rsi, rdi, rbp, r8, r9, r10, r11, r12, r13,
            r14, r15;
        union {
                u64 vector;
                u64 error_code;
        };
        u64 rip, cs, rflags, rsp, ss;
};


/* Edit this if entry.asm is edited too */

#define INT_SCHEDULER_TICK 0xe0
#define INT_PANIC 0xe1

#define INT_APIC_ERROR 0xfe
#define INT_SPURIOUS 0xff

void pic_mask_irqs(void);
void ioapics_init(void);

extern bool pit_available;
extern struct timer pit_timer;

int pit_register(void);
u64 tsc_frequency(void);

void sse_setup(void);

void xsave_setup(void);
void xcr0_features_set(void);


struct xcr_regs {
        u32 eax;
        u32 edx;
        u32 ecx;
};


static inline void
xgetbv(struct xcr_regs *regs)
{
        asm volatile("xgetbv" : "=a"(regs->eax), "=d"(regs->edx) : "c"(regs->ecx) : "memory");
}


static inline void
xsetbv(struct xcr_regs *regs)
{
        asm volatile("xsetbv" :: "a"(regs->eax), "d"(regs->edx), "c"(regs->ecx) : "memory");
}

