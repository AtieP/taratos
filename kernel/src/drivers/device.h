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


#include <lib/lists.h>
#include <lib/mutex.h>
#include <lib/refcount.h>
#include <drivers/bus.h>
#include <drivers/iommu.h>


/** Device is bound to a driver */
#define DEVICE_FLAG_BOUND (1 << 0)

/** Device is assigned to a virtual machine */
#define DEVICE_FLAG_VM_ASSIGNED (1 << 1)

/** Device cannot be hotunplugged */
#define DEVICE_FLAG_NOT_HOTUNPLUGGABLE (1 << 2)

/** Device cannot be removed under these circumstances */
#define DEVICE_FLAGS_NOT_REMOVABLE (DEVICE_FLAG_BOUND | DEVICE_FLAG_VM_ASSIGNED \
                                    | DEVICE_FLAG_NOT_HOTUNPLUGGABLE)


struct device {
        spinlock_t lock;
        char *name;

        refcount_t refcount;

        struct bus *bus;
        struct device *parent;
        struct driver *driver;
        struct node *node;

        struct dlist_node bus_node;
        struct dlist_node children;
        struct dlist_node siblings_node;
        struct dlist_node devices_node;
        struct dlist_node driver_node;
        struct dlist_node iommu_group_node;

        struct iommu_group *iommu_group;

        bool iommu_private_initialized;
        void *iommu_private_data;

        unsigned int flags;

        void *bus_data;
};


void device_subsys_init(void);

void device_init(struct device *device);
struct device *device_alloc(void);
void device_parent_set(struct device *child, struct device *parent);
struct device *device_parent_get(struct device *child);
void device_bus_set(struct device *device, struct bus *bus);
struct node *device_node_get(struct device *device);
void device_name_set(struct device *device, const char *s);
void device_node_set(struct device *device, unsigned int node_id);
void device_node_set_by_hwid(struct device *device, u32 hw_node_id);
void device_driver_set(struct device *device, struct driver *driver);
void device_iommu_group_set(struct device *device, struct iommu_group *iommu_group);
struct iommu_group *device_iommu_group_get(struct device *device);

void device_insert(struct device *device);
void device_remove(struct device *device);

bool device_hotunpluggable(struct device *device);

#define for_each_device_child(device, child) for_each_dlist_entry(&(device)->children, child)

