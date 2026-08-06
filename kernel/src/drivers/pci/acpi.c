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
#include <mm/mm.h>
#include <lib/print.h>
#include <lib/lists.h>
#include <uacpi/uacpi.h>
#include <uacpi/notify.h>
#include <uacpi/resources.h>
#include <uacpi/utilities.h>
#include <panic.h>
#include "pci_internal.h"
#include "pci.h"

static struct dlist_node pci_segments;


static int
pci_mcfg_segment_add(struct acpi_mcfg_allocation *mcfg_segment, bool panic_on_fail)
{
        struct pci_segment *segment;
        unsigned long cfg_space_len;
        int ret;

        segment = malloc(sizeof(struct pci_segment), OBJECT_ALLOC_ZERO);
        if (!segment) {
                print("pci: could not allocate PCI segment structure %u/%u-%u\n",
                        mcfg_segment->segment, mcfg_segment->start_bus, mcfg_segment->end_bus);
                if (panic_on_fail) {
                        panic("pci: could not allocate PCI segment structure\n");
                } else {
                        return -ERROR_OUT_OF_MEMORY;
                }
        }

        segment->id             = mcfg_segment->segment;
        segment->bus_start      = mcfg_segment->start_bus;
        segment->bus_end        = mcfg_segment->end_bus;
        segment->cfg_base_addr  = phys_map(mcfg_segment->address);

        cfg_space_len = (segment->bus_end + 1 - segment->bus_start) << 20;

        if ((ret = kernel_address_space_map_io(
            (vaddr_t) segment->cfg_base_addr,
            (vaddr_t) segment->cfg_base_addr + cfg_space_len,
            mcfg_segment->address,
            mcfg_segment->address + cfg_space_len,
            AS_REGION_READ | AS_REGION_WRITE | AS_REGION_UC
        )) < 0) {
                print("pci: could not map PCI segment region %u/%u-%u @ %#llx-%#llx\n",
                        segment->id, segment->bus_start, segment->bus_end,
                        segment->cfg_base_addr, segment->cfg_base_addr + cfg_space_len);
                if (panic_on_fail) {
                        panic("pci: could not map PCI segment\n");
                } else {
                        free(segment);
                        return ret;
                }
        }

        dlist_add_tail(&pci_segments, &segment->entry);

        print("pci: added from MCFG PCI segment %u/%u-%u @ %#llx-%#llx\n",
            segment->id, segment->bus_start, segment->bus_end,
            mcfg_segment->address, mcfg_segment->address + cfg_space_len);

        return 0;
}


void
pci_mcfg_parse(void)
{
        struct acpi_mcfg *mcfg = acpi_table_get(ACPI_MCFG_SIGNATURE);
        struct acpi_mcfg_allocation *mcfg_segment;
        size_t entries, i;

        dlist_init(&pci_segments);

        if (!mcfg) {
                panic("pci: MCFG table is not present.\n");
        }

        entries = (mcfg->hdr.length - sizeof(*mcfg)) / sizeof(*mcfg_segment);

        for (i = 0; i < entries; i++) {
                mcfg_segment = &mcfg->entries[i];
                pci_mcfg_segment_add(mcfg_segment, true);
        }
}


struct pci_segment *
pci_seg_bus_segment(u16 seg, u8 bus)
{
        struct pci_segment *segment;
        for_each_dlist_entry(&pci_segments, seg_) {
                segment = dlist_entry(seg_, struct pci_segment, entry);
                if (segment->id == seg && (segment->bus_start <= bus && bus <= segment->bus_end)) {
                        return segment;
                }
        }

        return nullptr;
}


static uacpi_status
pci_acpi_notify_handler(uacpi_handle, uacpi_namespace_node *acpi_node, uacpi_u64 value)
{
        uacpi_status status = UACPI_STATUS_OK;
        int ret = 0;

        switch (value) {
                case 0:
                        /* Bus check */
                        ret = pci_hotplug_request_acpi(PCI_ACPI_HOTPLUG, acpi_node, false);
                        break;
                case 1:
                        /* Device check */
                        ret = pci_hotplug_request_acpi(PCI_ACPI_HOTPLUG, acpi_node, false);
                        break;
                case 3:
                        /* Eject request */
                        ret = pci_hotplug_request_acpi(PCI_ACPI_HOTUNPLUG, acpi_node, false);
                        break;
                default:
                        acpi_device_unrecognized_notify(acpi_node, value);
                        status = UACPI_STATUS_NO_HANDLER;
                        break;
        }

        if (ret == -ERROR_OUT_OF_MEMORY) {
                status = UACPI_STATUS_OUT_OF_MEMORY;
        } else if (ret < 0) {
                status = UACPI_STATUS_INTERNAL_ERROR;
        }

        return status;
}


static uacpi_iteration_decision
pci_acpi_root_bridge_child_device_install_notify(void *, uacpi_namespace_node *node, uacpi_u32)
{
        const uacpi_char *path;
        uacpi_status status;

        if (uacpi_unlikely_error((status = uacpi_install_notify_handler(node, pci_acpi_notify_handler, nullptr)))) {
                path = uacpi_namespace_node_generate_absolute_path(node);
                print("pci: Could not install ACPI notify handler for %s: %s\n",
                      path, uacpi_status_to_string(status));
                uacpi_free_absolute_path(path);
        }

        return UACPI_ITERATION_DECISION_CONTINUE;
}


static uacpi_iteration_decision
pci_acpi_root_bridge_current_resource(void *ptr, uacpi_resource *resource)
{
        struct pci_root_bridge *root_bridge = ptr;
        u64 min, max;
        enum PCIResourceType type;

        switch (resource->type) {
                case UACPI_RESOURCE_TYPE_ADDRESS16:
                        if (resource->address16.common.direction == UACPI_CONSUMER
                            || (resource->address16.common.type != UACPI_RANGE_MEMORY
                                && resource->address16.common.type != UACPI_RANGE_IO
                                && resource->address16.common.type != UACPI_RANGE_BUS)) {
                                goto cont;
                        }

                        if (resource->address16.common.type == UACPI_RANGE_BUS) {
                                root_bridge->bus_min = resource->address16.minimum;
                                root_bridge->bus_max = resource->address16.maximum;
                                print("pci: Root bridge bus numbers %u-%u\n",
                                      root_bridge->bus_min, root_bridge->bus_max);
                                goto cont;
                        }

                        type = resource->address16.common.type == UACPI_RANGE_MEMORY
                                   ? PCI_RESOURCE_MEM32 : PCI_RESOURCE_IO;
                        min = resource->address16.minimum;
                        max = resource->address16.maximum;

                        print("pci: Root bridge %s resource %llx-%llx\n",
                              type == PCI_RESOURCE_MEM32 ? "32-bit memory" : "IO",
                              min, max);

                        break;
                case UACPI_RESOURCE_TYPE_ADDRESS32:
                        if (resource->address32.common.direction == UACPI_CONSUMER
                            || resource->address32.common.type != UACPI_RANGE_MEMORY) {
                                goto cont;
                        }

                        type = PCI_RESOURCE_MEM32;
                        min = resource->address32.minimum;
                        max = resource->address32.maximum;

                        print("pci: Root bridge 32-bit memory resource %llx-%llx\n",
                              min, max);

                        break;
                case UACPI_RESOURCE_TYPE_ADDRESS64:
                        if (resource->address64.common.direction == UACPI_CONSUMER
                            || resource->address64.common.type != UACPI_RANGE_MEMORY) {
                                goto cont;
                        }

                        type = PCI_RESOURCE_MEM64;
                        min = resource->address64.minimum;
                        max = resource->address64.maximum;

                        print("pci: Root bridge 64-bit memory resource %llx-%llx\n",
                              min, max);

                        break;
                case UACPI_RESOURCE_TYPE_END_TAG:
                        goto cont;
                default:
                        print("pci: Root bridge unknown resource type %u, skipping\n",
                              resource->type);

                        goto cont;
        }

        /* these type of entries can exist */
        if (min == max) {
                goto cont;
        }

        /* Treat 64 bit addresses below 4 GiB as 32-bit, for easiness of use later */
        if (type == PCI_RESOURCE_MEM64 && max < 0x100000000ULL) {
                type = PCI_RESOURCE_MEM32;
        }

        pci_root_bridge_resource_insert(root_bridge, type, min, max + 1 - min);

cont:
        return UACPI_ITERATION_DECISION_CONTINUE;
}


static uacpi_iteration_decision
pci_acpi_root_bridge_eval(void *, uacpi_namespace_node *node, uacpi_u32)
{
        const uacpi_char *path = uacpi_namespace_node_generate_absolute_path(node);
        u64 seg, bbn, pxm;
        struct pci_root_bridge *root_bridge;

        if (uacpi_likely_error(uacpi_eval_integer(node, "_SEG", nullptr, &seg))) {
                seg = 0;
        }

        if (uacpi_likely_error(uacpi_eval_integer(node, "_BBN", nullptr, &bbn))) {
                bbn = 0;
        }

        if (uacpi_likely_error(uacpi_eval_integer(node, "_PXM", nullptr, &pxm))) {
                pxm = 0;
        }

        print("pci: Root bridge at ACPI path %s, segment %hu, bus %hhu, proximity %lu\n",
              path, (u16) seg, (u16) bbn, pxm);

        root_bridge = pci_root_bridge_create(node, (u16) seg, (u8) bbn, pxm);

        /* Resources for the host bridge */
        uacpi_for_each_device_resource(node, "_CRS", pci_acpi_root_bridge_current_resource,
                                       root_bridge);

        /* Install notify handlers for all sub-devices */
        uacpi_namespace_for_each_child(node, pci_acpi_root_bridge_child_device_install_notify,
                                       nullptr, UACPI_OBJECT_DEVICE_BIT, UACPI_MAX_DEPTH_ANY, nullptr);

        uacpi_free_absolute_path(path);

        return UACPI_ITERATION_DECISION_CONTINUE;
}


void
pci_enumerate_root_bridges(void)
{
       uacpi_find_devices("PNP0A08", pci_acpi_root_bridge_eval, nullptr);
}


static uacpi_iteration_decision
adr_callback(void *ptr, uacpi_namespace_node *node, uacpi_u32)
{
        u64 adr, pci_adr;
        struct pci_device *pci_device = ptr;

        pci_adr = (pci_sbdf_dev(pci_device->address) << 16)
                  | pci_sbdf_fn(pci_device->address);

        if (uacpi_likely_success(uacpi_eval_adr(node, &adr))) {
                if (adr == pci_adr) {
                        pci_device->acpi_node = node;
                        return UACPI_ITERATION_DECISION_BREAK;
                }
        }

        return UACPI_ITERATION_DECISION_NEXT_PEER;
}


void
pci_acpi_node_for_device_find(struct pci_device *pci_device)
{
        uacpi_namespace_node *parent;

        if (pci_device->in_root_bridge) {
                parent = pci_device->root_bridge->acpi_node;
        } else {
                parent = pci_parent_get(pci_device)->acpi_node;
        }

        if (!parent) {
                return;
        }

        uacpi_namespace_for_each_child(parent, adr_callback, nullptr, UACPI_OBJECT_DEVICE_BIT,
                                        UACPI_MAX_DEPTH_ANY, pci_device);
}


