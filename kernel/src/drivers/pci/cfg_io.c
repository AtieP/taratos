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


static inline void *
pci_cfg_addr_sbf(struct pci_segment *seg, u32 sbf, u16 offset)
{       
        return seg->cfg_base_addr +
                ((unsigned int) (pci_sbf_bus(sbf) - seg->bus_start) << 20)
                + ((unsigned int) pci_sbf_fn(sbf) << 12)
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
}                                                                       \
size pci_cfg_read##suffix##_ari_raw(u32 pci_id, u16 offset)             \
{                                                                       \
        struct pci_segment *seg = pci_seg_bus_segment(                  \
                                  pci_sbf_seg(pci_id),                  \
                                  pci_sbf_bus(pci_id));                 \
        if (seg) {                                                      \
                return mmread(pci_cfg_addr_sbf(seg, pci_id, offset));   \
        } else {                                                        \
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
}                                                                       \
void pci_cfg_write##suffix##_ari_raw(u32 pci_id, size data, u16 offset) \
{                                                                       \
        struct pci_segment *seg = pci_seg_bus_segment(                  \
                                  pci_sbf_seg(pci_id),                  \
                                  pci_sbf_bus(pci_id));                 \
        if (seg) {                                                      \
                mmwrite(pci_cfg_addr_sbf(seg, pci_id, offset), data);   \
        }                                                               \
}


pci_cfg_read(b, u8, readb)
pci_cfg_read(w, u16, readw)
pci_cfg_read(d, u32, readd)

pci_cfg_write(b, u8, writeb)
pci_cfg_write(w, u16, writew)
pci_cfg_write(d, u32, writed)


static void
pci_device_create_cfg_read_capabilities(struct pci_device *pci_device, u8 caps_off)
{
        struct pci_capability *capability;
        u8 cap;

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


static void
pci_device_create_cfg_read_extended_capabilities(struct pci_device *pci_device)
{
        struct pci_capability *capability;
        u16 caps_off = 0x100;
        u32 cap_hdr;

        while (caps_off) {
                cap_hdr = pci_cfg_readd(pci_device, caps_off);

                capability = malloc(sizeof(struct pci_capability), OBJECT_ALLOC_NO_FAIL | OBJECT_ALLOC_ZERO);
                capability->capability = cap_hdr & PCI_EXT_CAP_ID_MASK;
                capability->offset = caps_off;
                dlist_add_tail(&pci_device->extended_capabilities, &capability->node);

                caps_off = (cap_hdr >> PCI_EXT_CAP_NEXT_CAP_OFF_SHIFT) & PCI_EXT_CAP_NEXT_CAP_OFF_MASK;
        }
}


static int
pci_device_create_cfg_read_bar(struct pci_device *pci_device, unsigned int idx)
{
        unsigned int next_idx = idx + 1;
        u16 bar_off = PCI_CFG_BAR + idx * 4;
        u32 bar_data_orig, bar_data_orig_hi = 0, bar_data, bar_data_hi;
        struct pci_bar *bar = &pci_device->bars[idx];

        bar_data_orig = pci_cfg_readd(pci_device, bar_off);
        if ((bar_data_orig & PCI_BAR_MEMORY_SPACE_MASK) == PCI_BAR_MEMORY_SPACE) {
                switch (bar_data_orig & PCI_BAR_MEMORY_TYPE_MASK) {
                        case PCI_BAR_MEMORY_TYPE_MEM32:
                                bar->type = PCI_BAR_MEM32;
                                break;
                        case PCI_BAR_MEMORY_TYPE_MEM64:
                                bar->type = PCI_BAR_MEM64;
                                bar_data_orig_hi = pci_cfg_readd(pci_device, bar_off + 4);
                                next_idx++;
                                break;
                        case PCI_BAR_MEMORY_TYPE_PREF32:
                                bar->type = PCI_BAR_MEM32_PREF;
                                break;
                        case PCI_BAR_MEMORY_TYPE_PREF64:
                                bar->type = PCI_BAR_MEM64_PREF;
                                bar_data_orig_hi = pci_cfg_readd(pci_device, bar_off + 4);
                                next_idx++;
                                break;
                        default:
                                return next_idx;

                }
        } else if ((bar_data_orig & PCI_BAR_IO_SPACE_MASK) == PCI_BAR_IO_SPACE) {
                bar->type = PCI_BAR_IO;
        } else {
                return next_idx;
        }

        pci_cfg_writed(pci_device, ~0U, bar_off);
        bar_data = pci_cfg_readd(pci_device, bar_off);
        if (bar_data == 0) {
                /* BAR is hardwired to 0, it is not implemented. */
                return next_idx;
        }
        pci_cfg_writed(pci_device, bar_data_orig, bar_off);

        if (pci_bar_type_is_mem64(bar->type)) {
                bar_data_orig_hi = pci_cfg_readd(pci_device, bar_off + 4);
                pci_cfg_writed(pci_device, ~0U, bar_off + 4);
                bar_data_hi = pci_cfg_readd(pci_device, bar_off + 4);
                pci_cfg_writed(pci_device, bar_data_orig_hi, bar_off + 4);
                bar->size = ~(((u64) bar_data_hi << 32) | bar_data) + 1;
        } else {
                bar->size = ~bar_data + 1;
        }

        bar->base = ((unsigned long long) bar_data_orig_hi << 32) | bar_data_orig;

        if (pci_bar_type_is_io(bar->type)) {
                bar->base &= ~((unsigned long long) PCI_BAR_IO_SPACE_MASK);
        } else {
                bar->base &= ~((unsigned long long) PCI_BAR_MEMORY_TYPE_MASK | PCI_BAR_MEMORY_SPACE_MASK);
        }

        return next_idx;
}


static void
pci_device_create_cfg_read_bars(struct pci_device *pci_device)
{
        unsigned int idx, bars_nr;
        bool io_enabled = pci_device->io_enabled, mem_enabled = pci_device->mem_enabled;

        bars_nr = pci_device->type_1_header ? 2 : PCI_BARS_MAX_NR;
        pci_device->bars_nr = bars_nr;

        if (io_enabled) {
                pci_io_disable(pci_device);
        }
        if (mem_enabled) {
                pci_memory_disable(pci_device);
        }

        for (idx = 0; idx < bars_nr; ) {
                idx = pci_device_create_cfg_read_bar(pci_device, idx);
        }

        if (io_enabled) {
                pci_io_enable(pci_device);
        }
        if (mem_enabled) {
                pci_memory_enable(pci_device);
        }

        for (idx = 0; idx < bars_nr; idx++) {
                if (pci_device->bars[idx].type != PCI_BAR_UNKNOWN) {
                        if (pci_bar_type_is_mem64(pci_device->bars[idx].type)) {
                                idx++;
                        }
                }
        }
}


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


static void
pci_device_create_cfg_read_msix(struct pci_device *pci_device)
{
        struct pci_capability *msix_cap = pci_device_find_extended_capability(pci_device, PCI_CAP_MSIX);
        if (msix_cap) {
                print("has msix\n");
                pci_cfg_writew(pci_device, 0, msix_cap->offset + PCI_MSIX_CNTL); /*disable msix*/
        }
}


static void
pci_device_create_cfg_read_pcie_data(struct pci_device *pci_device)
{
        struct pci_capability *pcie_cap = pci_device_find_capability(pci_device, PCI_CAP_PCIE);
        struct pci_device *pci_parent;
        u16 pcie_data, device_type;

        if (!pcie_cap) {
                pci_parent = pci_parent_get(pci_device);
                /* This is kinda weird */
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
        pcie_data = pci_cfg_readw(pci_device, pcie_cap->offset + PCI_CAP_PCIE_PCIE_CAP);
        device_type = (pcie_data >> PCI_CAP_PCIE_PCIE_PORT_TYPE_SHIFT) & PCI_CAP_PCIE_PCIE_PORT_TYPE_MASK;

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



int
pci_device_create_cfg_read(struct pci_device *pci_device)
{
        u8 header_type;
        u16 caps_off;
        u16 command;

        pci_device->vendor_id = pci_cfg_readw(pci_device, PCI_CFG_VENDOR);
        pci_device->device_id = pci_cfg_readw(pci_device, PCI_CFG_DEVICE);

        pci_device->base_class_code = pci_cfg_readb(pci_device, PCI_CFG_CLASS_CODE + 2);
        pci_device->sub_class_code = pci_cfg_readb(pci_device, PCI_CFG_CLASS_CODE + 1);
        pci_device->programming_interface = pci_cfg_readb(pci_device, PCI_CFG_CLASS_CODE);
 
        header_type = pci_cfg_readb(pci_device, PCI_CFG_HEADER_TYPE);
        pci_device->mulifunction = header_type & PCI_CFG_HEADER_MULTIFUNCTION;
        pci_device->type_1_header = (header_type & PCI_CFG_HEADER_LAYOUT_MASK) == PCI_CFG_HEADER_LAYOUT_TYPE_1;

        if (pci_device->type_1_header) {
                pci_device->bridge_information.primary_bus
                        = pci_cfg_readb(pci_device, PCI_CFG_T1_PRIMARY_BUS);
                pci_device->bridge_information.secondary_bus
                        = pci_cfg_readb(pci_device, PCI_CFG_T1_SECONDARY_BUS);
                pci_device->bridge_information.subordinate_bus
                        = pci_cfg_readb(pci_device, PCI_CFG_T1_SUBORDINATE_BUS);
                pci_device->type = PCI_DEVICE_ROOT_PORT;
        }

        command = pci_cfg_readw(pci_device, PCI_CFG_COMMAND);
        pci_device->io_enabled = command & PCI_CFG_COMMAND_IO_EN;
        pci_device->mem_enabled = command & PCI_CFG_COMMAND_MEM_EN;
        pci_device->bus_master_enabled = command & PCI_CFG_COMMAND_BUS_MASTER_EN;        

        if (pci_cfg_readb(pci_device, PCI_CFG_STATUS) & PCI_CFG_STATUS_CAPLIST) {
                caps_off = pci_cfg_readb(pci_device, PCI_CFG_CAP_PTR) & PCI_CFG_CAP_MASK;
                pci_device_create_cfg_read_capabilities(pci_device, caps_off);
        }

        if (pci_cfg_readd(pci_device, PCI_EXT_CAP) != 0xffffffff) {
                pci_device_create_cfg_read_extended_capabilities(pci_device);
        }

        pci_device_create_cfg_read_bars(pci_device);
        pci_device_create_cfg_read_msi(pci_device);
        pci_device_create_cfg_read_msix(pci_device);
        pci_device_create_cfg_read_pcie_data(pci_device);

        return 0;
}


void
pci_memory_enable(struct pci_device *pci_device)
{
        for (pci_device; pci_device && !pci_device->mem_enabled;
             pci_device = pci_parent_get(pci_device))
        {
                pci_cfg_writew(pci_device, pci_cfg_readw(pci_device, PCI_CFG_COMMAND) | PCI_CFG_COMMAND_MEM_EN,
                               PCI_CFG_COMMAND);
                pci_device->mem_enabled = true;
        }
}


void
pci_memory_disable(struct pci_device *pci_device)
{
        pci_cfg_writew(pci_device, pci_cfg_readw(pci_device, PCI_CFG_COMMAND) & ~PCI_CFG_COMMAND_MEM_EN,
                       PCI_CFG_COMMAND);
        pci_device->mem_enabled = false;
}


void
pci_io_enable(struct pci_device *pci_device)
{       
        for (pci_device; pci_device && !pci_device->io_enabled;
             pci_device = pci_parent_get(pci_device))
        {
                pci_cfg_writew(pci_device, pci_cfg_readw(pci_device, PCI_CFG_COMMAND) | PCI_CFG_COMMAND_IO_EN,
                               PCI_CFG_COMMAND);
                pci_device->io_enabled = true;
        } 
}


void
pci_io_disable(struct pci_device *pci_device)
{
        pci_cfg_writew(pci_device, pci_cfg_readw(pci_device, PCI_CFG_COMMAND) & ~PCI_CFG_COMMAND_IO_EN,
                       PCI_CFG_COMMAND);
        pci_device->io_enabled = false;
}


void
pci_bus_master_enable(struct pci_device *pci_device)
{
        for (pci_device; pci_device && !pci_device->bus_master_enabled;
             pci_device = pci_parent_get(pci_device))
        {
                pci_cfg_writew(pci_device, pci_cfg_readw(pci_device, PCI_CFG_COMMAND) | PCI_CFG_COMMAND_BUS_MASTER_EN,
                               PCI_CFG_COMMAND);
                pci_device->bus_master_enabled = true;
        }
}


void
pci_bus_master_disable(struct pci_device *pci_device)
{
        pci_cfg_writew(pci_device, pci_cfg_readw(pci_device, PCI_CFG_COMMAND) & ~PCI_CFG_COMMAND_BUS_MASTER_EN,
                       PCI_CFG_COMMAND);
        pci_device->bus_master_enabled = false;
}

