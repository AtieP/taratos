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



/**
 * pci_bus - contains the mutex protecting the global PCI bus
 * Acquire it for:
 *
 * - searching for devices
 * - inserting and removing devices
 * - binding and removing drivers
 * - allocating and deallocating windows
 */
struct bus pci_bus;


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


/**
 * Return the root bridge, starting a PCI hierarchy at a given segment and bus.
 * @param segment the segment
 * @param bus the bus
 * @return {@link pci_root_bridge}, or nullptr if not found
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

        spinlock_init(&root_bridge->resource_lock);
        dlist_init(&root_bridge->io_resources);
        dlist_init(&root_bridge->mem32_resources);
        dlist_init(&root_bridge->mem64_resources);
        root_bridge->bus_min = 0x00;    /* default values. */
        root_bridge->bus_max = 0xff;

        dlist_add_tail(&pci_root_bridges, &root_bridge->entry);

        return root_bridge;
}


static void
pci_resources_merge(struct dlist_node *list)
{
        struct pci_resource *prev = nullptr, *cur;

        for_each_dlist_entry_safe(list, res_) {
                cur = dlist_entry(res_, struct pci_resource, node);
                if (prev && prev->base + prev->size == cur->base) {
                        cur->base = prev->base;
                        cur->size = prev->size + cur->size;
                        dlist_del(&prev->node);
                        free(prev);
                }
                prev = cur;
        }
}


/* Must not overlap. */
static void
pci_resource_insert(struct dlist_node *list, struct pci_resource *resource)
{
        struct pci_resource *prev = nullptr, *res;

        for_each_dlist_entry(list, res_) {
                res = dlist_entry(res_, struct pci_resource, node);
                if (res->base > resource->base) {
                        break;
                }
                prev = res;
        }

        if (prev) {
                dlist_add_head(&prev->node, &resource->node);
        } else {
                dlist_add_head(list, &resource->node);
        }

        pci_resources_merge(list);
}


static struct pci_resource *
pci_resource_find_overlapping(struct dlist_node *list, u64 base, u64 size)
{
        struct pci_resource *res;

        for_each_dlist_entry(list, res_) {
                res = dlist_entry(res_, struct pci_resource, node);
                if (max(base, res->base) < min(base + size, res->base + res->size)) {
                        return res;
                }
        }

        return nullptr;
}


static void
pci_resource_remove(struct dlist_node *list, enum PCIResourceType type, u64 base, u64 size)
{
        struct pci_resource *res, *res2;
        u64 end, res_base, res_end, base_overlap, end_overlap;

        end = base + size;

        while ((res = pci_resource_find_overlapping(list, base, size))) {
                res_base  = res->base;
                res_end   = res->base + res->size;

                base_overlap = max(base, res_base);
                end_overlap = min(end, res_end);

                if (base_overlap == res_base && end_overlap == res_end) {
                        dlist_del(&res->node);
                        free(res);
                        pci_resources_merge(list);
                        continue;
                }

                if (base_overlap == res_base) {
                        dlist_del(&res->node);
                        res->base = res->base + (end_overlap - base_overlap);
                        res->size = res->size - (end_overlap - base_overlap);
                        pci_resource_insert(list, res);
                        continue;
                }

                if (end_overlap == res_end) {
                        res->size = res->size - (end_overlap - base_overlap);
                        pci_resources_merge(list);
                        continue;
                }

                /*
                 * We have to split into two resources:
                 *
                 *      ===============================
                 *    res_base                      res_end
                 *             --------------------
                 *          base_overlap    end_overlap
                 * */
                dlist_del(&res->node);

                res->type = type;
                res->base = res_base;
                res->size = (base_overlap - res_base);

                res2 = malloc(sizeof(struct pci_resource), OBJECT_ALLOC_NO_FAIL | OBJECT_ALLOC_ZERO);
                res2->type = type;
                res2->base = end_overlap;
                res2->size = (res_end - end_overlap);

                pci_resource_insert(list, res);
                pci_resource_insert(list, res2);
        }
}


static bool
pci_root_bridge_resource_sanitize(struct pci_resource *resource)
{
        u64 new_base;

        if (resource->type == PCI_RESOURCE_IO) {
                return true;
        }

        /*
         * For legacy reasons, do not allow resources describing
         * entirely a VGA/Option ROM range.
         */
        if (resource->base + resource->size < 0x100000) {
                return false;
        }

        if (resource->base >= 0x100000) {
                return true;
        }

        /* Clamp the resource base to be at least at 1 MiB */
        new_base = 0x100000;
        resource->size = resource->size - (new_base - resource->base);
        resource->base = new_base;

        return true;
}


static struct dlist_node *
pci_root_bridge_resource_list(struct pci_root_bridge *root_bridge, enum PCIResourceType type)
{
        switch (type) {
                case PCI_RESOURCE_IO:
                        return &root_bridge->io_resources;
                case PCI_RESOURCE_MEM32:
                        return &root_bridge->mem32_resources;
                case PCI_RESOURCE_MEM64:
                        return &root_bridge->mem64_resources;
                default:
                        panic("pci: unknown resource type %d\n", type);
        }
}


void
pci_root_bridge_resource_insert(struct pci_root_bridge *root_bridge,
                                enum PCIResourceType type, u64 base, u64 size)
{
        struct dlist_node *list;
        struct pci_resource *res;

        list = pci_root_bridge_resource_list(root_bridge, type);

        res = malloc(sizeof(struct pci_resource), OBJECT_ALLOC_ZERO | OBJECT_ALLOC_NO_FAIL);
        res->type = type;
        res->base = base;
        res->size = size;

        if (!pci_root_bridge_resource_sanitize(res)) {
                free(res);
                return;
        }

        pci_resource_insert(list, res);
}


void
pci_root_bridge_resource_remove(struct pci_root_bridge *root_bridge,
                                enum PCIResourceType type, u64 base, u64 size)
{
        struct dlist_node *list;

        list = pci_root_bridge_resource_list(root_bridge, type);

        pci_resource_remove(list, type, base, size);
}


static struct dlist_node *
pci_bridge_resource_list(struct pci_device *bridge, enum PCIResourceType type)
{
        switch (type) {
                case PCI_RESOURCE_IO:
                        return &bridge->bridge_information.io_resources;
                case PCI_RESOURCE_MEM32:
                        return &bridge->bridge_information.mem32_resources;
                case PCI_RESOURCE_MEM64:
                        return &bridge->bridge_information.mem64_resources;
                default:
                        panic("pci: unknown resource type %d\n", type);
        }
}


/**
 * Insert a resource to the freelist of the window provided by a PCI bridge.
 * @param bridge the PCI bridge
 * @param type type of the resource
 * @param base start of the resource range
 * @param size size of the resource range
 */
void
pci_bridge_resource_insert(struct pci_device *bridge,
                           enum PCIResourceType type, u64 base, u64 size)
{
        struct dlist_node *list;
        struct pci_resource *res;

        list = pci_bridge_resource_list(bridge, type);

        res = malloc(sizeof(struct pci_resource), OBJECT_ALLOC_ZERO | OBJECT_ALLOC_NO_FAIL);
        res->type = type;
        res->base = base;
        res->size = size;

        pci_resource_insert(list, res);
}


/**
 * Remove a resource from the freelist of the window provided by a PCI bridge.
 * @param bridge the PCI bridge
 * @param type type of the resource
 * @param base start of the resource range
 * @param size size of the resource range
 */
void
pci_bridge_resource_remove(struct pci_device *bridge,
                           enum PCIResourceType type, u64 base, u64 size)
{
        struct dlist_node *list;

        list = pci_bridge_resource_list(bridge, type);

        pci_resource_remove(list, type, base, size);
}


/**
 * Remove a resource range from the resource freelist of the parent of the PCI
 * device. If the device has no parent, then it will be removed from the freelist
 * of the PCI root bridge. The {@link pci_bus} mutex must be held.
 * @param pci_device the PCI device
 * @param type the PCI resource type
 * @param base the resource base
 * @param size the resource size
 */
void
pci_resource_reserve(struct pci_device *pci_device, enum PCIResourceType type,
                     u64 base, u64 size)
{
        struct pci_device *parent = pci_parent_get(pci_device);

        if (parent) {
                pci_bridge_resource_remove(parent, type, base, size);
        } else {
                pci_root_bridge_resource_remove(pci_device->root_bridge, type, base, size);
        }
}


/**
 * Insert a resource range to the resource freelist of the parent of the PCI
 * device. If the device has no parent, then it will be inserted to the freelist
 * of the PCI root bridge. The {@link pci_bus} mutex must be held.
 * @param pci_device the PCI device
 * @param type the PCI resource type
 * @param base the resource base
 * @param size the resource size
 */
void
pci_resource_release(struct pci_device *pci_device, enum PCIResourceType type,
                     u64 base, u64 size)
{
        struct pci_device *parent = pci_parent_get(pci_device);

        if (parent) {
                pci_bridge_resource_insert(parent, type, base, size);
        } else {
                pci_root_bridge_resource_insert(pci_device->root_bridge, type, base, size);
        }
}


static enum PCIResourceType
pci_bar_type_to_resource_type(struct pci_device *pci_device, enum PCIBARType type)
{
        struct pci_device *parent;

        switch (type) {
                case PCI_BAR_IO:
                        return PCI_RESOURCE_IO;
                
                case PCI_BAR_MEM32:
                case PCI_BAR_MEM32_PREF:
                        return PCI_RESOURCE_MEM32;

                case PCI_BAR_MEM64:
                        /*
                         * If we are behind a bridge, we are forced to
                         * allocate from the 32-bit zone, since bridges
                         * cannot forward 64-bit memory BARs.
                         *
                         * However, if we are in the root bridge directly,
                         * it is preferred to allocate from the 64-bit area.
                         * 
                         * If allocation fails later, and we are allocating
                         * a BAR for a device in the root bridge, then try
                         * again, but in the 32-bit zone.
                         */
                        if (pci_parent_get(pci_device)) {
                                return PCI_RESOURCE_MEM32;
                        } else {
                                return PCI_RESOURCE_MEM64;
                        }

                case PCI_BAR_MEM64_PREF:
                        /* 
                         * If we are in the root bridge, then again as in with
                         * 64-bit memory BARs, prefer 64-bit memory regions, and
                         * then fall back to 32-bit.
                         * 
                         * If we are behind a bridge, then we have to allocate
                         * from the 32-bit window or the 64-bit window, depending
                         * on where it is located.
                         */
                        parent = pci_parent_get(pci_device);
                        if (!parent) {
                                return PCI_RESOURCE_MEM64;
                        }

                        if (!pci_device->bridge_information.pref_present) {
                                /* Allocating only based on this info will fail anyways. */
                                return PCI_RESOURCE_MEM64;
                        }

                        if (pci_device->bridge_information.pref_base >= 0x100000000ULL) {
                                return PCI_RESOURCE_MEM64;
                        } else {
                                return PCI_RESOURCE_MEM32;
                        }
                default:
                        panic("");      /* XXX */
        }
}


static bool
pci_resource_alloc_find(struct dlist_node *list, u64 size, u64 align, 
                        u64 min_addr, u64 max_addr, struct pci_resource *resource)
{
        struct pci_resource *res;
        u64 base, end;

        for_each_dlist_entry(list, res_) {
                res = dlist_entry(res_, struct pci_resource, node);

                if (res->base < min_addr) {
                        continue;
                }

                if (max_addr <= res->base) {
                        break;
                }

                /* calculate real size of region, taking into account alignment */
                base = align_up(res->base, align);
                end = min(res->base + res->size, max_addr);

                if ((base >= res->base + res->size) || (end - base < size)) {
                        continue;
                }

                resource->type = res->type;
                resource->base = base;
                resource->size = end - base;

                pci_resource_remove(list,
                                    resource->type, resource->base, resource->size);

                return true;
        }

        return false;
}


static void
pci_bridge_resource_bar_window_limits(struct pci_device *pci_device,
                                      enum PCIBARType bar_type,
                                      u64 *min_addr, u64 *max_addr)
{
        switch (bar_type) {
                case PCI_BAR_IO:
                        if (pci_device->bridge_information.io
                            && pci_device->bridge_information.io_present) {
                                *min_addr = pci_device->bridge_information.io_base;
                                *max_addr = pci_device->bridge_information.io_limit + 1ULL;
                                return;
                        }
                        break;
                case PCI_BAR_MEM32:
                case PCI_BAR_MEM64:
                        if (pci_device->bridge_information.mem_present) {
                                *min_addr = pci_device->bridge_information.mem_base;
                                *max_addr = pci_device->bridge_information.mem_limit + 1ULL;
                                return;
                        }
                        break;
                case PCI_BAR_MEM32_PREF:
                case PCI_BAR_MEM64_PREF:
                        if (pci_device->bridge_information.pref
                            && pci_device->bridge_information.pref_present) {
                                *min_addr = pci_device->bridge_information.pref_base;
                                *max_addr = pci_device->bridge_information.pref_limit + 1ULL;
                                return;
                        }
                        break;
                default:
                        panic("");      /* XXX */
        }

        /* Window not present */
        *min_addr = UINT64_MAX;
        *max_addr = 0;
}


/**
 * Allocate a resource for a BAR. The resource will be reserved from the parent
 * bridge windows, or from the root bridge window if there is none.
 * @param pci_device the PCI device
 * @param type the PCI BAR type that is desired to be allocated. From this, the
 *             resource type will be inferred.
 * @param size size of the region to be allocated
 * @param align alignment of the region to be allocated
 * @return 0 if allocation is successful, error code on failure. A message will
 *         be also printed on failure.
 */
int
pci_resource_alloc(struct pci_device *pci_device,
                   enum PCIBARType type, u64 size, u64 align, u64 *ret)
{
        struct pci_device *parent;
        enum PCIResourceType resource_type;
        struct dlist_node *list;
        struct pci_resource resource;
        u64 min_addr, max_addr;
        
        resource_type = pci_bar_type_to_resource_type(pci_device, type);
        parent = pci_parent_get(pci_device);

        if (parent) {
                list = pci_bridge_resource_list(parent, resource_type);
                pci_bridge_resource_bar_window_limits(parent, type, &min_addr, &max_addr);
        } else {
                list = pci_root_bridge_resource_list(pci_device->root_bridge,
                                                     resource_type);
                min_addr = 0;
                max_addr = UINT64_MAX;
        }

        /* TODO: allocate windows */
        if (min_addr == UINT64_MAX && max_addr == 0) {
                print("pci: Warning: could not allocate BAR type %d "
                      "size %llu alignment %llu for PCI device SBDF %x "
                      "(Parent bridge window space is not allocated)\n",
                      type, size, align, pci_device->address);
                return -ERROR_NO_SPACE;
        }

retry:
        if (!pci_resource_alloc_find(list, size, align, min_addr, max_addr, &resource)) {

                if ((type == PCI_BAR_MEM64 || type == PCI_BAR_MEM64_PREF)
                    && resource_type == PCI_RESOURCE_MEM64) {
                        /*
                         * For BAR allocations for devices in the root bridge,
                         * retry allocation, but this time in the 32 bit zone.
                         */
                        resource_type = PCI_RESOURCE_MEM32;
                        goto retry;
                }

                print("pci: Warning: could not allocate BAR type %d "
                      "size %llu alignment %llu for PCI device SBDF %x "
                      "(Not enough space)\n",
                      type, size, align, pci_device->address);
                return -ERROR_NO_SPACE;
        }

        *ret = resource.base;
        return 0;
}


/**
 * Free a resource for a BAR, allocated via {@link pci_resource_alloc}.
 * @param pci_device the PCI device which claimed the BAR
 * @param type the type of the BAR. The appropiate resource type will be freed
 * @param base the base address of the BAR
 * @param size the size of the BAR
 */
void
pci_resource_free(struct pci_device *pci_device,
                  enum PCIBARType type, u64 base, u64 size)
{
        enum PCIResourceType resource_type;

        switch (type) {
                case PCI_BAR_IO:
                        resource_type = PCI_RESOURCE_IO;
                        break;
                case PCI_BAR_MEM32:
                case PCI_BAR_MEM32_PREF:
                        resource_type = PCI_RESOURCE_MEM32;
                        break;
                case PCI_BAR_MEM64:
                case PCI_BAR_MEM64_PREF:
                        if (base >= 0x100000000ULL) {
                                resource_type = PCI_RESOURCE_MEM64;
                        } else {
                                resource_type = PCI_RESOURCE_MEM32;
                        }
                        break;
                default:
                        panic("");      /* XXX */
        }

        pci_resource_release(pci_device, resource_type, base, size);
}


static void
pci_device_bars_free(struct pci_device *pci_device)
{
        unsigned int i;
        struct pci_bar *bar;

        for (i = 0; i < (pci_device->type_1_header ? 2 : PCI_BARS_MAX_NR); i++) {
                bar = &pci_device->bars[i];
                if (bar->type != PCI_BAR_UNKNOWN && bar->base != 0) {
                        pci_resource_free(pci_device,
                                          bar->type, bar->base, bar->size);
                }
        }
}


/**
 * Search for a {@link pci_device} structure, given its SBDF address. The
 * {@link pci_bus} mutex must be held.
 * @param address the address
 * @return {@link pci_device}, or nullptr if not found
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


/**
 * Search for a {@link pci_device} structure describing a bridge linking to a bus.
 * The {@link pci_bus} mutex must be held.
 * @param segment the segment where the bus is located
 * @param secondary_bus the bus
 * @return {@link pci_device}, or nullptr if not found
 */
static struct pci_device *
pci_bus_find_by_secondary(u16 segment, u8 secondary_bus)
{
        struct pci_device *pci_device;

        for_each_bus_device(&pci_bus, bus_) {
                pci_device = dlist_entry(bus_, struct device, bus_node)->bus_data;
                if (pci_device_type_is_bridge(pci_device->type)
                    && pci_device->bridge_information.bus_nrs_allocated
                    && pci_device->root_bridge->segment->id == segment
                    && pci_device->bridge_information.secondary_bus == secondary_bus) {
                        return pci_device;
                }
        }

        return nullptr;
}


/**
 * Search for a {@link pci_device} structure corresponding to an ACPI node. The
 * {@link pci_bus} mutex must be held.
 * @param acpi_node the ACPI node
 * @return {@link pci_device}, or nullptr if nothing corresponds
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


/**
 * Allocates a zero-initialized {@link pci_device}. Never fails.
 * @return {@link pci_device}
 */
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


/**
 * Creates a {@link pci_device}. All of its relevant information will be read
 * from the configuration space, its allocated BARs and windows if relevant
 * will be marked as reserved on its parent, its ACPI node will be retrieved,
 * and will be set up for hotplug and hotunplug if aplicable. Never fails.
 * @param root_bridge the root bridge where the device is located
 * @param parent the parent bridge of the device, or nullptr if none (it is
 *               located in the root complex)
 * @param address SBDF of the device to be created
 * @param function_0 if non-null, device to be created is not function 0
 * @param pf if non-null, device to be created is a Virtual Function, and this
 *           is a pointer to the Physical Function.
 * @param vf if pf is non-null, 1-based index of the Virtual Function
 * @return {@link pci_device}
 */
struct pci_device *
pci_device_create(struct pci_root_bridge *root_bridge, struct pci_device *parent, u32 address,
                  struct pci_device *function_0, struct pci_device *pf, unsigned int vf)
{
        struct pci_device *pci_device = pci_device_alloc();

        pci_device->address = address;
        pci_device->root_bridge = root_bridge;

        if (parent) {
                device_parent_set(pci_device->device, parent->device);
        }

        if (function_0) {
                pci_device->ari_enabled = function_0->ari_enabled;
                dlist_add_tail(&function_0->functions, &pci_device->functions_node);
        } else {
                dlist_init(&pci_device->functions);
        }

        pci_device->in_root_bridge = pci_sbdf_bus(pci_device->address) == root_bridge->bus;

        if (pf) {
                pci_device->is_vf = true;
                pci_device->pf = pf;
                pci_device->vf_nr = vf;
                dlist_add_tail(&pf->sriov_data.vfs, &pci_device->vf_node);
        }

        pci_device_create_cfg_read(pci_device);
        device_insert(pci_device->device);

        if (!pf) {
                pci_acpi_node_for_device_find(pci_device);
                pci_device_hotplug_setup(pci_device);
        }

        print("pci: Device SBDF %x Vendor:Device %04x:%04x type %s %s\n",
              pci_device->address, pci_device->vendor_id, pci_device->device_id,
              pci_device_type_to_str(pci_device->type),
              pf ? "(Virtual function)" : "");

        return pci_device;
}


static int
pci_device_remove_vfs(struct pci_device *pci_device)
{
        struct pci_device *vf;
        int err;

        if (!pci_device->is_pf || !pci_device->sriov_data.num_vfs) {
                return 0;
        }

        for_each_dlist_entry_safe(&pci_device->sriov_data.vfs, vf_) {
                vf = dlist_entry(vf_, struct pci_device, vf_node);
                err = pci_device_remove(vf);
                if (err) {
                        return err;
                }
        }

        return 0;
}


static int
pci_device_remove_functions(struct pci_device *pci_device)
{
        struct pci_device *function;
        int err;

        if (pci_addr_fn(pci_device) != 0 || !pci_device->mulifunction) {
                return 0;
        }

        for_each_dlist_entry_safe(&pci_device->functions, function_) {
                function = dlist_entry(function_, struct pci_device, functions_node);
                err = pci_device_remove(function);
                if (err) {
                        return err;
                }
        }

        return 0;

}


static int
pci_device_remove_children(struct pci_device *pci_device)
{
        struct pci_device *child;
        struct device *dev_child;
        int err;

        if (!pci_device->type_1_header) {
                return 0;
        }

        for_each_dlist_entry_safe(&pci_device->device->children, dev_child_) {
                dev_child = dlist_entry(dev_child_, struct device, siblings_node);
                child = dev_child->bus_data;
                err = pci_device_remove(child);
                if (err) {
                        return err;
                }
        }

        return 0;
}


static void
pci_resource_list_free(struct pci_device *pci_device,
                       enum PCIResourceType type, struct dlist_node *list)
{
        struct pci_resource *res;

        for_each_dlist_entry_safe(list, res_) {
                res = dlist_entry(res_, struct pci_resource, node);
                pci_resource_release(pci_device, type, res->base, res->size);
                free(res);
        }
}


static void
pci_bridge_resources_free(struct pci_device *pci_device)
{
        struct pci_bridge_information *bridge_info;

        bridge_info = &pci_device->bridge_information;

        pci_resource_list_free(pci_device, PCI_RESOURCE_IO,
                               &bridge_info->io_resources);
        pci_resource_list_free(pci_device, PCI_RESOURCE_MEM32,
                               &bridge_info->mem32_resources);
        pci_resource_list_free(pci_device, PCI_RESOURCE_MEM64,
                               &bridge_info->mem64_resources);
}


/**
 * Removes a {@link pci_device}. The drivers will be unbinded and the resources
 * will be freed for the device, functions and its children.
 * @param pci_device the PCI device
 * @return 0 on success, error code on failure
 */
int
pci_device_remove(struct pci_device *pci_device)
{
        struct driver *driver;
        struct pci_driver *pci_driver;
        int err;


        err = pci_device_remove_vfs(pci_device);
        if (err) {
                print("pci: could not remove SBDF %x, VF removal failure "
                        "(error %d)\n", pci_device->address, err);
                return err;
        }

        err = pci_device_remove_functions(pci_device);
        if (err) {
                print("pci: could not remove SBDF %x, functions removal failure "
                      "(error %d)\n", pci_device->address, err);
                return err;
        }

        err = pci_device_remove_children(pci_device);
        if (err) {
                print("pci: could not remove SBDF %x, children removal failure "
                      "(error %d)\n", pci_device->address, err);
                return err;
        }

        /* Unload driver */
        driver = pci_device->device->driver;
        if (driver) {
                pci_driver = driver->bus_data;
                err = pci_driver->ops->remove(pci_device);
                if (err) {
                        print("pci: could not remove SBDF %x, driver removal "
                              "failure (error %d)\n", pci_device->address, err);
                        return err;
                }
        }

        pci_bus_master_disable(pci_device);
        pci_memory_disable(pci_device);
        pci_io_disable(pci_device);

        if (!pci_device->is_vf) {
                pci_device_bars_free(pci_device);
        } else {
                dlist_del(&pci_device->vf_node);
        }

        if (pci_device->type_1_header) {
                pci_bridge_resources_free(pci_device);
        }

        device_remove(pci_device->device);

        free(pci_device->device);
        free(pci_device);

        return 0;
}


/**
 * Get the root bridge responsible for a given segment and bus.
 * @param seg the segment
 * @param bus the bus
 * @param parent if the segment and bus is reachable from a bridge, this is the
 *               bridge
 * @return {@link pci_root_bridge}, or nullptr if no root bridge is responsible
 */
static struct pci_root_bridge *
pci_determine_root_bridge_for_bus(u16 seg, u8 bus, struct pci_device *parent)
{
        struct pci_root_bridge *root_bridge;

        if ((root_bridge = pci_root_bridge_find(seg, bus))) {
                return root_bridge;
        }

        return parent ? parent->root_bridge : nullptr;
}


static struct pci_device *
pci_enumerate_bus_probe_device(struct pci_root_bridge *root_bridge, struct pci_device *parent_bridge,
                               struct pci_device *function_0, u32 address)
{
        u16 vendor_id;
        struct pci_device *pci_device;

        vendor_id = pci_cfg_readw_raw(address, PCI_CFG_VENDOR);
        if (vendor_id == 0xffff) {
                return nullptr;
        }

        pci_device = pci_device_find_by_addr(address);
        if (!pci_device) {
                pci_device = pci_device_create(root_bridge, parent_bridge, address,
                                               function_0, nullptr, 0);
        }

        return pci_device;
}


/**
 * Enumerate the PCI hierarchy at a given segment and bus. This function is
 * idempotent. The {@link pci_bus} mutex must be held.
 * @param segment the segment
 * @param bus the starting bus
 */
void
pci_enumerate_bus(u16 segment, u8 bus)
{
        struct pci_device *parent_bridge;
        struct pci_root_bridge *root_bridge;
        u32 address;
        int device, function;
        struct pci_device *pci_device, *master_pci_device = nullptr;

        parent_bridge = pci_bus_find_by_secondary(segment, bus);
        root_bridge = pci_determine_root_bridge_for_bus(segment, bus, parent_bridge);

        if (!root_bridge) {
                return;
        }

        /*
         * For each device, we will discover and initialize its functions.
         * Then, we set up the IOMMU groups, and after that, for each function
         * that is a type 1 (bridge), we enumerate it.
         */

        for (device = 0; device <= 31; device++) {
                for (function = 0; function <= 7; function++) {
                        address = pci_sbdf(segment, bus, device, function);
                        pci_device = pci_enumerate_bus_probe_device(root_bridge,
                                        parent_bridge, master_pci_device, address);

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

                        if (master_pci_device->type_1_header
                            && master_pci_device->bridge_information.bus_nrs_allocated) {
                                pci_enumerate_bus(segment, master_pci_device->bridge_information.secondary_bus);
                        }

                        for_each_dlist_entry(&master_pci_device->functions, function_pci_device_) {
                                struct pci_device *function_pci_device = dlist_entry(function_pci_device_,
                                                                                struct pci_device,
                                                                                functions_node);
                                if (function_pci_device->type_1_header
                                    && function_pci_device->bridge_information.bus_nrs_allocated) {
                                        pci_enumerate_bus(segment, function_pci_device->bridge_information.secondary_bus);
                                }
                        }
                }

                master_pci_device = nullptr;
        }
}


/**
 * Enumerate the entire PCI hierarchy. This function is idempotent. The {@link pci_bus}
 * mutex must be held.
 */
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


/**
 * Return a PCI capability of a {@link pci_device}, given its ID.
 * @param pci_device the PCI device
 * @param capability_id the capability ID
 * @return {@link pci_capability}, or nullptr if not found
 */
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


/**
 * Return a PCI extended capability of a {@link pci_device}, given its ID.
 * @param pci_device the PCI device
 * @param capability_id the capability ID
 * @return {@link pci_capability}, or nullptr if not found
 */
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


/**
 * Maps a memory BAR into the kernel virtual address space.
 * @param pci_device the PCI device
 * @param bar the BAR
 * @return pointer to a kernel virtual address region mapped to a BAR, or an error pointer.
 */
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

        if (b->base == 0) {
                /* BAR could have not been mapped during initialization */
                return ERR_PTR(-ERROR_NO_SPACE);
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


/**
 * Register a PCI driver.
 * @param pci_driver the PCI driver
 */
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

        bus_lock(&pci_bus);
        bus_device_drivers_match(&pci_bus);
        bus_unlock(&pci_bus);
}

