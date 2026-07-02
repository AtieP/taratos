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


#include "arch.h"
#include "apic.h"
#include "x86.h"
#include <irq.h>
#include <lib/print.h>


void
arch_irq_handle(struct int_frame *int_frame)
{
        irq_handle(int_frame->vector - IRQ_VEC_START);
}


void
arch_irq_init(void)
{
        pic_mask_irqs();
        apic_irq_controller_register();
        ioapics_init();
}

