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


#include <task/task.h>
#include "x86.h"


void
sse_setup(void)
{
        extern void print(const char *);
        cr4_set(CR4_OSFXSR | CR4_OSXMMEXCPT); 
        cr0_clear(CR0_EM | CR0_TS);
        cr0_set(CR0_MP | CR0_NE);
}


void
xsave_setup(void)
{
        cr4_set(CR4_OSXSAVE);
}


void
xcr0_features_set(void)
{
        struct xcr_regs regs = { .ecx = 0 };

        regs.eax = (u32) xcr0_features;
        regs.edx = (u32) (xcr0_features >> 32);

        xsetbv(&regs);
}

