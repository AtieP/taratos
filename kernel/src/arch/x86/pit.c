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


#include <acpi/acpi.h>
#include <lib/defs.h>
#include <time.h>
#include <irq.h>
#include "io.h"


#define PIT_HZ 1193182


#define PIT_CHANNEL_0 0x40
#define PIT_COMMAND 0x43


extern void print(const char *,...);

static int
pit_configure(struct timer *timer, unsigned int mode)
{
        (void) timer;
        (void) mode;
        return 0;
}


static int
pit_count_set(struct timer *timer, u64 count)
{
        u8 command = 0x03 << 4;         /* Channel 0, Access low and high byte, 16 bit binary */
        if (timer->cur_mode == TIMER_ONE_SHOT) {
                command |= 0x01 << 1;   /* Mode 1, hardware re-triggerable one-shot */
        } else if (timer->cur_mode == TIMER_PERIODIC) {
                /* Periodic */
                command |= 0x02 << 1;   /* Mode 2, rate generator */
        } else {
                return -ERROR_INVALID_VALUE;
        }

        outb(PIT_COMMAND, command);
        outb(PIT_CHANNEL_0, count & 0xff);
        outb(PIT_CHANNEL_0, (count >> 8) & 0xff);
        return 0;
}


static u64
pit_count_get(struct timer *timer)
{
        (void) timer;
        u8 command = 0; /* Channel 0, latch read, 16 bit binary */
        u64 ret;

        outb(PIT_COMMAND, command);
        ret = inb(PIT_CHANNEL_0);
        ret = (ret << 8) | inb(PIT_CHANNEL_0);

        return ret;
}


static int
pit_irq_flags_get(struct timer *timer, unsigned int mode)
{
        (void) timer;

        switch (mode) {
                case TIMER_ONE_SHOT:
                        return IRQ_POLARITY_HIGH | IRQ_TRIGGER_LEVEL;
                case TIMER_PERIODIC:
                        return IRQ_POLARITY_LOW | IRQ_TRIGGER_EDGE;
                default:
                        return 0;
        }
}


static struct timer_ops pit_timer_ops = {
        .configure = pit_configure,
        .count_set = pit_count_set,
        .count_get = pit_count_get,
        .irq_flags_get = pit_irq_flags_get
};


bool pit_available = true;
struct timer pit_timer = {
        .ops = &pit_timer_ops,
        .name = "PIT",
        .features = TIMER_ONE_SHOT | TIMER_PERIODIC | TIMER_FIXED_FREQUENCY
                    | TIMER_IRQ | TIMER_NOT_CONFIGURES_IRQS | TIMER_COUNTER_DECREASES,
        .max_freq = PIT_HZ,
        .max_count = 65535,
        .private_data = nullptr,
};


static int
pit_timer_irq(void)
{
        return acpi_madt_irq_iso(0);
}


int
pit_register(void)
{
        pit_timer.irq = pit_timer_irq();
        timer_register(&pit_timer, false);
        pit_available = true;
        return 0;
}
