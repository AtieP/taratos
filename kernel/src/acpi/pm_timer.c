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
#include <lib/print.h>
#include <time.h>
#include <io.h>


#define PM_TIMER_FREQ 3579545


struct pm_timer {
        u16 port;
        u32 mask;
};


static int
pm_timer_configure(struct timer *timer, unsigned int mode)
{
        (void) timer;
        (void) mode;
        return 0;
}


static u64
pm_timer_count_get(struct timer *timer)
{
        struct pm_timer *pm_timer = timer->private_data;
        return ind(pm_timer->port) & pm_timer->mask;
}


static struct timer_ops acpi_pm_timer_ops = {
        .configure = pm_timer_configure,
        .count_get = pm_timer_count_get
};


static struct pm_timer static_pm_data;


bool acpi_pm_timer_available = false;
struct timer acpi_pm_timer = {
        /*
         * Yes, the PM timer has an IRQ (the SCI), however, it has interactions
         * with the ACPI subsystem, and we use this timer only to calibrate stuff.
         */
        .features = TIMER_PERIODIC | TIMER_FIXED_FREQUENCY | TIMER_FIXED_COUNT
                    | TIMER_COUNTER_INCREASES,
        .name = "ACPI PM Timer",
        .ops = &acpi_pm_timer_ops,
        .max_freq = PM_TIMER_FREQ,
        .private_data = (void *) &static_pm_data
};


int
acpi_pm_timer_register(void)
{
        struct acpi_fadt *fadt = acpi_table_get(ACPI_FADT_SIGNATURE);
        struct acpi_gas *pm_gas;
        struct pm_timer *pm_data = &static_pm_data;

        if (!fadt) {
                print("acpi: could not configure PM timer (no FADT?)\n");
                return -ERROR_INVALID_VALUE;
        }

        if (fadt->hdr.length >= offsetof(struct acpi_fadt, x_pm_tmr_blk) + sizeof(fadt->x_pm_tmr_blk)
             && (pm_gas = &fadt->x_pm_tmr_blk, pm_gas->address_space_id == ACPI_AS_ID_SYS_IO
                && pm_gas->access_size == 4)) {
                pm_data->port = pm_gas->address;
        } else if (fadt->pm_tmr_blk != 0 && fadt->pm_tmr_len == 4) {
                pm_data->port = fadt->pm_tmr_blk;
        } else {
                print("acpi: no PM timer (or, PM timer is not in IO space)\n");
                return 0;
        }

        pm_data->mask = fadt->flags & ACPI_TMR_VAL_EXT ? 0xffffffff : 0x00ffffff;
        acpi_pm_timer.max_count = pm_data->mask;
        print("acpi: detected %s PM timer at IO port %hx\n",
                (pm_data->mask & 0xff000000) ? "32-bit" : "24-bit", pm_data->port);
        timer_register(&acpi_pm_timer, false);

        acpi_pm_timer_available = true;

        return 0;
}
