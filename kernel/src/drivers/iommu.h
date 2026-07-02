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


#include <drivers/device.h>

/*
 * SPA: System Physical Address
 * GPA: Guest Physical Address
 * GVA: Guest Virtual Address
 */

struct iommu;
struct iommu_group;
struct iommu_dma_domain;
enum IOMMUDMADomainType;
struct iommu_ops {
        /* Must return -ERROR_INVALID_VALUE if device does not belong to IOMMU. */
        int (*device_check)(struct iommu *iommu, struct device *device);

        int (*device_setup)(struct device *device);
        int (*group_setup)(struct iommu_group *group);

        int (*dma_domain_supported)(struct iommu *iommu, enum IOMMUDMADomainType type,
                                    unsigned int flags);
        int (*dma_domain_init)(struct iommu_dma_domain *dma_domain);
};


struct iommu {
        const char *name;
        struct iommu_ops *ops;
        void *private_data;

        /*
         * When initialized = true, the IOMMU is ready to set up groups and
         * devices, Otherwise, those will be initialized by the device layer,
         * but their real initialization by their IOMMU driver will be deferred
         * for later.
         */
        bool initialized;

        struct dlist_node node;
};


void iommu_init(void);
void iommu_register(struct iommu *iommu);

struct iommu *iommu_for_device(struct device *device);

void iommu_devices_setup(void);


/*
 * An IOMMU group is a set of devices that can do P2P transactions, bypassing
 * completely the IOMMU.
 */
struct iommu_group {
        spinlock_t lock;

        unsigned int n; /* For display and debugging purposes */
        unsigned int devices_nr;

        struct iommu *iommu;

        struct dlist_node devices;
        struct dlist_node p2p_resources;

        bool iommu_private_initialized;
        void *iommu_private_data;
};


struct iommu_group *iommu_group_alloc(void);


enum IOMMUGroupResourceType {
        IOMMU_GROUP_RESOURCE_IO,
        IOMMU_GROUP_RESOURCE_MEM
};


struct iommu_group_resource {
        enum IOMMUGroupResourceType type;
        paddr_t start, end;
        struct dlist_node node;
};


void iommu_group_p2p_resource_add(struct iommu_group *group, enum IOMMUGroupResourceType type, paddr_t start, paddr_t end);
void iommu_group_p2p_resource_del(struct iommu_group *group, enum IOMMUGroupResourceType type, paddr_t start, paddr_t end);


/*
 * An IOMMU DMA domain is a set of IOMMU groups that share the same DMA memory
 * translations.
 * 
 * IOMMU_DMA_DOMAIN_PASSTHROUGH: device physical address == system physical address
 * IOMMU_DMA_DOMAIN_TRANSLATED: device physical address is translated to a system physical address
 * IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED: address of a device memory request that includes a PASID
 *                                     is treated as a device virtual address, will be translated
 *                                     to a device physical address using supplied CPU page tables
 *                                     and then to a system physical address using the IOMMU page tables
 */

enum IOMMUDMADomainType {
        IOMMU_DMA_DOMAIN_PASSTHROUGH,
        IOMMU_DMA_DOMAIN_TRANSLATED,
        IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED
};


#define IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED_NO_PASID_AS_PASID_0


struct iommu_dma_domain_ops;
struct iommu_dma_domain {
        enum IOMMUDMADomainType type;
        unsigned int flags;
        struct iommu *iommu;
        struct dlist_node iommu_groups;

        struct iommu_dma_domain_ops *ops;
        void *iommu_private_data;
};


struct iommu_dma_domain_ops {
        union {
                struct {
                        int (*dma_domain_passthrough_restrict)(struct iommu_dma_domain *dma_domain);
                        int (*dma_domain_passthrough_unrestrict)(struct iommu_dma_domain *dma_domain);
                };
                struct {
                        int (*dma_domain_translated_map)(struct iommu_dma_domain *dma_domain,
                                                         unsigned long long dpstart, unsigned long long dpend,
                                                         paddr_t pstart);
                        int (*dma_domain_translated_unmap)(struct iommu_dma_domain *dma_domain,
                                                           unsigned long long dpstart, unsigned long long dpend);
                };
                struct {
                        int (*dma_domain_double_translated_map)(struct iommu_dma_domain *dma_domain,
                                                                unsigned long long dpstart, unsigned long long dpend,
                                                                paddr_t pstart);
                        int (*dma_domain_double_translated_unmap)(struct iommu_dma_domain *dma_domain,
                                                                  unsigned long long dpstart, unsigned long long dpend,
                                                                  paddr_t pstart);
                        int (*dma_domain_double_translated_pasid_page_directory_set)(struct iommu_dma_domain *dma_domain,
                                                                                     unsigned int pasid_max,
                                                                                     paddr_t page_directory);      
                };
        };
};


struct iommu_device_context {
        void *private_data;
};