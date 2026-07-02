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


#include <cpu.h>
#include <acpi/acpi.h>
#include <lib/print.h>
#include <panic.h>
#include <uacpi/event.h>
#include <uacpi/uacpi.h>
#include <uacpi/utilities.h>
#include <drivers/bus.h>
#include <lib/semaphore.h>


static struct bus_ops acpi_bus_ops;


void
acpi_init(void)
{
        uacpi_status ret;

        print("acpi: initializing ACPI mode and namespace\n");

        acpi_work_init(); /* It is possible for a GPE to happen while we initialize. */

        ret = uacpi_initialize(0);
        if (uacpi_unlikely_error(ret)) {
                panic("acpi: uACPI initialization failure: %s\n", uacpi_status_to_string(ret));
        }

        ret = uacpi_namespace_load();
        if (uacpi_unlikely_error(ret)) {
                panic("acpi: uACPI namespace load failure: %s\n", uacpi_status_to_string(ret));
        }

        ret = uacpi_set_interrupt_model(UACPI_INTERRUPT_MODEL_IOAPIC);
        if (uacpi_unlikely_error(ret)) {
                panic("acpi: uACPI interrupt model to IOAPIC set failure: %s\n", uacpi_status_to_string(ret));
        }

        ret = uacpi_namespace_initialize();
        if (uacpi_unlikely_error(ret)) {
                panic("acpi: uACPI namespace initialization failure: %s\n", uacpi_status_to_string(ret));
        }

        ret = uacpi_finalize_gpe_initialization();
        if (uacpi_unlikely_error(ret)) {
                panic("acpi: uACPI GPE initialization failure: %s\n", uacpi_status_to_string(ret));
        }

        bus_init(&acpi_bus, "ACPI", &acpi_bus_ops);

        acpi_ec_init();
        acpi_memory_setup();
}