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
#include <uacpi/uacpi.h>
#include <uacpi/namespace.h>


struct bus acpi_bus;


int
acpi_device_lock(uacpi_namespace_node *node, bool lock)
{
        /* This is kinda a larp, because QEMU does not implement this method */
        uacpi_object *arg0;
        uacpi_object_array args;
        uacpi_namespace_node *lck;
        uacpi_status status;

        status = uacpi_namespace_node_find(node, "_LCK", &lck);
        if (status == UACPI_STATUS_NOT_FOUND) {
                return 0;
        } else if (status != UACPI_STATUS_OK) {
                return -1;
        }

        arg0 = uacpi_object_create_integer(lock ? 1 : 0);
        if (!arg0) {
                return -ERROR_OUT_OF_MEMORY;
        }

        args.count = 1;
        args.objects = &arg0;

        status = uacpi_execute(lck, nullptr, &args);
        free(arg0);
        if (status == UACPI_STATUS_OK) {
                return 0;
        } else {
                return -1;
        }
}


int
acpi_device_eject_method(uacpi_namespace_node *node, unsigned int removal_sleep_state,
                        bool eject)
{
        char method_name[5] = "_EJx";
        uacpi_namespace_node *method;
        uacpi_status status;
        uacpi_object *arg0;
        uacpi_object_array args;

        method_name[3] = removal_sleep_state + '0';

        status = uacpi_namespace_node_find(node, method_name, &method);
        if (uacpi_unlikely_error(status)) {
                return -1;
        }

        arg0 = uacpi_object_create_integer(eject ? 1 : 0);
        if (!arg0) {
                return -ERROR_OUT_OF_MEMORY;
        }

        args.count = 1;
        args.objects = &arg0;
        status = uacpi_execute(method, nullptr, &args);
        free(arg0);
        if (uacpi_unlikely_error(status)) {
                return -1;
        } else {
                return 0;
        }
}


int
acpi_device_ost(uacpi_namespace_node *node, unsigned int source_event,
                unsigned int status_code)
{
        uacpi_status status;
        uacpi_namespace_node *ost;
        uacpi_object_array args;
        uacpi_object *arg0, *arg1, *arg2, *args_ptr[3];
        uacpi_data_view buffer_view;

        status = uacpi_namespace_node_find(node, "_OST", &ost);
        if (status == UACPI_STATUS_NOT_FOUND) {
                return 0;
        } else if (status != UACPI_STATUS_OK) {
                return -1;
        }

        arg0 = uacpi_object_create_integer(source_event);
        if (!arg0) {
                goto fail_arg0;
        }

        arg1 = uacpi_object_create_integer(status_code);
        if (!arg1) {
                goto fail_arg1;
        }

        buffer_view.length = 0;
        arg2 = uacpi_object_create_buffer(buffer_view);
        if (!arg2) {
                goto fail_arg2;
        }

        args_ptr[0] = arg0;
        args_ptr[1] = arg1;
        args_ptr[2] = arg2;
        args.count = 3;
        args.objects = args_ptr;

        status = uacpi_execute(ost, nullptr, &args);

        uacpi_object_unref(arg0);
        uacpi_object_unref(arg1);
        uacpi_object_unref(arg2);

        if (uacpi_likely_success(status)) {
                return 0;
        } else {
                return -1;
        }

fail_arg2:
        uacpi_object_unref(arg1);
fail_arg1:
        uacpi_object_unref(arg0);
fail_arg0:
        return -ERROR_OUT_OF_MEMORY;
}


int
acpi_device_unrecognized_notify(uacpi_namespace_node *node, unsigned int source_event)
{
        return acpi_device_ost(node, source_event, 0x03);
}


int
acpi_device_insert_in_progress(uacpi_namespace_node *node)
{
        return acpi_device_ost(node, 0x200, 0x80);
}


int
acpi_device_insert_successful(uacpi_namespace_node *node)
{
        return acpi_device_ost(node, 0x200, 0x00); /* 0x00: General processing code, success */
}


int
acpi_device_insert_failure(uacpi_namespace_node *node)
{
        return acpi_device_ost(node, 0x200, 0x01); /* 0x01: General processing code, non-specific failure */
}


int
acpi_device_eject_failure(uacpi_namespace_node *node, bool os_initiated)
{
        return acpi_device_ost(node, os_initiated ? 0x103 : 0x03, 0x01);
}


int
acpi_device_eject_unsupported(uacpi_namespace_node *node, bool os_initiated)
{
        return acpi_device_ost(node, os_initiated ? 0x103 : 0x03, 0x80);
}


int
acpi_device_eject_in_use(uacpi_namespace_node *node, bool os_initiated)
{
        return acpi_device_ost(node, os_initiated ? 0x103 : 0x03, 0x81);
}


int
acpi_device_eject_busy(uacpi_namespace_node *node, bool os_initiated)
{
        return acpi_device_ost(node, os_initiated ? 0x103 : 0x03, 0x82);
}


int
acpi_device_eject_dependency_busy(uacpi_namespace_node *node, bool os_initiated)
{
        return acpi_device_ost(node, os_initiated ? 0x103 : 0x03, 0x83);
}


int
acpi_device_eject_in_progress(uacpi_namespace_node *node, bool os_initiated)
{
        return acpi_device_ost(node, os_initiated ? 0x103 : 0x03, 0x84);
}

