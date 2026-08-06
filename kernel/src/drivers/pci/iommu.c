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


#include <lib/print.h>
#include "pci_internal.h"
#include "pci.h"


/*
 * ======================================================================================
 * Welcome to probably the quirkiest file in the entire project. The PCIe specification
 * leaves a lot of room for implementation specific behavior, and a lot of stuff isn't
 * clear to me regarding P2P with mixed support of P2P from devices. Therefore, the code
 * here is just good enough for it to work in my system and in QEMU.
 * ======================================================================================
 */


static void
pci_assign_function_bars_to_iommu_group(struct pci_device *pci_device)
{
        struct iommu_group *iommu_group = pci_device->device->iommu_group;
        struct pci_bar *bar;
        unsigned int i;
        enum IOMMUGroupResourceType type;

        /*
         * In an IOMMU group with multiple functions and devices, P2P is possible
         * when a device targets the BAR of another device. However, I have no idea
         * that happens if a device alone in its group starts doing DMA to its own
         * BARs. I include them anyways.
         */

        for (i = 0; i < pci_device->bars_nr; i++) {
                bar = &pci_device->bars[i];
                if (bar->type != PCI_BAR_UNKNOWN && bar->base != 0) {
                        type = pci_bar_type_is_io(bar->type) ? IOMMU_GROUP_RESOURCE_IO : IOMMU_GROUP_RESOURCE_MEM;

                        if (iommu_group_p2p_resource_match(iommu_group, type, bar->base)) {
                                continue;
                        }

                        iommu_group_p2p_resource_add(iommu_group, type,
                                                     bar->base, bar->base + bar->size
                        );
                }
        }
}


static bool
pci_function_acs_supported(struct pci_device *pci_device)
{
        struct pci_capability *acs_cap = pci_device_find_extended_capability(pci_device,
                                          PCI_CAP_PCIE_ACS_CAP);
        u16 cap;
        if (!acs_cap) {
                return false;
        }

        cap = pci_cfg_readw(pci_device, acs_cap->offset + PCI_CAP_PCIE_ACS_CAP_REG);

        if (pci_device->type_1_header) {
                return
                    (cap & PCI_CAP_PCIE_ACS_CAP_REG_ACS_SRC_VALIDATION)
                 && (cap & PCI_CAP_PCIE_ACS_CAP_REG_ACS_P2P_REQUEST_REDIRECT)
                 && (cap & PCI_CAP_PCIE_ACS_CAP_REG_ACS_P2P_COMPLETION_REDIRECT)
                 && (cap & PCI_CAP_PCIE_ACS_CAP_REG_ACS_P2P_UPSTREAM_FORWARDING);
        }

        /*
         * I think that just having the ACS capability for a type 0 header device
         * is enough.
         */

        return true;
}


static void
pci_function_acs_configure(struct pci_device *pci_device)
{
        struct pci_capability *acs_cap = pci_device_find_extended_capability(pci_device,
                                          PCI_CAP_PCIE_ACS_CAP);
        u16 cap = pci_cfg_readw(pci_device, acs_cap->offset + PCI_CAP_PCIE_ACS_CAP_REG),
            cntl = pci_cfg_readw(pci_device, acs_cap->offset + PCI_CAP_PCIE_ACS_CNTL_REG);

        if (pci_device->type_1_header) {
                cntl |= (PCI_CAP_PCIE_ACS_CNTL_SOURCE_VALIDATION_EN
                        | PCI_CAP_PCIE_ACS_CNTL_P2P_REQUEST_REDIRECT_EN
                        | PCI_CAP_PCIE_ACS_CNTL_P2P_COMPLETION_REDIRECT_EN
                        | PCI_CAP_PCIE_ACS_CNTL_UPSTREAM_FORWARDING_EN
                );

                if ((cap & PCI_CAP_PCIE_ACS_CAP_REG_ACS_ENHANCED_CAPABILITY)
                    && pci_device->type == PCI_DEVICE_DOWNSTREAM_SWITCH_PORT) {
                        /*
                         * We want:
                         * - To not handle upstream IO requests as an ACS violation
                         * - To redirect memory accesses to downstream switch ports
                         *   or root port BARs
                         * - To redirect memory accesses to upstream switch port BARs
                         * - To not handle requests to unclaimed memory within the
                         *   upstream port window as an ACS violation
                         */
                        cntl &= ~(PCI_CAP_PCIE_ACS_CNTL_IO_REQUEST_BLOCKING_EN);
                        cntl &= ~(PCI_CAP_PCIE_ACS_CNTL_DSP_MEMORY_TARGET_ACCESS_CNTL_MASK
                                  << PCI_CAP_PCIE_ACS_CNTL_DSP_MEMORY_TARGET_ACCESS_CNTL_SHIFT);
                        cntl |= (PCI_CAP_PCIE_ACS_CNTL_DSP_MEMORY_TARGET_ACCESS_CNTL_REQUEST_REDIRECT_EN
                                 << PCI_CAP_PCIE_ACS_CNTL_DSP_MEMORY_TARGET_ACCESS_CNTL_SHIFT);
                        cntl &= ~(PCI_CAP_PCIE_ACS_CNTL_USP_MEMORY_TARGET_ACCESS_CNTL_MASK
                                  << PCI_CAP_PCIE_ACS_CNTL_USP_MEMORY_TARGET_ACCESS_CNTL_SHIFT);
                        cntl |= (PCI_CAP_PCIE_ACS_CNTL_USP_MEMORY_TARGET_ACCESS_CNTL_REQUEST_REDIRECT_EN
                                 << PCI_CAP_PCIE_ACS_CNTL_USP_MEMORY_TARGET_ACCESS_CNTL_SHIFT);
                        cntl |= PCI_CAP_PCIE_ACS_CNTL_UNCLAIMED_REQUEST_REDIRECT_CNTL;
                }
                
                /* If some child has ATS, these will be enabled */
                if (cap & PCI_CAP_PCIE_ACS_CAP_REG_ACS_TRANSLATION_BLOCKING) {
                        cntl &= ~PCI_CAP_PCIE_ACS_CNTL_TRANSLATION_BLOCKING_EN;
                }

                if (cap & PCI_CAP_PCIE_ACS_CAP_REG_ACS_DIRECT_TRANSLATED_P2P) {
                        cntl |= PCI_CAP_PCIE_ACS_CNTL_P2P_DIRECT_TRANSLATED_P2P_EN;
                }

                pci_cfg_writew(pci_device, cntl, acs_cap->offset + PCI_CAP_PCIE_ACS_CNTL_REG);
        } else {
                /* I don't have such hardware, with anything meaningful to set :^) */
        }
}


static void
pci_iommu_group_setup_function(struct pci_device *pci_device, struct iommu_group **shared_group)
{
        struct pci_device *parent;
        struct iommu *iommu;
        struct iommu_group *group;
        bool multifunction;
        static int n = 0;

        if (pci_device->iommu_setup) {
                return;
        }

        pci_device->iommu_setup = true;

        iommu = iommu_for_device(pci_device->device);
        if (!iommu) {
                return;
        }

        parent = pci_parent_get(pci_device);
        multifunction = pci_device->master_function->mulifunction
                        || pci_device_find_extended_capability(pci_device, PCI_CAP_PCIE_SRIOV_CAP);

        /*
         * If our parent (which is a bridge) supports ACS, then we
         * can isolate ourselves from the rest of the system. Otherwise,
         * we have to be lumped into its same group.
         * 
         * If we have no parent, then we are directly connected to the root bridge.
         * On most chipsets, this means that P2P transactions to another device
         * will go through the IOMMU.
         * 
         * Complete Linux list of quirks with regards to ACS:
         * https://elixir.bootlin.com/linux/v7.0.11/source/drivers/pci/quirks.c#L5089
         */

        pci_device->function_acs = pci_function_acs_supported(pci_device);
        if (pci_device->function_acs) {
                pci_function_acs_configure(pci_device);
        }

        if (parent && !parent->function_acs) {
                group = device_iommu_group_get(parent->device);
        } else if (!multifunction || pci_device->function_acs) {
                group = iommu_group_alloc();
                group->iommu = iommu;
                group->n = n++;
        } else {
                if (!(group = *shared_group)) {
                        group = iommu_group_alloc();
                        group->iommu = iommu;
                        group->n = n++;
                        *shared_group = group;
                }
        }

        print("pci: Assigning SBDF %x %x:%x to IOMMU Group %u\n",
                pci_device->address, pci_device->vendor_id, pci_device->device_id, group->n);

        device_iommu_group_set(pci_device->device, group);
        pci_assign_function_bars_to_iommu_group(pci_device);
}


/**
 * Read the ATS and PASID data of the PCI device, during creation.
 * @param pci_device the PCI device
 */
void
pci_device_create_cfg_read_ats_pasid_data(struct pci_device *pci_device)
{
        struct pci_capability *ats_cap = pci_device_find_extended_capability(pci_device, PCI_CAP_PCIE_ATS_CAP),
                              *pasid_cap = pci_device_find_extended_capability(pci_device, PCI_CAP_PCIE_PASID_CAP);
        u16 cap;
        unsigned int ats_queue_depth;

        if (ats_cap) {
                pci_device->ats_supported = true;
                ats_queue_depth = pci_cfg_readw(pci_device,
                        ats_cap->offset + PCI_CAP_PCIE_ATS_CAP_REG) &
                        PCI_CAP_PCIE_ATS_CAP_INVALIDATE_QUEUE_DEPTH_MASK;
                pci_device->ats_queue_depth = ats_queue_depth ? ats_queue_depth : 32;
                pci_ats_disable(pci_device);
        }

        if (pasid_cap) {
                pci_device->pasid_supported = true;

                cap = pci_cfg_readw(pci_device, pasid_cap->offset + PCI_CAP_PCIE_PASID_CAP_REG);
                pci_device->pasid_x_supported = cap & PCI_CAP_PCIE_PASID_CAP_X_SUP;
                pci_device->pasid_s_supported = cap & PCI_CAP_PCIE_PASID_CAP_S_SUP;
                pci_device->pasid_max = 1U << ((cap >> PCI_CAP_PCIE_PASID_CAP_WIDTH_SHIFT) & PCI_CAP_PCIE_PASID_CAP_WIDTH_MASK);

                pci_pasid_disable(pci_device);
        }
}


/**
 * Set up the IOMMU group for a PCI device.
 * @param pci_device the PCI device. Must be a master function (function 0).
 */
void
pci_iommu_group_setup(struct pci_device *pci_device)
{
        struct iommu_group *shared_group = nullptr;

        pci_iommu_group_setup_function(pci_device, &shared_group);
        for_each_dlist_entry(&pci_device->functions, function_) {
                pci_iommu_group_setup_function(dlist_entry(function_, struct pci_device, functions_node),
                                               &shared_group);
        }
}


/**
 * Enable ATS for a PCI device.
 * @param pci_device the PCI device
 */
void
pci_ats_enable(struct pci_device *pci_device)
{
        struct pci_capability *ats = pci_device_find_extended_capability(pci_device, PCI_CAP_PCIE_ATS_CAP);
        u16 cntl;
        if (!ats) {
                return;
        }

        cntl = pci_cfg_readw(pci_device, ats->offset + PCI_CAP_PCIE_ATS_CNTL_REG);
        cntl |= PCI_CAP_PCIE_ATS_CNTL_ENABLE;
        cntl &= ~(PCI_CAP_PCIE_ATS_CNTL_STU_MASK << PCI_CAP_PCIE_ATS_CNTL_STU_SHIFT);
        cntl |= PCI_CAP_PCIE_ATS_CNTL_STU_4096 << PCI_CAP_PCIE_ATS_CNTL_STU_SHIFT;
        pci_cfg_writew(pci_device, cntl, ats->offset + PCI_CAP_PCIE_ATS_CNTL_REG);
        pci_device->ats_enabled = true;
}


/**
 * Disable ATS for a PCI device.
 * @param pci_device the PCI device
 */
void
pci_ats_disable(struct pci_device *pci_device)
{
        struct pci_capability *ats = pci_device_find_extended_capability(pci_device, PCI_CAP_PCIE_ATS_CAP);
        u16 cntl;
        if (!ats) {
                return;
        }

        cntl = pci_cfg_readw(pci_device, ats->offset + PCI_CAP_PCIE_ATS_CNTL_REG);
        cntl &= ~PCI_CAP_PCIE_ATS_CNTL_ENABLE;
        pci_cfg_writew(pci_device, cntl, ats->offset + PCI_CAP_PCIE_ATS_CNTL_REG);
        pci_device->ats_enabled = false;
}


/**
 * Allow a device to send requests with the PASID tag. The Execute and Supervisor
 * features will be enabled, if supported.
 * @param pci_device the PCI device
 */
void
pci_pasid_enable(struct pci_device *pci_device)
{
        struct pci_capability *pasid = pci_device_find_extended_capability(pci_device, PCI_CAP_PCIE_PASID_CAP);
        u16 cntl;
        if (!pasid) {
                return;
        }

        cntl = pci_cfg_readw(pci_device, pasid->offset + PCI_CAP_PCIE_PASID_CNTL_REG);
        cntl |= PCI_CAP_PCIE_PASID_CNTL_PASID_EN;
        if (pci_device->pasid_x_supported) {
                cntl |= PCI_CAP_PCIE_PASID_CNTL_X_EN;
        }
        if (pci_device->pasid_s_supported) {
                cntl |= PCI_CAP_PCIE_PASID_CNTL_S_EN;
        }
        pci_cfg_writew(pci_device, cntl, pasid->offset + PCI_CAP_PCIE_PASID_CNTL_REG);
        pci_device->pasid_enabled = true;
}


/**
 * Disallow a device from sending requests with the PASID tag.
 * @param pci_device the PCI device
 */
void
pci_pasid_disable(struct pci_device *pci_device)
{
        struct pci_capability *pasid = pci_device_find_extended_capability(pci_device, PCI_CAP_PCIE_PASID_CAP);
        u16 cntl;
        if (!pasid) {
                return;
        }

        cntl = pci_cfg_readw(pci_device, pasid->offset + PCI_CAP_PCIE_PASID_CNTL_REG);
        cntl &= ~PCI_CAP_PCIE_PASID_CNTL_PASID_EN;
        pci_cfg_writew(pci_device, cntl, pasid->offset + PCI_CAP_PCIE_PASID_CNTL_REG);
        pci_device->pasid_enabled = false;
}

