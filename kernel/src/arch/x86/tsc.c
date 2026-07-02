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
#include <lib/print.h>
#include <time.h>
#include <panic.h>

#include "io.h"
#include "x86.h"


#define NMI_SC 0x61
#define TIM_OUT_STS (1 << 5)
#define TIM_CNT2_EN (1 << 0)


#define PIT_HZ 1193182
#define PIT_CHANNEL_2 0x42
#define PIT_COMMAND 0x43


/*
 * Calculate the frequency of the TSC using the PIT.
 */
u64
tsc_frequency_pit(void)
{
        u64 i, tsc_start, tsc_end, ms = 10, tsc_freq = 0, loops = 10;
        u16 ticks = PIT_HZ * ms / 1000;

        /*
         * I wish I could use the already existing PIT implementation, however,
         * I could not get the channel 0 counter to work reliably for calculating
         * the frequency, since it is wired to an IRQ and someone else might be
         * using the PIT timer. Therefore, use the channel 2 whose input and output
         * control is nicely wired to a register we can control.
         */

        for (i = 0; i < loops; i++) {
                /* Enable gate input (allow the counter to decrease) */
                outb(NMI_SC, inb(NMI_SC) | TIM_CNT2_EN);

                /* Channel 2, access low/high, mode 0 (interrupt on terminal count), 16 bit binary */
                outb(PIT_COMMAND, (0x02 << 6) | (0x03 << 4));
                outb(PIT_CHANNEL_2, ticks & 0xff);
                outb(PIT_CHANNEL_2, ticks >> 8);

                tsc_start = rdtsc();
                /* TODO: The bit below is never set to one, on a machine I have. Investigate why that happens. */
                while (!(inb(NMI_SC) & TIM_OUT_STS)) {}
                tsc_end = rdtsc();

                /* Disable gate input */
                outb(NMI_SC, inb(NMI_SC) & ~TIM_CNT2_EN);

                tsc_freq += (tsc_end - tsc_start) * 1000 / ms;
        }

        tsc_freq /= i;        

        print("x86: TSC frequency under PIT calibration: %llu.%llu MHz\n",
              tsc_freq / 1000000, tsc_freq % 1000000);

        return tsc_freq;
}


/*
 * Calculate the frequency of the TSC using the ACPI Power Management Timer.
 */
u64
tsc_frequency_acpi_pm_timer(void)
{
        extern struct timer acpi_pm_timer;
        u64 ms = 10, i, loops = 10, tsc_start, tsc_end, tsc_freq = 0, count_start;
        i64 ticks = acpi_pm_timer.max_freq * ms / 1000;

        for (i = 0; i < loops; i++) {
                tsc_start = rdtsc();
                count_start = timer_count_get(&acpi_pm_timer);
                while (timer_counter_delta(&acpi_pm_timer, count_start, timer_count_get(&acpi_pm_timer)) < ticks);
                tsc_end = rdtsc();

                tsc_freq += (tsc_end - tsc_start) * 1000 / ms;
        }

        tsc_freq /= i;

        print("x86: TSC frequency under ACPI PM Timer calibration: %llu.%llu MHz\n",
              tsc_freq / 1000000, tsc_freq % 1000000);

        return tsc_freq;
}


u64
tsc_frequency(void)
{
        if (acpi_pm_timer_available) {
                return tsc_frequency_acpi_pm_timer();
        } else if (pit_available) {
                return tsc_frequency_pit();
        }

        panic("x86: neither PIT or ACPI PM timer available for TSC frequency calibration");
}

