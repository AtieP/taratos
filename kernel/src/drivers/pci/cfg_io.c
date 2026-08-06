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


#include "pci.h"
#include "pci_internal.h"
#include <io.h>
#include <lib/print.h>


static inline void *
pci_cfg_addr_sbdf(struct pci_segment *seg, u32 sbdf, u16 offset)
{
        return seg->cfg_base_addr +
                ((unsigned int) (pci_sbdf_bus(sbdf) - seg->bus_start) << 20)
                + ((unsigned int) pci_sbdf_dev(sbdf) << 15)
                + ((unsigned int) pci_sbdf_fn(sbdf) << 12)
                + offset;
}


#define pci_cfg_read(suffix, size, mmread)                              \
size pci_cfg_read##suffix##_raw(u32 pci_id, u16 offset)                 \
{                                                                       \
        struct pci_segment *seg = pci_seg_bus_segment(                  \
                                  pci_sbdf_seg(pci_id),                 \
                                  pci_sbdf_bus(pci_id));                \
        if (seg) {                                                      \
                return mmread(pci_cfg_addr_sbdf(seg, pci_id, offset));  \
        } else {                                                        \
                /* Pretend master abort */                              \
                return (size) 0xffffffff;                               \
        }                                                               \
}


#define pci_cfg_write(suffix, size, mmwrite)                            \
void pci_cfg_write##suffix##_raw(u32 pci_id, size data, u16 offset)     \
{                                                                       \
        struct pci_segment *seg = pci_seg_bus_segment(                  \
                                  pci_sbdf_seg(pci_id),                 \
                                  pci_sbdf_bus(pci_id));                \
        if (seg) {                                                      \
                mmwrite(pci_cfg_addr_sbdf(seg, pci_id, offset), data);  \
        }                                                               \
}

pci_cfg_read(b, u8, readb)
pci_cfg_read(w, u16, readw)
pci_cfg_read(d, u32, readd)

pci_cfg_write(b, u8, writeb)
pci_cfg_write(w, u16, writew)
pci_cfg_write(d, u32, writed)


/**
 * Read the Vendor and Device ID of a device.
 * @param pci_device the PCI device
 */
static void
pci_device_create_cfg_read_vendor_device(struct pci_device *pci_device)
{
        u16 vendor, device;

        if (!pci_device->is_vf) {
                vendor = pci_cfg_readw(pci_device, PCI_CFG_VENDOR);
                device = pci_cfg_readw(pci_device, PCI_CFG_DEVICE);                
        } else {
                vendor = pci_device->pf->vendor_id;
                device = pci_device->pf->sriov_data.device_id_vf;
        }

        pci_device->vendor_id = vendor;
        pci_device->device_id = device;
}


/**
 * Populate the capabilities list of a PCI device.
 * @param pci_device the PCI device
 */
static void
pci_device_create_cfg_read_capabilities(struct pci_device *pci_device)
{
        struct pci_capability *capability;
        u8 cap, caps_off;

        if (!(pci_cfg_readb(pci_device, PCI_CFG_STATUS) & PCI_CFG_STATUS_CAPLIST)) {
                return;
        }

        caps_off = pci_cfg_readb(pci_device, PCI_CFG_CAP_PTR) & PCI_CFG_CAP_MASK;

        while (caps_off) {
                cap = pci_cfg_readb(pci_device, caps_off + PCI_CAP_ID_OFF);

                if (cap == 0x00) {
                        break;
                }

                capability = malloc(sizeof(struct pci_capability), OBJECT_ALLOC_NO_FAIL | OBJECT_ALLOC_ZERO);
                capability->capability = cap;
                capability->offset = caps_off;
                dlist_add_tail(&pci_device->capabilities, &capability->node);
                caps_off = pci_cfg_readb(pci_device, caps_off + PCI_CAP_NEXT_OFF);
        }
}


/**
 * Populate the extended capabilities list of a PCI device.
 * @param pci_device the PCI device
 */
static void
pci_device_create_cfg_read_extended_capabilities(struct pci_device *pci_device)
{
        struct pci_capability *capability;
        u16 caps_off = 0x100;
        u32 cap_hdr;

        if (pci_cfg_readd(pci_device, PCI_EXT_CAP) == 0xffffffff) {
                return;
        }

        while (caps_off) {
                cap_hdr = pci_cfg_readd(pci_device, caps_off);

                capability = malloc(sizeof(struct pci_capability), OBJECT_ALLOC_NO_FAIL | OBJECT_ALLOC_ZERO);
                capability->capability = cap_hdr & PCI_EXT_CAP_ID_MASK;
                capability->offset = caps_off;
                dlist_add_tail(&pci_device->extended_capabilities, &capability->node);

                caps_off = (cap_hdr >> PCI_EXT_CAP_NEXT_CAP_OFF_SHIFT) & PCI_EXT_CAP_NEXT_CAP_OFF_MASK;
        }
}


/**
 * Read the information of a BAR, as it is on the configuration space.
 * @param pci_device the PCI device
 * @param bar the struct to fill with the information
 * @param bar_idx the BAR number to read
 * @param bar_base_off the offset to the 0th BAR in the configuration address space
 * @returns the index of the next BAR
 */
int
pci_bar_read(struct pci_device *pci_device, struct pci_bar *bar,
             unsigned int bar_idx, unsigned int bar_base_off)
{
        u16 bar_off = bar_base_off + bar_idx * 4;
        unsigned int next_idx = bar_idx + 1;
        u32 bar_data_orig, bar_data_orig_hi, bar_data, bar_data_hi;

        bar_data_orig = pci_cfg_readd(pci_device, bar_off);
        pci_cfg_writed(pci_device, ~0U, bar_off);
        bar_data = pci_cfg_readd(pci_device, bar_off);
        if (bar_data == 0) {
                /* BAR is not implemented */
                return next_idx;
        }

        pci_cfg_writed(pci_device, bar_data_orig, bar_off);

        if ((bar_data & PCI_BAR_MEMORY_SPACE_MASK) == PCI_BAR_IO_SPACE) {
                bar->type = PCI_BAR_IO;
                bar->base = bar_data_orig & ~PCI_BAR_IO_SPACE_MASK;
                bar->size = ~(bar_data & ~PCI_BAR_IO_SPACE_MASK) + 1U;
                return next_idx;
        }

        switch (bar_data_orig & PCI_BAR_MEMORY_TYPE_MASK) {
                case PCI_BAR_MEMORY_TYPE_MEM32:
                        bar->type = PCI_BAR_MEM32;
                        break;
                case PCI_BAR_MEMORY_TYPE_PREF32:
                        bar->type = PCI_BAR_MEM32_PREF;
                        break;
                case PCI_BAR_MEMORY_TYPE_MEM64:
                        bar->type = PCI_BAR_MEM64;
                        break;
                case PCI_BAR_MEMORY_TYPE_PREF64:
                        bar->type = PCI_BAR_MEM64_PREF;
                        break;
                default:
                        print("pci: buggy BAR %u at SBDF %x (unknown "
                                "memory bar type %x)\n",
                                bar_idx, pci_device->address,
                                bar_data_orig & PCI_BAR_MEMORY_TYPE_MASK);
                        return next_idx;
        }

        switch (bar->type) {
                case PCI_BAR_MEM32:
                case PCI_BAR_MEM32_PREF:
                        bar->base = bar_data_orig & ~PCI_BAR_MEMORY_TYPE_MASK;
                        bar->size = ~(bar_data & ~PCI_BAR_MEMORY_TYPE_MASK) + 1U;
                        return next_idx;
                case PCI_BAR_MEM64:
                case PCI_BAR_MEM64_PREF:
                        bar_data_orig_hi = pci_cfg_readd(pci_device, bar_off + 4);
                        pci_cfg_writed(pci_device, ~0U, bar_off + 4);
                        bar_data_hi = pci_cfg_readd(pci_device, bar_off + 4);

                        pci_cfg_writed(pci_device, bar_data_orig_hi, bar_off + 4);

                        bar->base = ((u64) bar_data_orig_hi << 32)
                                    | (bar_data_orig & ~PCI_BAR_MEMORY_TYPE_MASK);
                        bar->size = ((u64) bar_data_hi << 32)
                                    | (bar_data & ~PCI_BAR_MEMORY_TYPE_MASK);
                        bar->size = ~bar->size + 1ULL;

                        return next_idx + 1;
                default:
                        return next_idx;
        }
}


static void
pci_bar_write(struct pci_device *pci_device, unsigned int idx)
{
        bool io_enabled, mem_enabled;
        struct pci_bar *bar;

        io_enabled = pci_device->io_enabled;
        mem_enabled = pci_device->mem_enabled;
        bar = &pci_device->bars[idx];

        if (pci_bar_type_is_io(bar->type) && io_enabled) {
                pci_io_disable(pci_device);
        } else if (mem_enabled) {
                pci_memory_disable(pci_device);
        }

        pci_cfg_writed(pci_device, (u32) bar->base, PCI_CFG_BAR + idx * 4);
        if (pci_bar_type_is_mem64(bar->type)) {
                pci_cfg_writed(pci_device, (u32) (bar->base >> 32),
                               PCI_CFG_BAR + (idx + 1) * 4);
        }

        if (pci_bar_type_is_io(bar->type) && io_enabled) {
                pci_io_enable(pci_device);
        } else if (mem_enabled) {
                pci_memory_enable(pci_device);
        }
}


static void
pci_device_bars_reserve(struct pci_device *pci_device)
{
        unsigned int idx, bars_nr;
        struct pci_bar *bar;
        u64 bar_base;

        bars_nr = pci_device->type_1_header ? 2 : 6;

        for (idx = 0; idx < bars_nr; idx++) {
                bar = &pci_device->bars[idx];
                if (bar->type != PCI_BAR_UNKNOWN) {
                        if (bar->base == 0) {
                                if (!pci_resource_alloc(pci_device, bar->type,
                                                   bar->size, bar->size,
                                                   &bar_base)) {
                                        print("pci: allocated BAR %u type %d "
                                              "%llx-%llx for SBDF %x\n",
                                              idx, bar->type, bar_base,
                                              bar_base + bar->size,
                                              pci_device->address);
                                        bar->base = bar_base;
                                        pci_bar_write(pci_device, idx);
                                }
                                continue;
                        }

                        if (pci_bar_type_is_io(bar->type)) {
                                pci_resource_reserve(pci_device, PCI_RESOURCE_IO,
                                        bar->base, bar->size);
                        } else if (pci_bar_type_is_mem32(bar->type)) {
                                pci_resource_reserve(pci_device, PCI_RESOURCE_MEM32,
                                        bar->base, bar->size);
                        } else if (pci_bar_type_is_mem64(bar->type)) {
                                pci_resource_reserve(pci_device, PCI_RESOURCE_MEM64,
                                        bar->base, bar->size);
                        }

                        if (pci_bar_type_is_mem64(bar->type)) {
                                idx++;
                        }
                }
        }
}


static void
pci_device_create_cfg_read_bars_vf(struct pci_device *pci_device)
{
        unsigned int vf, i;
        struct pci_device_sriov_data *sriov_data;

        vf = pci_device->vf_nr;
        sriov_data = &pci_device->pf->sriov_data;

        for (i = 0; i < PCI_BARS_MAX_NR; i++) {
                if (sriov_data->vbars[i].type != PCI_BAR_UNKNOWN) {
                        pci_device->bars[i].type = sriov_data->vbars[i].type;
                        pci_device->bars[i].size = sriov_data->vbars[i].size;
                        pci_device->bars[i].base = sriov_data->vbars[i].base
                                        + (sriov_data->vbars[i].size * (vf - 1));
                }
        }
}


/**
 * Read the BAR registers of the PCI device, and if allocated, reserve them
 * from the parent. If the device is a Virtual Function, the BAR data in the
 * struct will be based on the Physical Function VBAR.
 * @param pci_device the PCI device
 */
static void
pci_device_create_cfg_read_bars(struct pci_device *pci_device)
{
        unsigned int idx, bars_nr;
        bool io_enabled, mem_enabled;

        if (pci_device->is_vf) {
                pci_device_create_cfg_read_bars_vf(pci_device);
                return;
        }

        io_enabled = pci_device->io_enabled;
        mem_enabled = pci_device->mem_enabled;

        bars_nr = pci_device->type_1_header ? 2 : PCI_BARS_MAX_NR;
        pci_device->bars_nr = bars_nr;

        if (io_enabled) {
                pci_io_disable(pci_device);
        }
        if (mem_enabled) {
                pci_memory_disable(pci_device);
        }

        for (idx = 0; idx < bars_nr; ) {
                idx = pci_bar_read(pci_device, &pci_device->bars[idx],
                                   idx, PCI_CFG_BAR);
        }

        if (io_enabled) {
                pci_io_enable(pci_device);
        }
        if (mem_enabled) {
                pci_memory_enable(pci_device);
        }

        pci_device_bars_reserve(pci_device);
}


/**
 * Read the MSI data from the PCI device, if applicable.
 * @param pci_device the PCI device
 */
static void
pci_device_create_cfg_read_msi(struct pci_device *pci_device)
{
        struct pci_device_msi *msi_info;
        struct pci_capability *msi_cap;
        u16 msg_cntl, offset;

        msi_cap = pci_device_find_capability(pci_device, PCI_CAP_MSI);
        if (!msi_cap) {
                return;
        }

        msi_info = &pci_device->msi_info;
        pci_device->msi_supported = true;
        offset = msi_cap->offset;

        msg_cntl = pci_cfg_readw(pci_device, msi_cap->offset + PCI_MSI_CNTL);
        msi_info->bits64 = msg_cntl & PCI_MSI_CNTL_64_CAPABLE;
        msi_info->extended_data = msg_cntl & PCI_MSI_CNTL_EXTENDED_MSG_DATA_CAP;
        msi_info->per_vector_masking = msg_cntl & PCI_MSI_CNTL_PER_VECTOR_MASKING;
        msi_info->vecs_available = 1U << ((msg_cntl >> PCI_MSI_CNTL_VECTORS_SHIFT) & PCI_MSI_CNTL_VECTORS_MASK);

        msi_info->msg_cntl = PCI_MSI_CNTL                               + offset;
        if (msi_info->bits64) {
                msi_info->msg_addr = PCI_MSI_64_MSG_ADDR                + offset;
                msi_info->msg_addr_hi = PCI_MSI_64_MSG_ADDR_UPPER       + offset;
                msi_info->msg_data = PCI_MSI_64_MSG_DATA                + offset;

                if (msi_info->extended_data) {
                        msi_info->msg_data = PCI_MSI_64_EXT_MSG_DATA    + offset;
                }
                if (msi_info->per_vector_masking) {
                        msi_info->mask_bits = PCI_MSI_64_MASK_BITS      + offset;
                        msi_info->pending_bits = PCI_MSI_64_PENDING_BITS + offset;
                }
        } else {
                msi_info->msg_addr = PCI_MSI_MSG_ADDR                   + offset;
                msi_info->msg_data = PCI_MSI_MSG_DATA                   + offset;
                if (msi_info->extended_data) {
                        msi_info->msg_data = PCI_MSI_EXT_MSG_DATA       + offset;
                }
                if (msi_info->per_vector_masking) {
                        msi_info->mask_bits = PCI_MSI_MASK_BITS         + offset;
                        msi_info->pending_bits = PCI_MSI_PENDING_BITS   + offset;
                }
        }
}


/**
 * Read the MSI-X data from the PCI device, if applicable.
 * @param pci_device the PCI device
 */
static void
pci_device_create_cfg_read_msix(struct pci_device *pci_device)
{
        struct pci_capability *msix_cap = pci_device_find_extended_capability(pci_device, PCI_CAP_MSIX);
        if (msix_cap) {
                pci_cfg_writew(pci_device, 0, msix_cap->offset + PCI_MSIX_CNTL);
        }
}


static void
pci_device_create_cfg_read_pcie_data_device_type(struct pci_device *pci_device,
                                                 struct pci_capability *pcie_cap)
{
        u16 device_type;

        device_type = pci_cfg_readw(pci_device, pcie_cap->offset + PCI_CAP_PCIE_PCIE_CAP);
        device_type = (device_type >> PCI_CAP_PCIE_PCIE_CAP_PORT_TYPE_SHIFT)
                      & PCI_CAP_PCIE_PCIE_CAP_PORT_TYPE_MASK;

        if (!pci_device->type_1_header) {
                switch (device_type) {
                        case PCI_CAP_PCIE_PCIE_PORT_TYPE_PCIE_ENDPOINT:
                                pci_device->type = PCI_DEVICE_EXPRESS_ENDPOINT;
                                break;
                        case PCI_CAP_PCIE_PCIE_PORT_TYPE_PCIE_LEGACY_ENDPOINT:
                                pci_device->type = PCI_DEVICE_LEGACY_ENDPOINT;
                                break;
                        case PCI_CAP_PCIE_PCIE_PORT_TYPE_RCIEP:
                                pci_device->type = PCI_DEVICE_RCIEP;
                                break;
                        case PCI_CAP_PCIE_PCIE_PORT_TYPE_RCEV:
                                pci_device->type = PCI_DEVICE_RCEV;
                                break;
                        default:
                                print("pci: warning: unknown type of bridge %x of %x:%x at sbdf %x\n",
                                       device_type, pci_device->vendor_id, pci_device->device_id, pci_device->address);
                                pci_device->type = PCI_DEVICE_UNKNOWN;
                                break;
                }
        } else {
                switch (device_type) {
                        case PCI_CAP_PCIE_PCIE_PORT_TYPE_ROOT_PORT:
                                pci_device->type = PCI_DEVICE_ROOT_PORT;
                                break;
                        case PCI_CAP_PCIE_PCIE_PORT_TYPE_SWITCH_UPSTREAM_PORT:
                                pci_device->type = PCI_DEVICE_UPSTREAM_SWITCH_PORT;
                                break;
                        case PCI_CAP_PCIE_PCIE_PORT_TYPE_SWITCH_DOWNSTREAM_PORT:
                                pci_device->type = PCI_DEVICE_DOWNSTREAM_SWITCH_PORT;
                                break;
                        case PCI_CAP_PCIE_PCIE_PORT_TYPE_PCIE_PCI_BRIDGE:
                                pci_device->type = PCI_DEVICE_PCIE_PCI_BRIDGE;
                                break;
                        case PCI_CAP_PCIE_PCIE_PORT_TYPE_PCI_PCIE_BRIDGE:
                                pci_device->type = PCI_DEVICE_PCI_PCIE_BRIDGE;
                                break;
                        default:
                                print("pci: warning: unknown type of device %x of %x:%x at SBDF %x\n",
                                       device_type, pci_device->vendor_id, pci_device->device_id, pci_device->address);
                                pci_device->type = PCI_DEVICE_UNKNOWN;
                                break;
                }
        }
}


static void
pci_device_create_cfg_read_pcie_data_device_caps_2(struct pci_device *pci_device,
                                                   struct pci_capability *pcie_cap)
{
        u32 device_caps_2;

        device_caps_2 = pci_cfg_readd(pci_device, pcie_cap->offset +
                                      PCI_CAP_PCIE_DEV_CAP_2);

        if ((pci_device->type == PCI_DEVICE_DOWNSTREAM_SWITCH_PORT
             || pci_device->type == PCI_DEVICE_ROOT_PORT)
            && device_caps_2 & PCI_CAP_PCIE_DEV_CAP_2_ARIFWD) {
                pci_device->bridge_information.ari_forwarding = true;
        }
}


/**
 * Read the data from the PCI Express capability, if present.
 * @param pci_device the PCI device
 */
static void
pci_device_create_cfg_read_pcie_data(struct pci_device *pci_device)
{
        struct pci_capability *pcie_cap = pci_device_find_capability(pci_device, PCI_CAP_PCIE);
        struct pci_device *pci_parent;

        if (!pcie_cap) {
                /* Determine whether device is PCI express */
                pci_parent = pci_parent_get(pci_device);
                pci_device->type = pci_device->type_1_header ? PCI_DEVICE_PCI_PCI_BRIDGE : PCI_DEVICE_LEGACY_ENDPOINT;
                if (!pci_parent || pci_parent->type == PCI_DEVICE_PCI_PCIE_BRIDGE
                    || pci_parent->type == PCI_DEVICE_ROOT_PORT || pci_parent->type == PCI_DEVICE_DOWNSTREAM_SWITCH_PORT) {
                        pci_device->is_pcie = true;
                } else {
                        pci_device->is_pcie = false;
                }
                return;
        }

        pci_device->is_pcie = true;

        pci_device_create_cfg_read_pcie_data_device_type(pci_device, pcie_cap);
        pci_device_create_cfg_read_pcie_data_device_caps_2(pci_device, pcie_cap);
}

/**
 * Read the ARI information of the device, and enable ARI if present.
 * @param pci_device the PCI device
 */
static void
pci_device_create_cfg_read_ari_data(struct pci_device *pci_device)
{
        struct pci_capability *ari_cap;
        struct pci_device *parent;

        /*
         * ARI must be present on each function, so let's assume that's the case
         * and only configure ARI on the parent when creating function 0.
         */
        if (pci_addr_fn(pci_device) != 0 || pci_device->type_1_header) {
                return;
        }

        ari_cap = pci_device_find_extended_capability(pci_device, PCI_CAP_PCIE_SRIOV_CNTL_ARI_CAPABLE);
        if (!ari_cap) {
                return;
        }

        parent = pci_parent_get(pci_device);
        if (!parent) {
                return;
        }

        if (parent->type != PCI_DEVICE_ROOT_PORT && parent->type != PCI_DEVICE_DOWNSTREAM_SWITCH_PORT) {
                return;
        }

        if (!parent->bridge_information.ari_forwarding) {
                return;
        }

        print("pci: Enabling ARI for SBDF %x and all of its functions (located on bus %u)\n",
              parent->address, pci_sbdf_bus(pci_device->address));
        
        parent->bridge_information.ari_forwarding_enabled = true;
        pci_device->ari_enabled = true;

        pci_cfg_writew(parent,
                pci_cfg_readw(parent, PCI_CAP_PCIE_DEV_CNTL_2) | PCI_CAP_PCIE_DEV_CNTL_2_ARIFWD,
                PCI_CAP_PCIE_DEV_CNTL_2);
}


/**
 * Reads the information of a PCI bridge, and reserve the resource windows from
 * the parent. If the PCI device is not a bridge, the function does not do anything.
 * @param pci_device the PCI device
 */
static void
pci_device_create_cfg_read_bridge_information(struct pci_device *pci_device)
{
        bool io_enabled, mem_enabled;
        u32 io_base, io_limit;
        u64 mem_base, mem_limit, pref_base, pref_limit;
        struct pci_bridge_information *bridge_info;

        if (!pci_device->type_1_header) {
                return;
        }

        bridge_info = &pci_device->bridge_information;

        bridge_info->primary_bus = pci_cfg_readb(pci_device, PCI_CFG_T1_PRIMARY_BUS);
        bridge_info->secondary_bus = pci_cfg_readb(pci_device, PCI_CFG_T1_SECONDARY_BUS);
        bridge_info->subordinate_bus = pci_cfg_readb(pci_device, PCI_CFG_T1_SUBORDINATE_BUS);
        dlist_init(&bridge_info->io_resources);
        dlist_init(&bridge_info->mem32_resources);
        dlist_init(&bridge_info->mem64_resources);

        bridge_info->bus_nrs_allocated =
                !(bridge_info->secondary_bus == 0 && bridge_info->subordinate_bus == 0);

        io_enabled = pci_device->io_enabled;
        mem_enabled = pci_device->mem_enabled;

        if (io_enabled) {
                pci_io_disable(pci_device);
        }
        if (mem_enabled) {
                pci_memory_disable(pci_device);
        }

        /* read IO Base and Limit */
        io_base = pci_cfg_readb(pci_device, PCI_CFG_T1_IO_BASE);
        io_limit = pci_cfg_readb(pci_device, PCI_CFG_T1_IO_LIMIT);
        pci_cfg_writeb(pci_device, ~0, PCI_CFG_T1_IO_BASE);
        if (pci_cfg_readb(pci_device, PCI_CFG_T1_IO_BASE)) {
                /* IO is implemented */
                pci_cfg_writeb(pci_device, io_base, PCI_CFG_T1_IO_BASE);
                bridge_info->io = true;
                bridge_info->io32 = (io_base & 0x0f) == 1;
                /* TODO: 32 bit IO */
                bridge_info->io_base = (io_base & 0xf0) << 8;
                bridge_info->io_limit = ((io_limit & 0xf0) << 8) | 0xfff;
                bridge_info->io_present =
                        bridge_info->io_base < bridge_info->io_limit;
        }

        /* read Memory Base and Limit */
        mem_base = pci_cfg_readw(pci_device, PCI_CFG_T1_MEMORY_BASE);
        mem_limit = pci_cfg_readw(pci_device, PCI_CFG_T1_MEMORY_LIMIT);
        bridge_info->mem_base = (mem_base >> 4U) << 20U;
        bridge_info->mem_limit = ((mem_limit >> 4U) << 20U) | 0xfffff;
        bridge_info->mem_present =
                bridge_info->mem_base < bridge_info->mem_limit;

        /* read Prefetchable Memory Base and Limit */
        pref_base = pci_cfg_readw(pci_device, PCI_CFG_T1_PREF_MEMORY_BASE);
        pref_limit = pci_cfg_readw(pci_device, PCI_CFG_T1_PREF_MEMORY_LIMIT);
        pci_cfg_writew(pci_device, ~0, PCI_CFG_T1_PREF_MEMORY_BASE);
        if (pci_cfg_readw(pci_device, PCI_CFG_T1_PREF_MEMORY_BASE)) {
                /* Prefetchable memory is implemented */
                pci_cfg_writew(pci_device, pref_base, PCI_CFG_T1_PREF_MEMORY_BASE);
                bridge_info->pref = true;
                bridge_info->pref64 = (pref_base & 0x0f) == 1;
                pref_base = (pref_base >> 4ULL) << 20ULL;
                pref_limit = (pref_limit >> 4ULL) << 20ULL;
                if (bridge_info->pref64) {
                        pref_base |= ((u64) pci_cfg_readd(pci_device, PCI_CFG_T1_PREF_MEMORY_BASE_U32)
                                      << 32ULL);
                        pref_limit |= ((u64) pci_cfg_readd(pci_device, PCI_CFG_T1_PREF_MEMORY_LIMIT_U32)
                                      << 32ULL);
                }
                bridge_info->pref_base = pref_base;
                bridge_info->pref_limit = pref_limit | 0xfffff;
                bridge_info->pref_present =
                        bridge_info->pref_base < bridge_info->pref_limit;
        }

        if (mem_enabled) {
                pci_memory_enable(pci_device);
        }
        if (io_enabled) {
                pci_io_enable(pci_device);
        }

        if (bridge_info->io
            && bridge_info->io_present) {
                pci_resource_reserve(pci_device, PCI_RESOURCE_IO,
                                     bridge_info->io_base,
                                     bridge_info->io_limit + 1
                                        - bridge_info->io_base);
                pci_bridge_resource_insert(pci_device, PCI_RESOURCE_IO,
                                           bridge_info->io_base,
                                           bridge_info->io_limit + 1
                                              - bridge_info->io_base);
        }

        if (bridge_info->mem_present) {
                pci_resource_reserve(pci_device, PCI_RESOURCE_MEM32,
                                     bridge_info->mem_base,
                                     bridge_info->mem_limit + 1
                                        - bridge_info->mem_base);
                pci_bridge_resource_insert(pci_device, PCI_RESOURCE_MEM32,
                                           bridge_info->mem_base,
                                           bridge_info->mem_limit + 1
                                              - bridge_info->mem_base);
        }

        if (bridge_info->pref
            && bridge_info->pref_present) {
                enum PCIResourceType pref_type;

                if (bridge_info->pref_base >= 0x100000000ULL) {
                        pref_type = PCI_RESOURCE_MEM64;
                } else {
                        pref_type = PCI_RESOURCE_MEM32;
                }

                pci_resource_reserve(pci_device,
                                     pref_type,
                                     bridge_info->pref_base,
                                     bridge_info->pref_limit + 1 - bridge_info->pref_base);
                pci_bridge_resource_insert(pci_device,
                                           pref_type,
                                           bridge_info->pref_base,
                                           bridge_info->pref_limit + 1 - bridge_info->pref_base);
        }
}


/**
 * Populate {@link pci_device} with all the information that can be gathered
 * using the configuration address space.
 * @param pci_device the PCI device
 */
void
pci_device_create_cfg_read(struct pci_device *pci_device)
{
        u8 header_type;
        u16 command;

        pci_device_create_cfg_read_vendor_device(pci_device);

        pci_device->base_class_code = pci_cfg_readb(pci_device, PCI_CFG_CLASS_CODE + 2);
        pci_device->sub_class_code = pci_cfg_readb(pci_device, PCI_CFG_CLASS_CODE + 1);
        pci_device->programming_interface = pci_cfg_readb(pci_device, PCI_CFG_CLASS_CODE);

        header_type = pci_cfg_readb(pci_device, PCI_CFG_HEADER_TYPE);
        pci_device->mulifunction = header_type & PCI_CFG_HEADER_MULTIFUNCTION;
        pci_device->type_1_header = (header_type & PCI_CFG_HEADER_LAYOUT_MASK) == PCI_CFG_HEADER_LAYOUT_TYPE_1;

        command = pci_cfg_readw(pci_device, PCI_CFG_COMMAND);
        pci_device->io_enabled = command & PCI_CFG_COMMAND_IO_EN;
        pci_device->mem_enabled = command & PCI_CFG_COMMAND_MEM_EN;
        pci_device->bus_master_enabled = command & PCI_CFG_COMMAND_BUS_MASTER_EN;

        pci_device_create_cfg_read_capabilities(pci_device);
        pci_device_create_cfg_read_extended_capabilities(pci_device);
        pci_device_create_cfg_read_bars(pci_device);
        pci_device_create_cfg_read_msi(pci_device);
        pci_device_create_cfg_read_msix(pci_device);
        pci_device_create_cfg_read_pcie_data(pci_device);
        pci_device_create_cfg_read_ari_data(pci_device);
        pci_device_create_cfg_read_bridge_information(pci_device);
        pci_device_create_cfg_read_ats_pasid_data(pci_device);
        pci_device_create_cfg_read_sriov_information(pci_device);
}


/**
 * Enable decoding of memory resources for a PCI device. Starting from the device,
 * memory will be enabled for all ancestors, until reaching the root. The
 * {@link pci_bus} mutex must be held.
 * @param pci_device the PCI device
 */
void
pci_memory_enable(struct pci_device *pci_device)
{
        for (; pci_device && !pci_device->mem_enabled;
             pci_device = pci_parent_get(pci_device))
        {
                pci_cfg_writew(pci_device, pci_cfg_readw(pci_device, PCI_CFG_COMMAND) | PCI_CFG_COMMAND_MEM_EN,
                               PCI_CFG_COMMAND);
                pci_device->mem_enabled = true;
        }
}


/**
 * Disable decoding of memory resources for a PCI device. Only the device will
 * be affected.
 * @param pci_device the PCI device
 */
void
pci_memory_disable(struct pci_device *pci_device)
{
        pci_cfg_writew(pci_device, pci_cfg_readw(pci_device, PCI_CFG_COMMAND) & ~PCI_CFG_COMMAND_MEM_EN,
                       PCI_CFG_COMMAND);
        pci_device->mem_enabled = false;
}


/**
 * Enable decoding of IO resources for a PCI device. Starting from the device,
 * IO decoding will be enabled for all the ancestors, until reaching the root.
 * The {@link pci_bus} mutex must be held.
 * @param pci_device the PCI device
 */
void
pci_io_enable(struct pci_device *pci_device)
{
        for (; pci_device && !pci_device->io_enabled;
             pci_device = pci_parent_get(pci_device))
        {
                pci_cfg_writew(pci_device, pci_cfg_readw(pci_device, PCI_CFG_COMMAND) | PCI_CFG_COMMAND_IO_EN,
                               PCI_CFG_COMMAND);
                pci_device->io_enabled = true;
        }
}


/**
 * Disable decoding of IO resources for a PCI device. Only the device is affected.
 * @param pci_device the PCI device
 */
void
pci_io_disable(struct pci_device *pci_device)
{
        pci_cfg_writew(pci_device, pci_cfg_readw(pci_device, PCI_CFG_COMMAND) & ~PCI_CFG_COMMAND_IO_EN,
                       PCI_CFG_COMMAND);
        pci_device->io_enabled = false;
}


/**
 * Enable bus master (DMA) for a PCI device. Starting from the device, bus master
 * will be enabled for all ancestors, until reaching the root. Note: if the device
 * is in an IOMMU domain, this might not be enough for the device to access memory!
 * Check the IOMMU documentation. The {@link pci_bus} mutex must be held.
 * @param pci_device the PCI device
 */
void
pci_bus_master_enable(struct pci_device *pci_device)
{
        for (; pci_device && !pci_device->bus_master_enabled;
             pci_device = pci_parent_get(pci_device))
        {
                pci_cfg_writew(pci_device, pci_cfg_readw(pci_device, PCI_CFG_COMMAND) | PCI_CFG_COMMAND_BUS_MASTER_EN,
                               PCI_CFG_COMMAND);
                pci_device->bus_master_enabled = true;
        }
}


/**
 * Disable bus master (DMA) for a PCI device. Only the device will be affected.
 * @param pci_device the PCI device
 */
void
pci_bus_master_disable(struct pci_device *pci_device)
{
        pci_cfg_writew(pci_device, pci_cfg_readw(pci_device, PCI_CFG_COMMAND) & ~PCI_CFG_COMMAND_BUS_MASTER_EN,
                       PCI_CFG_COMMAND);
        pci_device->bus_master_enabled = false;
}

