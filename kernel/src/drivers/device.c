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


void
device_init(struct device *device)
{
        memset(device, 0, sizeof(*device));
        spinlock_init(&device->lock);
        device->refcount = 1;
        device->node = &nodes[0]; /* This is true for most devices. */
        dlist_init(&device->children_node);
}


struct device *
device_alloc(void)
{
        struct device *device = malloc(sizeof(struct device), OBJECT_ALLOC_ZERO | OBJECT_ALLOC_NO_FAIL);
        device_init(device);
        return device;
}


void
device_parent_set(struct device *child, struct device *parent)
{
        child->parent = parent;
}


struct device *
device_parent_get(struct device *child)
{
        return child->parent;
}


void
device_bus_set(struct device *device, struct bus *bus)
{
        device->bus = bus;
}


void
device_name_set(struct device *device, const char *name)
{
        free(device->name);
        device->name = strdup(name);
}


struct node *
device_node_get(struct device *device)
{
        return device->node;
}


void
device_node_set(struct device *device, unsigned int node_id)
{
        if (node_id >= nodes_count) {
                print("device: unknown node id %d for %s, setting 0\n", node_id, device->name);
                node_id = 0;
        }
        device->node = &nodes[node_id];
}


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


void
device_iommu_group_set(struct device *device, struct iommu_group *iommu_group)
{
        device->iommu_group = iommu_group;
        spinlock(&iommu_group->lock);
        iommu_group->devices_nr++;
        dlist_add_tail(&iommu_group->devices, &device->iommu_group_node);
        spinunlock(&iommu_group->lock);
}


struct iommu_group *
device_iommu_group_get(struct device *device)
{
        return device->iommu_group;
}


/*
 * Assumes @device->bus.lock is taken.
 * The reason for this is because usually, during device initialization,
 * it is necessary to block the bus in order to not conflict with hotplug
 * and possibly other concurrent enumerations.
 */
void
device_insert(struct device *device)
{
        struct bus *bus = device->bus;
        struct device *parent = device->parent;

        if (parent) {
                spinlock(&parent->lock);
                dlist_add_tail(&parent->children_node, &device->siblings_node);
                spinunlock(&parent->lock);
        }

        dlist_add_tail(&bus->devices, &device->bus_node);
        
        return;
}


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


void
device_subsys_init(void)
{

}

