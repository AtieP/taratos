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
#include <lib/lists.h>
#include <lib/print.h>
#include <lib/semaphore.h>
#include <task/work.h>
#include <uacpi/uacpi.h>
#include <panic.h>


struct work_queue *acpi_work_queue;


struct acpi_work_data {
        uacpi_work_type work_type;
        uacpi_work_handler work_handler;
        uacpi_handle work_ctx;

        struct work_queue_work work;
};


static void
acpi_work_do(void *ptr)
{
        struct acpi_work_data *acpi_work = ptr;
        acpi_work->work_handler(acpi_work->work_ctx);
}


int
acpi_work_enqueue(uacpi_work_type work_type, uacpi_work_handler work_handler, uacpi_handle ctx)
{
        struct acpi_work_data *acpi_work;

        acpi_work = malloc(sizeof(struct acpi_work_data), OBJECT_ALLOC_NO_WAIT);
        if (!acpi_work) {
                print("acpi: warning: could not allocate ACPI work data\n");
                return -ERROR_OUT_OF_MEMORY;
        }

        acpi_work->work_type = work_type;
        acpi_work->work_handler = work_handler;
        acpi_work->work_ctx = ctx;
        work_init(&acpi_work->work, acpi_work_do, acpi_work);
        work_queue_enqueue_work(acpi_work_queue, &acpi_work->work);

        return 0;
}

void
acpi_work_barrier(void)
{
        work_queue_barrier(acpi_work_queue);
}


static void
acpi_work_destroy(struct work_queue *, struct work_queue_work *work)
{
        struct acpi_work_data *acpi_work = work->private_data;
        free(acpi_work);
}


void
acpi_work_init(void)
{
        struct work_queue_create acpi_work_queue_create;
        struct work_queue_create_cpu_affinity acpi_work_queue_cpu_affinity;

        CPUSET_STATIC_STRUCT_MEMBER_INIT(&acpi_work_queue_cpu_affinity, cpu_affinity);
        cpuset_zero(&acpi_work_queue_cpu_affinity.cpu_affinity);
        cpuset_set(&acpi_work_queue_cpu_affinity.cpu_affinity, cpu_boot_id);

        acpi_work_queue_create.name = "ACPI Work";
        acpi_work_queue_create.private_data = nullptr;
        acpi_work_queue_create.cpu_affinity = &acpi_work_queue_cpu_affinity;
        acpi_work_queue_create.work_destroy = acpi_work_destroy;

        acpi_work_queue = work_queue_create(&acpi_work_queue_create);
        if (IS_ERR_PTR(acpi_work_queue)) {
                panic("acpi: could not create work queue\n");
        }
}
