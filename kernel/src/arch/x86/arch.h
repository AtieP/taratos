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
#include "apic.h"
#include "io.h"
#include "x86.h"


#define ARCH_USER_BASE               0x0000000000000000
/*
 * There's a funny problem with SYSCALLS in the last page, so do not make it
 * available to user code
 */
#define ARCH_USER_END                (0x0008000000000000 - 4096 - 1)


#define ARCH_KERNEL_BASE             0xffff800000000000
#define ARCH_KERNEL_END              0xffffffffffffffff


/*
 * Maximum 64 TiB of RAM is supported
 * TODO: if I get to someday implement memory sanitizers, maybe split the direct
 * map in two, and use the higher half as shadow?
 */
#define ARCH_HHDM_BASE               0xffff800000000000
#define ARCH_HHDM_END                (ARCH_HHDM_BASE + 0x400000000000 - 1)

/*
 * 16 TiB for virtual address space for I/O devices. Should be enough.
 */
#define ARCH_IO_MAPPINGS_BASE        (ARCH_HHDM_END + 1)
#define ARCH_IO_MAPPINGS_END         (ARCH_IO_MAPPINGS_BASE + 0x100000000000 - 1)

/*
 * And, last 32 TiB for kernel virtual memory contiguous allocations.
 */
#define ARCH_KVMEM_BASE              (ARCH_IO_MAPPINGS_END + 1)
#define ARCH_KVMEM_END               (ARCH_KVMEM_BASE + 0x200000000000 - 1)


/*
 * The last 2 GiB of virtual memory will be for the kernel code and data.
 * Compiling and linking the kernel for that memory area gives us optimal size
 * and performance, because the outputted code will rarely have to use absolute
 * memory addresses: it can use RIP (PC) relative addressing.
 */
#define KERNEL_IMAGE_BASE 0xffffffff80000000


#define HUGE_PAGE_SIZE    (1 * 1024 * 1024 * 1024)


#define PAGE_TABLE_SIZE_ORDER 0


struct arch_cpu_data {
        struct {
                u16 gdt_limit;
                u64 gdt_base;
        } __packed;
        void *gdt;
        void *tss;
        struct apic_ops *apic_ops;
        struct apic_state apic;
        u64 tsc_freq;
        union {
                struct {
                        paddr_t hsave_pa;
                        paddr_t host_vmcb_pa;
                        void *host_vmcb;
                } svm;
        };
};


static inline void
arch_cpu_relax(void)
{
        asm volatile("pause" ::: "memory");
}


static inline void
arch_cpu_halt(void)
{
        asm volatile("hlt" ::: "memory");
}


static inline void
arch_cpu_irqs_disable(void)
{
        asm volatile("cli" ::: "memory");
}


static inline void
arch_cpu_irqs_enable(void)
{
        asm volatile("sti" ::: "memory");
}


static inline void
arch_set_stack_and_jump(void *stack, void *target)
{
        asm volatile(
                "mov %0, %%rsp\n\t"
                "jmp *%1\n\t"
                :: "r"(stack), "r"(target)
        );
}


static inline struct cpu *
arch_cpu_get(void)
{
        struct cpu *cpu;
        /*
         * I am pretty sure this has to be volatile and memory clobbered if we
         * want this to not break if we get migrated
         */
        asm volatile("mov %%gs:0, %0" : "=r"(cpu) :: "memory");
        return cpu;
}


static inline struct task *
arch_cpu_get_current_task(void)
{
        struct task *task;
        /*
         * On the other hand, it is not necessary to use any kind of clobbers here,
         * because this operation should execute atomically, and multiple invocations
         * of this function will return the same pointer even if gs makes reference
         * to different CPU's per-cpu data.
         */
        asm("mov %%gs:8, %0" : "=r"(task));
        return task;
}


void arch_early_init(void);
void arch_init(void);

void arch_cpu_data_init(struct cpu *cpu);

                                  
#define IRQ_VEC_START 0x20
#define IRQ_VEC_END 0xe0                /* Not included */
#define IRQS_COUNT (IRQ_VEC_END - IRQ_VEC_START)


static inline bool
arch_cpu_irqs_enabled(void)
{
        u64 flags;
        asm volatile(
                "pushf\n\r"
                "pop %0"
                : "=r"(flags)
                :: "memory");
        return flags & (1 << 9);
}


struct arch_task_data {
        u64 rsp;
};


static inline void
arch_wmb(void)
{
        /*
         * In x86, stores are not reordered with other stores.
         * Therefore, just make sure the compiler doesn't mess up.
         */
        asm volatile("" ::: "memory");
}


static inline void
arch_rmb(void)
{
        /*
         * Loads are not reordered w.r.t. other loads: only make
         * sure the compiler does not mess up
         */
        asm volatile("" ::: "memory");
}



static inline void
arch_stall(unsigned long us)
{
        unsigned long i;
        for (i = 0; i < us; i++) {
                inb(0x80);
        }
}


static inline u32
arch_msi_address_low(u8 destination)
{
        return ((u32) 0xfee << 20) | ((u32) destination << 12);
}


static inline u32
arch_msi_address_high(u8 destination)
{
        (void) destination;
        return 0;
}


/* We're just gonna assume Edge, Fixed. */
static inline u16
arch_msi_data(u8 vector)
{
        return (u16) vector + IRQ_VEC_START;
}


static inline bool
arch_cmpxchg128(u128 *ptr, u128 expected, u128 desired)
{
        u64 expected_lo = (u64) expected, expected_hi = (u64) (expected >> 64);
        bool success;

        asm volatile("cmpxchg16b %[ptr]" 
                        : "+a"(expected_lo), "+d"(expected_hi), "=@ccz"(success), [ptr] "+m"(*ptr)
                        : "b"((u64) desired), "c"((u64) (desired >> 64))
                        : "memory", "cc");

        if (!success) {
                *ptr = ((u128) expected_hi << 64) | expected_lo;
        }

        return success;
}

