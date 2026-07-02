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


#include <drivers/device.h>
#include <mm/mm.h>
#include <lib/print.h>
#include <panic.h>

#include "pci.h"
#include "pci_internal.h"


/* Inmutable after root bridge discovery */
static struct dlist_node pci_root_bridges;


const char *
pci_device_type_to_str(enum PCIDeviceType type)
{
        switch (type) {
                case PCI_DEVICE_ROOT_PORT:
                        return "Root port";
                case PCI_DEVICE_UPSTREAM_SWITCH_PORT:
                        return "Upstream switch port";
                case PCI_DEVICE_DOWNSTREAM_SWITCH_PORT:
                        return "Downstream switch port";
                case PCI_DEVICE_PCIE_PCI_BRIDGE:
                        return "PCIe-PCI bridge";
                case PCI_DEVICE_PCI_PCIE_BRIDGE:
                        return "PCI-PCIe bridge";
                case PCI_DEVICE_PCI_PCI_BRIDGE:
                        return "PCI-PCI bridge";
                case PCI_DEVICE_LEGACY_ENDPOINT:
                        return "PCI legacy endpoint";
                case PCI_DEVICE_EXPRESS_ENDPOINT:
                        return "PCI Express endpoint";
                case PCI_DEVICE_RCIEP:
                        return "PCI Express root complex integrated endpoint";
                case PCI_DEVICE_RCEV:
                        return "PCI Express root complex event collector";
                case PCI_DEVICE_UNKNOWN:
                default:
                        return "Unknown";
        }
}


void
pci_early_init(void)
{
        pci_mcfg_parse();
}


/*
 * Returns the root bridge that is directly responsible for @segment and @bus.
 */
struct pci_root_bridge *
pci_root_bridge_find(u16 segment, u8 bus)
{
        struct pci_root_bridge *root_bridge;

        for_each_dlist_entry(&pci_root_bridges, root_bridge_) {
                root_bridge = dlist_entry(root_bridge_, struct pci_root_bridge, entry);
                if (root_bridge->segment->id == segment && root_bridge->bus == bus) {
                        return root_bridge;
                }
        }

        return nullptr;
}


struct pci_root_bridge *
pci_root_bridge_create(uacpi_namespace_node *acpi_node, u16 seg, u8 bus, unsigned int hw_node_id)
{
        struct pci_root_bridge *root_bridge = malloc(sizeof(struct pci_root_bridge),
                                                     OBJECT_ALLOC_ZERO | OBJECT_ALLOC_NO_FAIL);

        root_bridge->acpi_node = acpi_node;
        root_bridge->bus = bus;
        root_bridge->segment = pci_seg_bus_segment(seg, bus);
        if (!root_bridge->segment) {
                panic("pci: Segment for root bridge %hu:%hhu not found!\n", seg, bus);
        }

        root_bridge->node = node_get_by_hw_id(hw_node_id);
        if (!root_bridge->node) {
                panic("pci: Node structure for NUMA proximity %u for root bridge %hu:%hhu not found!\n",
                      hw_node_id, seg, bus);
        }

        dlist_add_tail(&pci_root_bridges, &root_bridge->entry);

        return root_bridge;
}



/*
 * Assumes @pci_bus.lock is taken.
 */
struct pci_device *
pci_device_find_by_addr(u32 address)
{
        struct pci_device *pci_device;

        for_each_bus_device(&pci_bus, device_) {
                pci_device = dlist_entry(device_, struct device, bus_node)->bus_data;
                if (pci_device->address == address) {
                        return pci_device;
                }
        }

        return nullptr;
}


/*
 * Assumes @pci_bus.lock is taken.
 */
static struct pci_device *
pci_bus_find_by_secondary(u16 segment, u8 secondary_bus)
{
        struct pci_device *pci_device;

        for_each_bus_device(&pci_bus, bus_) {
                pci_device = dlist_entry(bus_, struct device, bus_node)->bus_data;
                if (pci_device_type_is_bridge(pci_device->type)
                    && pci_device->root_bridge->segment->id == segment
                    && pci_device->bridge_information.secondary_bus == secondary_bus) {
                        return pci_device;
                }
        }

        return nullptr;
}


/*
 * Assumes @pci_bus.lock is taken.
 */
struct pci_device *
pci_device_find_by_acpi_node(uacpi_namespace_node *acpi_node)
{
        struct pci_device *pci_device;

        for_each_bus_device(&pci_bus, device_) {
                pci_device = dlist_entry(device_, struct device, bus_node)->bus_data;
                if (pci_device->acpi_node == acpi_node) {
                        return pci_device;
                }
        }

        return nullptr;
}


static struct pci_device *
pci_device_alloc(void)
{
        struct device *device = device_alloc();
        struct pci_device *pci_device = malloc(sizeof(struct pci_device), OBJECT_ALLOC_ZERO | OBJECT_ALLOC_NO_FAIL);
        int i;

        device->bus_data = pci_device;
        device_bus_set(device, &pci_bus);

        pci_device->type = PCI_DEVICE_UNKNOWN;
        dlist_init(&pci_device->capabilities);
        dlist_init(&pci_device->extended_capabilities);
        for (i = 0; i < PCI_BARS_MAX_NR; i++) {
                pci_device->bars[i].type = PCI_BAR_UNKNOWN;
        }
        pci_device->device = device;

        return pci_device;
}


static struct pci_device *
pci_device_create(struct pci_root_bridge *root_bridge, struct pci_device *parent, u32 address)
{
        struct pci_device *pci_device = pci_device_alloc(), *function_0;

        pci_device->address = address;
        pci_device->root_bridge = root_bridge;

        if (parent) {
                device_parent_set(pci_device->device, parent->device);
        }
        if (pci_sbdf_fn(address) == 0) {
                dlist_init(&pci_device->functions);
        } else {
                function_0 = pci_device_find_by_addr(pci_sbdf(pci_sbdf_seg(address),
                                                              pci_sbdf_bus(address),
                                                              pci_sbdf_dev(address),
                                                              0));
                dlist_add_tail(&function_0->functions, &pci_device->functions_node);
        }
        pci_device->in_root_bridge = pci_sbdf_bus(pci_device->address) == root_bridge->bus;
        pci_device_create_cfg_read(pci_device);
        pci_acpi_node_for_device_find(pci_device);
        pci_device_hotplug_setup(pci_device);
        device_insert(pci_device->device);

        print("pci: Device SBDF %x Vendor:Device %04x:%04x type %s\n",
              pci_device->address, pci_device->vendor_id, pci_device->device_id,
              pci_device_type_to_str(pci_device->type));

        return pci_device;
}


/*
 * Removes a device from the system, along with its functions and, if it is
 * a bridge, all descendants.
 * This implies unloading the drivers associated with the affected devices,
 * and freeing up the BARs space used by them.
 * It is mandatory that drivers for devices that can be hotpluggable
 * implement a remove method.
 */
int
pci_device_remove(struct pci_device *pci_device)
{
        struct driver *driver;
        struct pci_driver *pci_driver;

        if (pci_sbdf_fn(pci_device->address) == 0 && pci_device->mulifunction) {
                for_each_dlist_entry(&pci_device->functions, function_) {
                        pci_device_remove(dlist_entry(function_, struct pci_device, functions_node));
                }
        }

        for_each_device_child(pci_device->device, child) {
                pci_device_remove(dlist_entry(child, struct device, siblings_node)->bus_data);
        }

        /* Unload driver */
        driver = pci_device->device->driver;
        if (driver) {
                pci_driver = driver->bus_data;
                pci_driver->ops->remove(pci_device);
        }

        pci_bus_master_disable(pci_device);
        pci_memory_disable(pci_device);
        pci_io_disable(pci_device);

        device_remove(pci_device->device);

        free(pci_device);

        return 0;
}


/*
 * Returns the root bridge responsible for segment @seg and bus @bus.
 * @parent references the parent bridge responsible for the bus. It is a bug
 * for @parent to be null, and @seg and @bus to not make reference to a root
 * bridge.
 */
static struct pci_root_bridge *
pci_determine_root_bridge_for_bus(u16 seg, u8 bus, struct pci_device *parent)
{
        struct pci_root_bridge *root_bridge;

        if ((root_bridge = pci_root_bridge_find(seg, bus))) {
                return root_bridge;
        }

        return parent->root_bridge;
}


static struct pci_device *
pci_enumerate_bus_probe_device(struct pci_root_bridge *root_bridge, struct pci_device *parent_bridge,
                               u32 address)
{
        u16 vendor_id;
        struct pci_device *pci_device;

        vendor_id = pci_cfg_readw_raw(address, PCI_CFG_VENDOR);
        if (vendor_id == 0xffff) {
                return nullptr;
        }

        pci_device = pci_device_find_by_addr(address);
        if (!pci_device) {
                pci_device = pci_device_create(root_bridge, parent_bridge, address);
        }

        return pci_device;
}


/*
 * Enumerates the PCI bus @bus in segment @segment, and its descendants.
 * The function is idempotent.
 * 
 * TODO: get rid of recursion.
 */
static void
pci_enumerate_bus(u16 segment, u8 bus)
{
        struct pci_device *parent_bridge;
        struct pci_root_bridge *root_bridge;
        u32 address;
        int device, function;
        struct pci_device *pci_device, *master_pci_device = nullptr;

        parent_bridge = pci_bus_find_by_secondary(segment, bus);
        root_bridge = pci_determine_root_bridge_for_bus(segment, bus, parent_bridge);

        /*
         * For each device, we will discover and initialize its functions.
         * Then, we set up the IOMMU groups, and after that, for each function
         * that is a type 1 (bridge), we enumerate it.
         */

        for (device = 0; device <= 31; device++) {
                for (function = 0; function <= 7; function++) {
                        address = pci_sbdf(segment, bus, device, function);
                        pci_device = pci_enumerate_bus_probe_device(root_bridge, parent_bridge, address);

                        if (!pci_device && function == 0) {
                                break;
                        } else if (!pci_device) {
                                continue;
                        }

                        if (function == 0) {
                                master_pci_device = pci_device;
                        }

                        pci_device->master_function = master_pci_device;

                        if (function == 0 && !pci_device->mulifunction) {
                                break;
                        }
                }

                if (master_pci_device) {
                        pci_iommu_group_setup(master_pci_device);

                        if (master_pci_device->type_1_header) {
                                pci_enumerate_bus(segment, master_pci_device->bridge_information.secondary_bus);
                        }

                        for_each_dlist_entry(&master_pci_device->functions, function_pci_device_) {
                                struct pci_device *function_pci_device = dlist_entry(function_pci_device_,
                                                                                struct pci_device,
                                                                                functions_node);
                                if (function_pci_device->type_1_header) {
                                        pci_enumerate_bus(segment, function_pci_device->bridge_information.secondary_bus);
                                }
                        }

                        master_pci_device = nullptr;
                }
        }
}


static void
pci_enumerate_devices(void)
{
        struct pci_root_bridge *root_bridge;

        if (dlist_empty(&pci_root_bridges)) {
                panic("pci: No root bridges found!\n");
        }

        for_each_dlist_entry(&pci_root_bridges, root_bridge_) {
                root_bridge = dlist_entry(root_bridge_, struct pci_root_bridge, entry);
                pci_enumerate_bus(root_bridge->segment->id, root_bridge->bus);
        }
}


static bool
pci_device_driver_match(struct device *device, struct driver *driver)
{
        struct pci_device *pci_device = device->bus_data;
        struct pci_driver *pci_driver = driver->bus_data;
        struct pci_driver_ids *pci_ids = pci_driver->ids;
        bool match = false;
        unsigned int i;

        for (i = 0; i < pci_driver->ids_count && !match; i++, pci_ids++) {
                if (pci_ids->vendor && pci_ids->device) {
                        if (pci_ids->vendor == pci_device->vendor_id
                            && pci_ids->device == pci_device->device_id) {
                                match = true;
                        }
                } else if (pci_ids->class && pci_ids->subclass && pci_ids->interface) {
                        if (pci_ids->class == pci_device->base_class_code
                            && pci_ids->subclass == pci_device->sub_class_code
                            && pci_ids->interface == pci_device->programming_interface) {
                                match = true;
                        }
                }
        }

        return match;
}


static int
pci_device_setup(struct device *device)
{
        struct pci_device *pci_device = device->bus_data;
        struct pci_driver *pci_driver = device->driver->bus_data;

        return pci_driver->ops->setup(pci_device);
}


static struct bus_ops pci_bus_ops = {
        .device_driver_match = pci_device_driver_match,
        .device_setup = pci_device_setup
};


struct bus pci_bus;


void pci_init(void)
{
        bus_init(&pci_bus, "PCI", &pci_bus_ops);
        dlist_init(&pci_root_bridges);

        pci_msi_init();
        pci_msix_init();
        pci_hotplug_init();

        bus_lock(&pci_bus);
        pci_enumerate_root_bridges();
        pci_enumerate_devices();
        bus_unlock(&pci_bus);
        
        bus_device_drivers_match(&pci_bus);
}


struct pci_capability *
pci_device_find_capability(struct pci_device *pci_device, u8 capability_id)
{
        struct pci_capability *cap;

        for_each_dlist_entry(&pci_device->capabilities, cap_) {
                cap = dlist_entry(cap_, struct pci_capability, node);
                if (cap->capability == capability_id) {
                        return cap;
                }
        }

        return nullptr;
}


struct pci_capability *
pci_device_find_extended_capability(struct pci_device *pci_device, u16 capability_id)
{
        struct pci_capability *cap;

        for_each_dlist_entry(&pci_device->extended_capabilities, cap_) {
                cap = dlist_entry(cap_, struct pci_capability, node);
                if (cap->capability == capability_id) {
                        return cap;
                }
        }

        return nullptr;
}


void *
pci_bar_map(struct pci_device *pci_device, unsigned int bar)
{
        /* TODO: use the future io memory allocator */
        struct pci_bar *b = &pci_device->bars[bar];
        vaddr_t vstart, vend;
        paddr_t pstart, pend;
        int err;

        if (!pci_bar_type_is_mem32(b->type) && !pci_bar_type_is_mem64(b->type)) {
                return ERR_PTR(-ERROR_INVALID_VALUE);
        }

        vstart = align_down(HHDM_BASE + b->base, PAGE_SIZE);
        vend = align_up(HHDM_BASE + b->base + b->size, PAGE_SIZE);
        pstart = align_down(b->base, PAGE_SIZE);
        pend = align_up(b->base + b->size, PAGE_SIZE);

        if ((err = kernel_address_space_map_io(vstart, vend, pstart, pend, AS_REGION_READ | AS_REGION_WRITE | AS_REGION_UC))) {
                return ERR_PTR(err);
        }

        return phys_map(pstart);
}


void
pci_driver_register(struct pci_driver *pci_driver)
{
        struct driver *driver;

        driver = malloc(sizeof(struct driver), OBJECT_ALLOC_NO_FAIL);
        driver_init(driver);
        driver_bus_set(driver, &pci_bus);
        driver_name_set(driver, pci_driver->name);
        driver->bus_data = pci_driver;
        pci_driver->driver = driver;
        driver_insert(driver);

        bus_device_drivers_match(&pci_bus);
}

