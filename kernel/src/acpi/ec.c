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
#include <uacpi/event.h>
#include <uacpi/resources.h>
#include <uacpi/opregion.h>
#include <uacpi/utilities.h>
#include <task/work.h>
#include <mm/mm.h>
#include <lib/print.h>
#include <io.h>



struct ec_data {
        char *name;
        spinlock_t lock;
        uacpi_namespace_node *node;
        u16 cmd_port;
        u16 data_port;
        u64 gpe_idx;
        bool global_lock;
};


struct ec_work {
        struct work_queue_work work;
        struct ec_data *ec;
        u8 event;
};


struct ec_crs_status {
        unsigned int resource_count;
        struct ec_data *ec;
};


#define EC_SC_OBF (1 << 0)
#define EC_SC_IBF (1 << 1)
#define EC_SC_SCI_EVT (1 << 5)

#define RD_EC 0x80      /* Read EC */
#define WR_EC 0x81      /* Write EC */
#define BE_EC 0x82      /* Burst enable EC */
#define BD_EC 0x83      /* Burst disable EC */
#define QR_EC 0x84      /* Query EC */

#define BURST_ACK_EC 0x90


static inline void
ec_wait_ibf(struct ec_data *ec)
{
        while (inb(ec->cmd_port) & EC_SC_IBF);
}


static inline void
ec_wait_obf(struct ec_data *ec)
{
        while (!(inb(ec->cmd_port) & EC_SC_OBF));
}


static inline u8
ec_read_raw(struct ec_data *ec, u16 port)
{
        ec_wait_obf(ec);
        return inb(port);
}


static inline void
ec_write_raw(struct ec_data *ec, u16 port, u8 data)
{
        ec_wait_ibf(ec);
        outb(port, data);
}


static u8
ec_read(struct ec_data *ec, u8 addr)
{
        ec_write_raw(ec, ec->cmd_port, RD_EC);
        ec_write_raw(ec, ec->data_port, addr);
        return ec_read_raw(ec, ec->data_port);
}


static void
ec_write(struct ec_data *ec, u8 addr, u8 data)
{
        ec_write_raw(ec, ec->cmd_port, WR_EC);
        ec_write_raw(ec, ec->data_port, addr);
        ec_write_raw(ec, ec->data_port, data);
}


static bool
ec_burst_enable(struct ec_data *ec)
{
        ec_write_raw(ec, ec->cmd_port, BE_EC);
        return ec_read_raw(ec, ec->data_port) == BURST_ACK_EC;
}


static void
ec_burst_disable(struct ec_data *ec)
{
        ec_write_raw(ec, ec->cmd_port, BD_EC);
}


static u8
ec_query(struct ec_data *ec)
{
        ec_write_raw(ec, ec->cmd_port, QR_EC);
        return ec_read_raw(ec, ec->data_port);
}


static bool
ec_sci_evt(struct ec_data *ec)
{
        return inb(ec->cmd_port) & EC_SC_SCI_EVT;
}


static uacpi_iteration_decision
acpi_ec_resources_get(void *user, uacpi_resource *resource)
{
        struct ec_crs_status *status = user;

        if (resource->type != UACPI_RESOURCE_TYPE_IO) {
                return UACPI_ITERATION_DECISION_CONTINUE;
        }

        if (status->resource_count == 0) {
                status->ec->data_port = resource->io.minimum;
        } else if (status->resource_count == 1) {
                status->ec->cmd_port = resource->io.minimum;
        } else {
                print("acpi: EC has more resources than necessary! Not a problem.\n");
        }

        status->resource_count++;

        return UACPI_ITERATION_DECISION_CONTINUE;
}


static uacpi_status
acpi_ec_opregion_handler(uacpi_region_op op, uacpi_handle op_data_)
{
        uacpi_region_rw_data *op_data = op_data_;
        struct ec_data *ec = op_data->handler_context;
        extern void panic();

        switch (op) {
                case UACPI_REGION_OP_ATTACH:
                        break;
                case UACPI_REGION_OP_DETACH:
                        break;
                case UACPI_REGION_OP_READ:
                        op_data->value = ec_read(ec, op_data->offset);
                        break;
                case UACPI_REGION_OP_WRITE:
                        ec_write(ec, op_data->offset, op_data->value);
                        break;
                default:
                        print("acpi: unknown OP in embedded controller handler for %s\n", ec->name);
        }

        return UACPI_STATUS_OK;
}


static void
acpi_ec_gpe_execute_method(void *ptr)
{
        struct ec_work *ec_work = ptr;
        struct ec_data *ec = ec_work->ec;
        u8 evt = ec_work->event;
        char method[] = "_QXX";
        const char *nummap = "0123456789ABCDEF";

        method[2] = nummap[(evt >> 4) & 0x0f];
        method[3] = nummap[evt & 0x0f];

        uacpi_execute_simple(ec->node, method);
        /* Re-enable the EC's GPE */
        uacpi_finish_handling_gpe(nullptr, ec->gpe_idx);

        free(ec_work);
}


static uacpi_interrupt_ret
acpi_ec_gpe_handler(uacpi_handle ctx, uacpi_namespace_node *gpe_device, uacpi_u16 idx)
{
        (void) gpe_device;
        (void) idx;
        struct ec_data *ec = ctx;
        struct ec_work *ec_work;
        bool burst;
        u8 ec_evt;

        if (!ec_sci_evt(ec)) {
                goto no_sci_evt;
        }

        spinlock(&ec->lock);
        if (!(burst = ec_burst_enable(ec))) {
                print("acpi: Embedded controller could not enable burst mode!\n");
        }

        ec_evt = ec_query(ec);

        if (burst) {
                ec_burst_disable(ec);
        }
        spinunlock(&ec->lock);

        if (ec_evt == 0) {
                goto spurious_evt;
        }

        ec_work = malloc(sizeof(struct ec_work), OBJECT_ALLOC_ZERO | OBJECT_ALLOC_NO_WAIT);
        if (!ec_work) {
                print("acpi: could not allocate work for EC event %hhx\n", ec_evt);
                goto ec_work_alloc_fail;
        }

        work_init(&ec_work->work, acpi_ec_gpe_execute_method, ec_work);
        ec_work->event = ec_evt;
        ec_work->ec = ec;
        if (acpi_work_enqueue(UACPI_WORK_GPE_EXECUTION, acpi_ec_gpe_execute_method, ec_work) < 0) {
                goto acpi_work_enqueue_fail;
        }

        return UACPI_INTERRUPT_HANDLED; /* Re-enable the GPE later, in the work handler */

acpi_work_enqueue_fail:
        free(ec_work);
ec_work_alloc_fail:
spurious_evt:
no_sci_evt:
        return UACPI_GPE_REENABLE | UACPI_INTERRUPT_HANDLED;
}


static uacpi_iteration_decision
acpi_ec_setup(void *, uacpi_namespace_node *ec_node, uacpi_u32)
{
        uacpi_status status;
        struct ec_data *ec;
        struct ec_crs_status ec_crs_status;
        const uacpi_char *ec_path;
        u64 global_lock;

        ec = malloc(sizeof(struct ec_data), OBJECT_ALLOC_ZERO | OBJECT_ALLOC_NO_FAIL);
        ec->node = ec_node;
        spinlock_init(&ec->lock);
        ec_crs_status.resource_count = 0;
        ec_crs_status.ec = ec;
        ec_path = uacpi_namespace_node_generate_absolute_path(ec_node);
        ec->name = strdup(ec_path);

        print("acpi: Embedded controller at %s\n", ec_path);

        status = uacpi_for_each_device_resource(ec_node, "_CRS", acpi_ec_resources_get, &ec_crs_status);
        if (uacpi_unlikely_error(status)) {
                print("acpi: Embedded controller _CRS error: %s\n", uacpi_status_to_string(status));
                goto crs_error;
        }

        status = uacpi_eval_integer(ec_node, "_GPE", nullptr, &ec->gpe_idx);
        if (uacpi_unlikely_error(status)) {
                print("acpi: Embedded controller _GPE error: %s\n", uacpi_status_to_string(status));
                goto gpe_error;
        }

        status = uacpi_eval_integer(ec_node, "_GLK", nullptr, &global_lock);
        if (uacpi_likely_error(status)) {
                global_lock = 0;
                if (status != UACPI_STATUS_NOT_FOUND) {
                        print("acpi: Embedded controller _GLK error: %s\n", uacpi_status_to_string(status));
                        goto glk_error;
                }
        }
        ec->global_lock = global_lock;

        print("acpi: Embedded controller: data %hx, command %hx, GPE %llu, Global lock: %u\n",
              ec->data_port, ec->cmd_port, ec->gpe_idx, ec->global_lock);

        status = uacpi_install_address_space_handler(ec_node, UACPI_ADDRESS_SPACE_EMBEDDED_CONTROLLER,
                                        acpi_ec_opregion_handler, ec);
        if (uacpi_unlikely_error(status)) {
                print("acpi: Embedded controller operation region handler install error: %s\n", uacpi_status_to_string(status));
                goto opreg_error;
        }

        status = uacpi_reg_all_opregions(ec_node, UACPI_ADDRESS_SPACE_EMBEDDED_CONTROLLER);
        if (uacpi_unlikely_error(status)) {
                print("acpi: Embedded controller _REG(EMBEDDED_CONTROLLER, 1) error: %s\n", uacpi_status_to_string(status));
                goto reg_error;
        }

        status = uacpi_install_gpe_handler(nullptr, ec->gpe_idx, UACPI_TRIGGERING_EDGE,
                                           acpi_ec_gpe_handler, ec);
        if (uacpi_unlikely_error(status)) {
                print("acpi: Embedded controller GPE handler install error: %s\n", uacpi_status_to_string(status));
                goto gpe_install_error;
        }

        status = uacpi_enable_gpe(nullptr, ec->gpe_idx);
        if (uacpi_unlikely_error(status)) {
                print("acpi: Embedded controller GPE enable error: %s\n", uacpi_status_to_string(status));
                goto gpe_enable_error;
        }

        return UACPI_ITERATION_DECISION_CONTINUE;

gpe_enable_error:
        uacpi_uninstall_gpe_handler(ec_node, ec->gpe_idx, acpi_ec_gpe_handler);
gpe_install_error:
reg_error:
        uacpi_uninstall_address_space_handler(ec_node, UACPI_ADDRESS_SPACE_EMBEDDED_CONTROLLER);
opreg_error:
glk_error:
gpe_error:
crs_error:
        uacpi_free_absolute_path(ec_path);
        free(ec);
        return UACPI_ITERATION_DECISION_CONTINUE;
}


void
acpi_ec_init(void)
{
        uacpi_find_devices("PNP0C09", acpi_ec_setup, nullptr);
}
