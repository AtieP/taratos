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


#include "defs.h"
#include "print.h"
#include "flanterm.h"
#include "string.h"
#include <stdarg.h>
#include "printf.h"
#include <cpu.h>
#include <lib/spinlock.h>

extern struct flanterm_context *ft_ctx;


spinlock_t printLock = SPINLOCK_INIT;
bool flanterm;

void
vprint(const char *msg, va_list v)
{
        char buf[300];
        int ret;

        ret = vsnprintf(buf, sizeof(buf), msg, v);

        if (ret > 0) {
                bool irqs;
                spinlock_irq(&printLock, &irqs);
                if (flanterm)
                        flanterm_write(ft_ctx, buf, min(sizeof(buf), (size_t) ret));
                for (size_t i = 0; i <(size_t) min((size_t)ret, sizeof(buf)); i++) {
                        asm volatile("out %0, %1" :: "a"(buf[i]), "d"((u16) 0xe9));
                        if (buf[i] == '\n') {
                                asm volatile("out %0, %1" :: "a"('\r'), "d"((u16) 0xe9));
                        }
                }
                spinunlock_irq(&printLock, &irqs);
        }
}


void
print(const char *msg, ...)
{
        va_list v;
        va_start(v, msg);
        vprint(msg, v);
        va_end(v);
}


void
_putchar(char ch)
{
        flanterm_write(ft_ctx, &ch, sizeof(char));
}