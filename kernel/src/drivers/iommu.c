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
#include <lib/print.h>
#include <drivers/iommu.h>
#include <drivers/pci/pci.h>
#include <panic.h>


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


bool
iommu_group_p2p_resource_match(struct iommu_group *group, enum IOMMUGroupResourceType type, paddr_t start)
{
        struct iommu_group_resource *res;

        for_each_dlist_entry(&group->p2p_resources, res_) {
                res = dlist_entry(res_, struct iommu_group_resource, node);
                if (res->type == type && res->start == start) {
                        return true;
                }
        }

        return false;
}


/**
 * Create a DMA domain. Use {@link iommu_dma_domain_group_add} to associate
 * IOMMU groups with this domain, and {@link iommu_dma_domain_group_del} to
 * disassociate them.
 * @param type type of the DMA domain
 * @param flags flags, depend on the DMA domain
 * @param iommu the IOMMU to which to associate the DMA domain
 * @return A pointer to the DMA domain, or {@code -ERROR_INVALID_VALUE} if the IOMMU does
 * not support the {@code type} - {@code flags} combination, {@code -ERROR_OUT_OF_MEMORY} if
 * could not allocate the DMA domain, any error code if {@link iommu_ops.dma_domain_init} fails.
 */
struct iommu_dma_domain *
iommu_dma_domain_create(enum IOMMUDMADomainType type, unsigned int flags, struct iommu *iommu)
{
        struct iommu_dma_domain *dma_domain;
        int err;

        if (!iommu->ops->dma_domain_supported(iommu, type, flags)) {
                return ERR_PTR(-ERROR_INVALID_VALUE);
        }

        dma_domain = malloc(sizeof(struct iommu_dma_domain), OBJECT_ALLOC_ZERO);
        if (!dma_domain) {
                return ERR_PTR(-ERROR_OUT_OF_MEMORY);
        }
        
        dma_domain->type = type;
        dma_domain->flags = flags;
        dma_domain->iommu = iommu;
        dlist_init(&dma_domain->iommu_groups);
        mutex_init(&dma_domain->mutex);

        if ((err = iommu->ops->dma_domain_init(dma_domain))) {
                free(dma_domain);
                return ERR_PTR(err);
        }

        return dma_domain;
}


/**
 * Add an IOMMU group to an IOMMU domain.
 * @param dma_domain the IOMMU DMA domain
 * @param group the IOMMU group
 * 
 * @return 0 on success, otherwise, error code.
 */
int
iommu_dma_domain_group_add(struct iommu_dma_domain *dma_domain, struct iommu_group *group)
{
        int err;

        if (dma_domain->iommu != group->iommu || group->dma_domain) {
                return -ERROR_INVALID_VALUE;
        }

        mutex_lock(&dma_domain->mutex, false);
        switch (dma_domain->type) {
                case IOMMU_DMA_DOMAIN_PASSTHROUGH:
                        err = dma_domain->ops->dma_domain_passthrough_group_add(
                                dma_domain, group
                        );
                        break;
                case IOMMU_DMA_DOMAIN_TRANSLATED:
                        err = dma_domain->ops->dma_domain_translated_group_add(
                                dma_domain, group
                        );
                        break;
                case IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED:
                        err = dma_domain->ops->dma_domain_double_translated_group_add(
                                dma_domain, group
                        );
                        break;
                default:
                        panic("iommu: invalid type %u\n", dma_domain->type);
        }
        if (!err) {
                group->dma_domain = dma_domain;
                dlist_add_tail(&dma_domain->iommu_groups, &group->dma_domain_node);
        }
        mutex_unlock(&dma_domain->mutex);

        return err;
}


/**
 * Remove an IOMMU group from its IOMMU domain.
 * @param group the IOMMU group
 * @return 0 on success, error code on failure
 */
int
iommu_dma_domain_group_del(struct iommu_group *group)
{
        struct iommu_dma_domain *dma_domain = group->dma_domain;
        int err;

        if (!dma_domain) {
                return -ERROR_INVALID_VALUE;
        }

        mutex_lock(&dma_domain->mutex, false);
        switch (dma_domain->type) {
                case IOMMU_DMA_DOMAIN_PASSTHROUGH:
                        err = dma_domain->ops->dma_domain_passthrough_group_del(
                                dma_domain, group
                        );
                        break;
                case IOMMU_DMA_DOMAIN_TRANSLATED:
                        err = dma_domain->ops->dma_domain_translated_group_del(
                                dma_domain, group
                        );
                        break;
                case IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED:
                        err = dma_domain->ops->dma_domain_double_translated_group_del(
                                dma_domain, group
                        );
                        break;
                default:
                        panic("iommu: invalid type %u\n", dma_domain->type);
        }
        if (!err) {
                group->dma_domain = nullptr;
                dlist_del(&group->dma_domain_node);
        }
        mutex_unlock(&dma_domain->mutex);

        return err;
}


/**
 * Destroy an IOMMU DMA domain. The caller is responsible for making sure
 * there's no IOMMU groups in the domain, and that it won't be used anymore.
 * @param dma_domain the IOMMU DMA domain
 */
void
iommu_dma_domain_destroy(struct iommu_dma_domain *dma_domain)
{
        if (!dlist_empty(&dma_domain->iommu_groups)) {
                panic("iommu: DMA domain is not empty\n");
        }

        dma_domain->iommu->ops->dma_domain_destroy(dma_domain);
        free(dma_domain);
}


/**
 * (For passthrough domains) Restrict access to memory for devices in the domain.
 * @param dma_domain The DMA domain
 * @return 0 on success, error code on failure
 */
int
iommu_dma_domain_passthrough_restrict(struct iommu_dma_domain *dma_domain)
{
        int err;

        if (dma_domain->type != IOMMU_DMA_DOMAIN_PASSTHROUGH) {
                return -ERROR_INVALID_VALUE;
        }

        mutex_lock(&dma_domain->mutex, false);
        
        if (dma_domain->flags & IOMMU_DMA_DOMAIN_PASSTHROUGH_RESTRICTED) {
                mutex_unlock(&dma_domain->mutex);
                return 0;
        }

        dma_domain->flags |= IOMMU_DMA_DOMAIN_PASSTHROUGH_RESTRICTED;
        err = dma_domain->ops->dma_domain_passthrough_restrict(dma_domain);
        if (err) {
                dma_domain->flags &= ~IOMMU_DMA_DOMAIN_PASSTHROUGH_RESTRICTED;
        }

        mutex_unlock(&dma_domain->mutex);

        return err;
}


/**
 * (For passthrough domains) Allow access to memory for devices in the domain.
 * @param dma_domain The DMA domain
 * @return 0 on success, error code on failure
 */
int
iommu_dma_domain_passthrough_unrestrict(struct iommu_dma_domain *dma_domain)
{
        int err;

        if (dma_domain->type != IOMMU_DMA_DOMAIN_PASSTHROUGH) {
                return -ERROR_INVALID_VALUE;
        }

        mutex_lock(&dma_domain->mutex, false);

        if (!(dma_domain->flags & IOMMU_DMA_DOMAIN_PASSTHROUGH_RESTRICTED)) {
                mutex_unlock(&dma_domain->mutex);
                return 0;
        }

        dma_domain->flags &= ~IOMMU_DMA_DOMAIN_PASSTHROUGH_RESTRICTED;
        err = dma_domain->ops->dma_domain_passthrough_unrestrict(dma_domain);
        if (err) {
                dma_domain->flags |= IOMMU_DMA_DOMAIN_PASSTHROUGH_RESTRICTED;
        }

        mutex_unlock(&dma_domain->mutex);

        return err;
}


/**
 * (For translated domains) Map a range of Device Physical Addresses to a range
 * of System Physical Addresses.
 * @param dma_domain The DMA domain
 * @param dpstart Start of the Device Physical Address range
 * @param pstart Start of the Physical Address range
 * @param read Whether reads are allowed
 * @param write Whether writes are allowed
 * @param huge If true, map a huge page. {@link dpstart} and {@link pstart} must
 * be huge page aligned. Otherwise, map a regular page.
 * @return 0 on success, error code on failure
 */
int 
iommu_dma_domain_translated_map(struct iommu_dma_domain *dma_domain,
                                unsigned long long dpstart, paddr_t pstart,
                                bool read, bool write, bool huge)
{
        int err;

        if (dma_domain->type != IOMMU_DMA_DOMAIN_TRANSLATED) {
                return -ERROR_INVALID_VALUE;
        }

        mutex_lock(&dma_domain->mutex, false);
        err = dma_domain->ops->dma_domain_translated_map(dma_domain,
                        dpstart, pstart, read, write, huge);
        mutex_unlock(&dma_domain->mutex);

        return err;
}


/**
 * (For translated domains) Unmap a range of Device Physical Addresses. The IOMMU's
 * TLB and the remote IOTLBs, if any, will be flushed for the specified range.
 * NOTE: the range of unmap must span previous maps. If huge pages were previously
 * mapped, and the unmap range does not fully contain the huge page range, the
 * IOMMU implementation won't split the map.
 * @param dma_domain The DMA domain
 * @param dpstart Start of the Device Physical Address range
 * @param size Size of the range
 * @return 0 on success, error code on failure
 */
int
iommu_dma_domain_translated_unmap(struct iommu_dma_domain *dma_domain,
                                  unsigned long long dpstart, size_t size)
{
        int err;

        if (dma_domain->type != IOMMU_DMA_DOMAIN_TRANSLATED) {
                return -ERROR_INVALID_VALUE;
        }

        mutex_lock(&dma_domain->mutex, false);
        err = dma_domain->ops->dma_domain_translated_unmap(dma_domain,
                        dpstart, size);
        mutex_unlock(&dma_domain->mutex);

        return err;
}


/**
 * (For doubly translated domains) Map a range of Device Physical Addresses to a range
 * of System Physical Addresses.
 * @param dma_domain The DMA domain
 * @param dpstart Start of the Device Physical Address range
 * @param pstart Start of the Physical Address range
 * @param read Whether reads are allowed
 * @param write Whether writes are allowed
 * @param huge If true, map a huge page. {@link dpstart} and {@link pstart} must
 * be huge page aligned. Otherwise, map a regular page.
 * @return 0 on success, error code on failure
 */
int
iommu_dma_domain_double_translated_map(struct iommu_dma_domain *dma_domain,
                                       unsigned long long dpstart, paddr_t pstart,
                                       bool read, bool write, bool huge)
{
        int err;

        if (dma_domain->type != IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED) {
                return -ERROR_INVALID_VALUE;
        }

        mutex_lock(&dma_domain->mutex, false);
        err = dma_domain->ops->dma_domain_double_translated_map(dma_domain,
                        dpstart, pstart, read, write, huge);
        mutex_unlock(&dma_domain->mutex);

        return err;
}


/**
 * (For doubly translated domains) Unmap a range of Device Physical Addresses. The IOMMU's
 * TLB and the remote IOTLBs, if any, will be flushed for the specified range.
 * NOTE: the range of unmap must span previous maps. If huge pages were previously
 * mapped, and the unmap range does not fully contain the huge page range, the
 * IOMMU implementation won't split the map.
 * @param dma_domain The DMA domain
 * @param dpstart Start of the Device Physical Address range
 * @param size Size of the range
 * @return 0 on success, error code on failure
 */
int
iommu_dma_domain_double_translated_unmap(struct iommu_dma_domain *dma_domain,
                                         unsigned long long dpstart, size_t size)
{
        int err;

        if (dma_domain->type != IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED) {
                return -ERROR_INVALID_VALUE;
        }

        mutex_lock(&dma_domain->mutex, false);
        err = dma_domain->ops->dma_domain_double_translated_unmap(dma_domain,
                                                dpstart, size);
        mutex_unlock(&dma_domain->mutex);

        return err;
}


/**
 * (For doubly translated domains) Set up whether to do passthrough for
 * Device Physical Addresses to System Physical Addresses. Maps won't be lost.
 * @param dma_domain the IOMMU DMA domain
 * @param passthrough Whether to passthrough or not.
 * @param restricted If {@link passthrough} is true, do not allow reads not writes
 * @return 0 on success, error code on failure
 */
int
iommu_dma_domain_double_translated_passthrough(struct iommu_dma_domain *dma_domain,
                                               bool passthrough, bool restricted)
{
        int err;

        if (dma_domain->type != IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED) {
                return -ERROR_INVALID_VALUE;
        }

        mutex_lock(&dma_domain->mutex, false);
        err = dma_domain->ops->dma_domain_double_translated_passthrough(dma_domain,
                                                passthrough, restricted);
        if (!err) {
                dma_domain->flags &= ~(IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED_PASSTHROUGH
                                       | IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED_RESTRICTED);
                if (passthrough) {
                        dma_domain->flags |= IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED_PASSTHROUGH;
                        if (restricted) {
                                dma_domain->flags |= IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED_RESTRICTED;
                        }
                }
        }
        mutex_unlock(&dma_domain->mutex);

        return err;  
}


/**
 * (For doubly translated domains) Set a page directory for a given PASID.
 * @param dma_domain the IOMMU DMA domain
 * @param pasid the PASID
 * @param page_directory the page directory root
 * @return 0 on success, error code on failure
 */
int
iommu_dma_domain_double_translated_pasid_page_directory_set(
        struct iommu_dma_domain *dma_domain, unsigned int pasid, paddr_t page_directory
)
{
        int err;

        if (dma_domain->type != IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED) {
                return -ERROR_INVALID_VALUE;
        }

        if (pasid > dma_domain->iommu->pasid_max) {
                return -ERROR_INVALID_VALUE;
        }

        mutex_lock(&dma_domain->mutex, false);
        err = dma_domain->ops->dma_domain_double_translated_pasid_page_directory_set(dma_domain,
                        pasid, page_directory);
        mutex_unlock(&dma_domain->mutex);

        return err;
}


/**
 * (For doubly translated domains) Remove a page directory for a given PASID.
 * @param dma_domain the IOMMU DMA domain
 * @param pasid the PASID
 * @return 0 on success, error code on failure
 */
int
iommu_dma_domain_double_translated_pasid_page_directory_remove(
        struct iommu_dma_domain *dma_domain, unsigned int pasid
)
{
        int err;

        if (dma_domain->type != IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED) {
                return -ERROR_INVALID_VALUE;
        }

        if (pasid > dma_domain->iommu->pasid_max) {
                return -ERROR_INVALID_VALUE;
        }

        mutex_lock(&dma_domain->mutex, false);
        err = dma_domain->ops->dma_domain_double_translated_pasid_page_directory_remove(dma_domain,
                        pasid);
        mutex_unlock(&dma_domain->mutex);

        return err;
}


/**
 * (For doubly translated domains) Flush a range of Device Virtual Addresses.
 * @param dma_domain the IOMMU DMA domain
 * @param pasid the PASID
 * @param dvstart start of the DVA range
 * @param size size of the DVA range
 * @param invalidate_directories whether to invalidate upper-level page tables
 * @return 0 on success, error code on failure
 */
int
iommu_dma_domain_double_translated_flush(struct iommu_dma_domain *dma_domain,
                                         unsigned int pasid, unsigned long long dvstart,
                                         size_t size, bool invalidate_directories)
{
        int err;

        if (dma_domain->type != IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED) {
                return -ERROR_INVALID_VALUE;
        }

        if (pasid > dma_domain->iommu->pasid_max) {
                return -ERROR_INVALID_VALUE;
        }

        mutex_lock(&dma_domain->mutex, false);
        err = dma_domain->ops->dma_domain_double_translated_flush(dma_domain,
                        pasid, dvstart, size, invalidate_directories);
        mutex_unlock(&dma_domain->mutex);

        return err;
}

