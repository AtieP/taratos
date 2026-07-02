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


#include <arch.h>
#include <panic.h>
#include <lib/defs.h>
#include <lib/print.h>
#include <cpu.h>


__noreturn void
panic(const char *msg, ...)
{
        va_list v;
        va_start(v, msg);
        print("panic: ");
        vprint(msg, v);
        va_end(v);

        /* TODO: make a proper debug printing system */
        extern void backtrace();
        backtrace();

        cpu_panic_all();
}

