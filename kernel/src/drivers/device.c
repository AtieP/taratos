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
#include <drivers/driver.h>
#include <lib/print.h>
#include <mm/mm.h>


/**
 * Initialize a device structure.
 * @param device the device
 */
void
device_init(struct device *device)
{
        memset(device, 0, sizeof(*device));
        spinlock_init(&device->lock);
        device->refcount = 1;
        device->node = &nodes[0]; /* This is true for most devices. */
        dlist_init(&device->children);
}


/**
 * Allocate and initialize a device structure.
 * @return the device
 */
struct device *
device_alloc(void)
{
        struct device *device = malloc(sizeof(struct device), OBJECT_ALLOC_ZERO | OBJECT_ALLOC_NO_FAIL);
        device_init(device);
        return device;
}


/**
 * Set the device's parent. The parent is not modified: it will be added as
 * child in {@link device_insert}.
 * @param child the device
 * @param parent the parent device
 */
void
device_parent_set(struct device *child, struct device *parent)
{
        child->parent = parent;
}


/**
 * Get the parent device of a device.
 * @param child the device
 * @return the parent device (or nullptr if none)
 */
struct device *
device_parent_get(struct device *child)
{
        return child->parent;
}


/**
 * Set the device to a bus. The device will be added to the bus in {@link device_insert}.
 * After this, {@link device.bus_data} will depend on {@link bus}.
 * @param device the device
 * @param bus the bus
 */
void
device_bus_set(struct device *device, struct bus *bus)
{
        device->bus = bus;
}


/**
 * Set the name of a device. The string will be duplicated.
 * @param device the device
 * @param name name of the device
 */
void
device_name_set(struct device *device, const char *name)
{
        free(device->name);
        device->name = strdup(name);
}


/**
 * Get the memory node closest to a device.
 * @param device the device
 * @return the memory node
 */
struct node *
device_node_get(struct device *device)
{
        return device->node;
}


/**
 * Set the memory node closest to the device.
 * @param device the device
 * @param node_id the node ID
 */
void
device_node_set(struct device *device, unsigned int node_id)
{
        if (node_id >= nodes_count) {
                print("device: unknown node id %d for %s, setting 0\n", node_id, device->name);
                node_id = 0;
        }
        device->node = &nodes[node_id];
}


/**
 * Set the memory node closest to the device, based on the node hardware ID
 * (e.g. the only retrieved by ACPI's _PXM method)
 * @param device the device
 * @param node_id the node ID
 */
void
device_node_set_by_hwid(struct device *device, u32 hw_node_id)
{
        struct node *node = node_get_by_hw_id(hw_node_id);
        if (!node) {
                print("device: unknown hw node id %d for %s, setting 0\n", hw_node_id, device->name);
                node = &nodes[0];
        }
        device->node = node;
}


/**
 * Add a device as belonging to an IOMMU group. This function must be called
 * after {@limk device_insert}.
 * @param device the device
 * @param iommu_group the IOMMU group
 */
void
device_iommu_group_set(struct device *device, struct iommu_group *iommu_group)
{
        device->iommu_group = iommu_group;
        spinlock(&iommu_group->lock);
        iommu_group->devices_nr++;
        dlist_add_tail(&iommu_group->devices, &device->iommu_group_node);
        spinunlock(&iommu_group->lock);
}


/**
 * Get the IOMMU group of a device.
 * @param device the device
 * @return {@link iommu_group}, or nullptr if none.
 */
struct iommu_group *
device_iommu_group_get(struct device *device)
{
        return device->iommu_group;
}


/**
 * Register a freshly created device. The device will be added as a child of its
 * parent, and will be added to the list of devices for its bus.
 * The device's {@link device.bus} mutex must be held.
 * @param device the device 
 */
void
device_insert(struct device *device)
{
        struct bus *bus = device->bus;
        struct device *parent = device->parent;

        if (parent) {
                spinlock(&parent->lock);
                dlist_add_tail(&parent->children, &device->siblings_node);
                spinunlock(&parent->lock);
        }

        dlist_add_tail(&bus->devices, &device->bus_node);
        
        return;
}


/**
 * Remove a device. The device will be removed from the list of children of its
 * parent, from the list of devices of its IOMMU group, from the list of devices
 * of the driver it is bound to, and from the list of devices of its bus.
 * NOTE: no destructor/exit functions are called, and the device is not freed.
 * @param device the device
 */
void
device_remove(struct device *device)
{
        struct bus *bus = device->bus;
        struct device *parent = device->parent;
        struct driver *driver = device->driver;
        struct iommu_group *iommu_group = device->iommu_group;

        if (parent) {
                spinlock(&parent->lock);
                dlist_del(&device->siblings_node);
                spinunlock(&parent->lock);
        }

        if (driver) {
                spinlock(&driver->lock);
                dlist_del(&device->driver_node);
                spinunlock(&driver->lock);
        }

        if (iommu_group) {
                // TODO: think harder about this
                spinlock(&iommu_group->lock);
                dlist_del(&device->iommu_group_node);
                spinunlock(&iommu_group->lock);
        }

        if (device->name) {
                free(device->name);
        }

        dlist_del(&device->bus_node);
}


/**
 * Determine whether the device and all of its descendants can be removed.
 * The device's {@link bus} mutex must be held.
 * @param device the device
 * @return true if removable, false otherwise
 */
bool
device_removable(struct device *device)
{
        bool unremovable = device->flags & DEVICE_FLAGS_NOT_REMOVABLE;

        for_each_device_child(device, dev_) {
                if (unremovable) {
                        break;
                }
                device = dlist_entry(dev_, struct device, siblings_node);
                unremovable = (device->flags & DEVICE_FLAGS_NOT_REMOVABLE)
                              || device_removable(device);
        }

        return !unremovable;
}


void
device_subsys_init(void)
{

}

