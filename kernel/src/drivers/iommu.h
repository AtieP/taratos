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
        /**
         * Check whether the device belongs to the IOMMU. The implementation
         * can use {@link device.bus} to match the device to a bus.
         * @param iommu the IOMMU
         * @param device The device
         * @return 0 if match
         */
        int (*device_check)(struct iommu *iommu, struct device *device);

        /**
         * Set up a device. If the IOMMU group already belongs to an IOMMU
         * domain, the device's settings must reflect it.
         * @param device the device
         * @return 0 on success, error code on failure
         */
        int (*device_setup)(struct device *device);

        /**
         * Set up an IOMMU group.
         * @param group the IOMMU group
         * @return 0 on success, error code on failure
         */
        int (*group_setup)(struct iommu_group *group);

        /**
         * Remove a device because of hotplug.
         * @param device the device
         */
        void (*device_remove)(struct device *device);

        /**
         * Remove a group, because all the devices have been
         * removed due to hotunplug.
         * @param group the IOMMU group
         */
        void (*group_remove)(struct device *device);

        /**
         * @param iommu the IOMMU
         * @param type the DMA domain type
         * @param flags the DMA domain flags
         * @return {@code true} if the DMA domain is supported, {@code false} otherwise
         */
        bool (*dma_domain_supported)(struct iommu *iommu, enum IOMMUDMADomainType type,
                                    unsigned int flags);

        /**
         * Initialize the DMA domain. The IOMMU implementation must set
         * {@link iommu_dma_domain.ops}.
         * @param dma_domain the DMA domain
         * @return 0 on success, error code on failure
         */
        int (*dma_domain_init)(struct iommu_dma_domain *dma_domain);

        /**
         * Destroy the DMA domain.
         * @param dma_domain the DMA domain
         */
        int (*dma_domain_destroy)(struct iommu_dma_domain *dma_domain);
};


/**
 * Represents an IOMMU.
 */
struct iommu {
        /** Name of the IOMMU */
        const char *name;
        /** Operations of the IOMMU. All must be non-null. */
        struct iommu_ops *ops;

        /** Private data of the IOMMU. */
        void *private_data;

        /**
         * When initialized = true, the IOMMU is ready to set up groups and
         * devices, Otherwise, those will be initialized by the device layer,
         * but their real initialization by their IOMMU driver will be deferred
         * for later.
         */
        bool initialized;

        /** Maximum Device Physical Address bits */
        unsigned int dpa_bits;

        /** Maximum Device Virtual Address bits */
        unsigned int dva_bits;

        /** Maximum PASIDs suported */
        unsigned int pasid_max;

        struct dlist_node node;
};


void iommu_init(void);
void iommu_register(struct iommu *iommu);

struct iommu *iommu_for_device(struct device *device);

void iommu_devices_setup(void);


/**
 * An IOMMU group is a set of devices that can do P2P transactions or have
 * their device IDs aliased, individually bypassing completely the IOMMU.
 */
struct iommu_dma_domain;
struct iommu_group {
        spinlock_t lock;

        unsigned int n;
        unsigned int devices_nr;

        struct iommu *iommu;

        struct dlist_node devices;
        struct dlist_node p2p_resources;
        struct dlist_node dma_domain_node;

        bool iommu_private_initialized;
        void *iommu_private_data;

        struct iommu_dma_domain *dma_domain;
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
bool iommu_group_p2p_resource_match(struct iommu_group *group, enum IOMMUGroupResourceType type, paddr_t start);

/**
 * An IOMMU DMA domain is a set of IOMMU groups that share the same DMA memory
 * translations.
 *
 * IOMMU_DMA_DOMAIN_PASSTHROUGH: device physical address == system physical address
 *
 * IOMMU_DMA_DOMAIN_TRANSLATED: device physical address is translated to a system physical address
 *
 * IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED: address of a device memory request that includes a PASID
 *                                     is treated as a device virtual address, will be translated
 *                                     to a device physical address using supplied CPU page tables
 *                                     and then to a system physical address using the IOMMU page tables.
 *                                     If the IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED_NO_PASID_AS_PASID_0
 *                                     flag is set, the IOMMU can treat the lack of a PASID
 *                                     as PASID = 0.
 */
enum IOMMUDMADomainType {
        IOMMU_DMA_DOMAIN_PASSTHROUGH,
        IOMMU_DMA_DOMAIN_TRANSLATED,
        IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED
};


/** (Passthrough domains only) DMA domain is restricted */
#define IOMMU_DMA_DOMAIN_PASSTHROUGH_RESTRICTED (1 << 0)

/** (Double translated domains only) Passthrough mode, DPA = SPA */
#define IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED_PASSTHROUGH         (1 << 0)
/** (Double translated domains only) Restricted mode in passthrough (no reads or writes) */
#define IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED_RESTRICTED          (1 << 1)
/** (Double translated domains only) Treat no PASID as PASID = 0 */
#define IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED_NO_PASID_AS_PASID_0 (1 << 2)

struct iommu_dma_domain_ops;
struct iommu_dma_domain {
        /** Type of the domain */
        enum IOMMUDMADomainType type;
        /** Flags of the domain */
        unsigned int flags;

        /** IOMMU of the domain */
        struct iommu *iommu;
        struct dlist_node iommu_groups;

        struct mutex mutex;

        /** Operations of the domain */
        struct iommu_dma_domain_ops *ops;

        /** Private data for the IOMMU implementation */
        void *iommu_private_data;
};


struct iommu_dma_domain *iommu_dma_domain_create(enum IOMMUDMADomainType type, unsigned int flags,
                                                struct iommu *iommu);
int iommu_dma_domain_group_add(struct iommu_dma_domain *dma_domain, struct iommu_group *group);
int iommu_dma_domain_group_del(struct iommu_group *group);
void iommu_dma_domain_destroy(struct iommu_dma_domain *dma_domain);


/** IOMMU DMA domain operations */
struct iommu_dma_domain_ops {
        union {
                struct {
                        /**
                         * (For passthrough DMA domains) Add the group into the domain.
                         * @param dma_domain the IOMMU DMA domain
                         * @param group the IOMMU group
                         * @return 0 on success, error code on failure
                         */
                        int (*dma_domain_passthrough_group_add)(struct iommu_dma_domain *dma_domain,
                                                                struct iommu_group *group);
                        /**
                         * (For passthrough DMA domains) Remove the group from the domain.
                         * @param dma_domain the IOMMU DMA domain
                         * @param group the IOMMU group
                         * @return 0 on success, error code on failure
                         */
                        int (*dma_domain_passthrough_group_del)(struct iommu_dma_domain *dma_domain,
                                                                struct iommu_group *group);
                        /**
                         * (For passthrough DMA domains) Disallow reads and writes
                         * from and to memory for the devices in the domain.
                         * @param dma_domain The DMA domain
                         * @return 0 on success, error code on failure
                         */
                        int (*dma_domain_passthrough_restrict)(struct iommu_dma_domain *dma_domain);
                        /**
                         * (For passthrough DMA domains) Allow reads and writes
                         * from and to memory for the devices in the domain.
                         * @param dma_domain The DMA domain
                         * @return 0 on success, error code on failure
                         */
                        int (*dma_domain_passthrough_unrestrict)(struct iommu_dma_domain *dma_domain);
                };
                struct {
                        /**
                         * (For translated DMA domains) Add the group into the domain.
                         * @param dma_domain the IOMMU DMA domain
                         * @param group the IOMMU group
                         * @return 0 on success, error code on failure
                         */
                        int (*dma_domain_translated_group_add)(struct iommu_dma_domain *dma_domain,
                                                                struct iommu_group *group);
                        /**
                         * (For translated DMA domains) Remove the group from the domain.
                         * @param dma_domain the IOMMU DMA domain
                         * @param group the IOMMU group
                         * @return 0 on success, error code on failure
                         */
                        int (*dma_domain_translated_group_del)(struct iommu_dma_domain *dma_domain,
                                                                struct iommu_group *group);
                        /**
                         * (For translated DMA domains) Set up a Device Physical Address
                         * to System Physical Address translation. Caller must make sure
                         * there is no overlapping with previously mapped ranges.
                         * @param dma_domain the IOMMU DMA domain
                         * @param dpstart Start of device physical address
                         * @param pstart Start of system physical address
                         * @param read Page is readable
                         * @param write Page is writable
                         * @param huge If true, map a huge page, otherwise, map a normal page
                         * @return 0 on success, error code on failure
                         */
                        int (*dma_domain_translated_map)(struct iommu_dma_domain *dma_domain,
                                                         unsigned long long dpstart, paddr_t pstart,
                                                         bool read, bool write, bool huge);
                        /**
                         * (For translated DMA domains) Remove a Device Physical Address
                         * translation range.
                         * @param dma_domain the IOMMU DMA domain
                         * @param dpstart Start of device physical address
                         * @param size Size of the region
                         * @return 0 on success, error code on failure
                         */
                        int (*dma_domain_translated_unmap)(struct iommu_dma_domain *dma_domain,
                                                           unsigned long long dpstart, size_t size);
                };
                struct {
                        /**
                         * (For double translated DMA domains) Add the group into the domain.
                         * @param dma_domain the IOMMU DMA domain
                         * @param group the IOMMU group
                         * @return 0 on success, error code on failure
                         */
                        int (*dma_domain_double_translated_group_add)(struct iommu_dma_domain *dma_domain,
                                                                      struct iommu_group *group);
                        /**
                         * (For double translated DMA domains) Remove the group from the domain.
                         * @param dma_domain the IOMMU DMA domain
                         * @param group the IOMMU group
                         * @return 0 on success, error code on failure
                         */
                        int (*dma_domain_double_translated_group_del)(struct iommu_dma_domain *dma_domain,
                                                                      struct iommu_group *group);
                        /**
                         * (For double translated DMA domains) Set up a Device Physical Address
                         * to System Physical Address translation. Caller must make sure
                         * there is no overlapping with previously mapped ranges.
                         * @param dma_domain the IOMMU DMA domain
                         * @param dpstart Start of device physical address
                         * @param pstart Start of system physical address
                         * @param read Page is readable
                         * @param write Page is writable
                         * @param huge If true, map a huge page, otherwise, map a normal page
                         * @return 0 on success, error code on failure
                         */
                        int (*dma_domain_double_translated_map)(struct iommu_dma_domain *dma_domain,
                                                         unsigned long long dpstart, paddr_t pstart,
                                                         bool read, bool write, bool huge);
                        /**
                         * (For double translated DMA domains) Remove a Device Physical Address
                         * translation range.
                         * @param dma_domain the IOMMU DMA domain
                         * @param dpstart Start of device physical address
                         * @param size Size of the region
                         * @return 0 on success, error code on failure
                         */
                        int (*dma_domain_double_translated_unmap)(struct iommu_dma_domain *dma_domain,
                                                                  unsigned long long dpstart, size_t size);
                        /**
                         * (For double translated DMA domains) Set up the passthrough settings.
                         * @param dma_domain the IOMMU DMA domain
                         * @param passthrough if true, set up DPA = SPA, otherwise, use
                         *                    the maps
                         * @param restricted if true and {@link passthrough is true},
                         *                   read and write is not allowed, otherwise, both are allowed
                         * @return 0 on success, error code on failure
                         */
                        int (*dma_domain_double_translated_passthrough)(struct iommu_dma_domain *dma_domain,
                                                                        bool passthrough, bool restricted);
                        /**
                         * (For double translated DMA domains) Set up a CPU
                         * page directory for a PASID.
                         * @param dma_domain the IOMMU DMA domain
                         * @param pasid the PASID
                         * @param page_directory the page directory
                         * @return 0 on success, error code on failure
                         */
                        int (*dma_domain_double_translated_pasid_page_directory_set)(struct iommu_dma_domain *dma_domain,
                                                                                     unsigned int pasid,
                                                                                     paddr_t page_directory);
                        /**
                         * (For double translated DMA domains) Remove a CPU
                         * page directory for a pasid.
                         * @param dma_domain the IOMMU DMA domain
                         * @param pasid the PASID
                         * @return 0 on success, error code on failure
                         */
                        int (*dma_domain_double_translated_pasid_page_directory_remove)(struct iommu_dma_domain *dma_domain,
                                                                                        unsigned int pasid);
                        /**
                         * (For double translated DMA domains) Flush a range
                         * of Device Virtual Addresses.
                         * @param dma_domain the IOMMU DMA domain
                         * @param pasid the PASID
                         * @param dvstart start of the DVA range
                         * @param size size of the range
                         * @param invalidate_directories whether to invalidate directories
                         * @return 0 on success, error code on failure
                         */
                        int (*dma_domain_double_translated_flush)(struct iommu_dma_domain *dma_domain,
                                                                  unsigned int pasid,
                                                                  unsigned long long dvstart, size_t size,
                                                                  bool invalidate_directories);
                };
        };
};


int iommu_dma_domain_passthrough_restrict(struct iommu_dma_domain *dma_domain);
int iommu_dma_domain_passthrough_unrestrict(struct iommu_dma_domain *dma_domain);

int iommu_dma_domain_translated_map(struct iommu_dma_domain *dma_domain,
                                    unsigned long long dpstart, paddr_t pstart,
                                    bool read, bool write, bool huge);
int iommu_dma_domain_translated_unmap(struct iommu_dma_domain *dma_domain,
                                      unsigned long long dpstart, size_t size);

int iommu_dma_domain_double_translated_map(struct iommu_dma_domain *dma_domain,
                                           unsigned long long dpstart, paddr_t pstart,
                                           bool read, bool write, bool huge);
int iommu_dma_domain_double_translated_unmap(struct iommu_dma_domain *dma_domain,
                                             unsigned long long dpstart, size_t size);
int iommu_dma_domain_double_translated_passthrough(struct iommu_dma_domain *dma_domain,
                                                   bool passthrough, bool restricted);
int iommu_dma_domain_double_translated_pasid_page_directory_set(
        struct iommu_dma_domain *dma_domain, unsigned int pasid, paddr_t page_directory
);
int iommu_dma_domain_double_translated_pasid_page_directory_remove(
        struct iommu_dma_domain *dma_domain, unsigned int pasid
);
int iommu_dma_domain_double_translated_flush(struct iommu_dma_domain *dma_domain,
                                             unsigned int pasid, unsigned long long dvstart,
                                             size_t size, bool invalidate_directories);

struct iommu_device_context {
        void *private_data;
};