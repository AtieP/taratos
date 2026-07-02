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
#include "features.h"


#define APIC_INT_TYPE_FIXED 0x00
#define APIC_INT_TYPE_NMI 0x04
#define APIC_INT_TYPE_INIT 0x05
#define APIC_INT_TYPE_STARTUP 0x06

#define APIC_INT_LEVEL_HIGH 1
#define APIC_INT_LEVEL_LOW 0

#define APIC_INT_TRIGGER_EDGE 0
#define APIC_INT_TRIGGER_LEVEL 1


struct apic_ops {
        void (*init)(void);
        void (*enable)(void);
        void (*disable)(void);
        void (*send_ipi)(u32 dst, u8 vec, unsigned int type, unsigned int level, unsigned int trigger);
        void (*eoi)(void);
        u32 (*error_get)(void);
};


extern struct apic_ops xapic_ops;
extern struct apic_ops x2apic_ops;


u32 apic_get_maxaddr(void);

static inline u64
xapic_base_get(void)
{
        struct msr_regs regs;
        u64 base;

        regs.ecx = MSR_APIC_BASE;
        rdmsr(&regs);

        base = regs.eax & ~0xfff;
        base |= ((u64) regs.edx & ((1ULL << (cpu_max_phys_addr_size - 32)) - 1)) << 32;

        return base;
}

u32 apic_get_self_id_early(void);
void apic_configure_ops(void);

struct apic_state {
        bool x2apic;
        void *xapic_base;

        unsigned int lvt_count;

        bool lint0_nmi : 1;
        bool lint0_level : 1;
        bool lint0_low : 1;

        bool lint1_nmi : 1;
        bool lint1_level : 1;
        bool lint1_low : 1;

        bool timer_enabled : 1;
        u64 apic_timer_freq;

        u32 (*read)(struct apic_state *apic, u32 offset);
        void (*write)(struct apic_state *apic, u32 offset, u64 data);
};

struct timer;
extern struct timer apic_timer;

void apic_error_handle(void);

int apic_timer_register(void);
void apic_irq_controller_register(void);

