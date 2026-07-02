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
#include <uacpi/acpi.h>
#include <drivers/bus.h>
#include <task/task.h>
#include <uacpi/uacpi.h>


void *acpi_table_get(const char *signature);
void acpi_rsdp_set(struct acpi_rsdp *rsdp);
void acpi_table_entry_headers_iter(void *entries, size_t entries_len, unsigned int type,
                                   void (*callback)(void *, void *), void *private_data);
int acpi_madt_entries_iter(unsigned int type, void (*callback)(void *, void *), void *private_data);
unsigned int acpi_madt_irq_iso(unsigned int irq);

void acpi_tables_map(void);

void acpi_memory_setup_early(void);
void acpi_memory_setup(void);

void acpi_cpu_setup_early(void);

extern bool acpi_pm_timer_available;
int acpi_pm_timer_register(void);

void acpi_init(void);
void acpi_ec_init(void);


extern struct bus acpi_bus;

void acpi_work_init(void);
int acpi_work_enqueue(uacpi_work_type work_type, uacpi_work_handler work_handler, uacpi_handle ctx);
void acpi_work_barrier(void);

struct device *acpi_device_create(uacpi_namespace_node *node, void *device_data);

int acpi_device_lock(uacpi_namespace_node *node, bool lock);
int acpi_device_eject_method(uacpi_namespace_node *node, unsigned int removal_sleep_state, bool eject);

int acpi_device_unrecognized_notify(uacpi_namespace_node *node, unsigned int source_event);
int acpi_device_insert_in_progress(uacpi_namespace_node *node);
int acpi_device_insert_successful(uacpi_namespace_node *node);
int acpi_device_insert_failure(uacpi_namespace_node *node);
int acpi_device_eject_failure(uacpi_namespace_node *node, bool os_initiated);
int acpi_device_eject_unsupported(uacpi_namespace_node *node, bool os_initiated);
int acpi_device_eject_in_use(uacpi_namespace_node *node, bool os_initiated);
int acpi_device_eject_busy(uacpi_namespace_node *node, bool os_initiated);
int acpi_device_eject_dependency_busy(uacpi_namespace_node *node, bool os_initiated);
int acpi_device_eject_in_progress(uacpi_namespace_node *node, bool os_initiated);

