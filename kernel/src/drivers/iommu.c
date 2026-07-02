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


#include <lib/lists.h>
#include <drivers/iommu.h>
#include <drivers/pci/pci.h>


static struct dlist_node iommu_list;



void
iommu_register(struct iommu *iommu)
{
        dlist_add_tail(&iommu_list, &iommu->node);
}


struct iommu *
iommu_for_device(struct device *device)
{
        struct iommu *iommu;
        for_each_dlist_entry(&iommu_list, iommu_) {
                iommu = dlist_entry(iommu_, struct iommu, node);
                if (iommu->ops->device_check(iommu, device) == 0) {
                        return iommu;
                }
        }

        return nullptr;
}


void
iommu_devices_setup(void)
{
        struct device *device;
        struct iommu_group *iommu_group;
        struct iommu *iommu;
        struct bus *buses[] = { &pci_bus , nullptr }, **busptr = buses, *bus;

        while ((bus = *busptr++)) {
                bus_lock(bus);

                for_each_bus_device(bus, device_) {
                        device = dlist_entry(device_, struct device, bus_node);
                        iommu_group = device->iommu_group;
                        if (!iommu_group) {
                                continue;
                        }

                        iommu = iommu_group->iommu;
                        if (!iommu->initialized) {
                                continue;
                        }

                        if (!iommu_group->iommu_private_initialized) {
                                if (iommu->ops->group_setup(iommu_group) == 0) {
                                        iommu_group->iommu_private_initialized = true;
                                }
                        }

                        if (iommu_group->iommu_private_initialized) {
                                if (iommu->ops->device_setup(device) == 0) {
                                        device->iommu_private_initialized = true;
                                }
                        }
                }

                bus_unlock(bus);
        }
}


void
iommu_init(void)
{
        dlist_init(&iommu_list);
}


struct iommu_group *
iommu_group_alloc(void)
{
        struct iommu_group *ret = malloc(sizeof(struct iommu_group), OBJECT_ALLOC_NO_FAIL | OBJECT_ALLOC_ZERO);
        spinlock_init(&ret->lock);
        dlist_init(&ret->p2p_resources);
        dlist_init(&ret->devices);
        return ret;
}


void
iommu_group_p2p_resource_add(struct iommu_group *group, enum IOMMUGroupResourceType type, paddr_t start, paddr_t end)
{
        struct iommu_group_resource *res = malloc(sizeof(struct iommu_group_resource), OBJECT_ALLOC_NO_FAIL | OBJECT_ALLOC_ZERO);
        res->type = type;
        res->start = start;
        res->end = end;
        dlist_add_tail(&group->p2p_resources, &res->node);
}


void
iommu_group_p2p_resource_del(struct iommu_group *group, enum IOMMUGroupResourceType type, paddr_t start, paddr_t end)
{
        struct iommu_group_resource *res;

        for_each_dlist_entry(&group->p2p_resources, res_) {
                res = dlist_entry(res_, struct iommu_group_resource, node);
                if (res->type == type && res->start == start && res->end == end) {
                        dlist_del(&res->node);
                        return;
                }
        }
}

