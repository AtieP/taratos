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


#include <lib/defs.h>
#include <lib/lists.h>
#include <drivers/bus.h>
#include <drivers/driver.h>
#include <uacpi/namespace.h>
#include <irq.h>


static inline u32
pci_sbdf(u16 seg, u8 bus, u8 dev, u8 fn)
{
        return ((u32) seg << 16)
                | ((u32) bus << 8)
                | ((u32) dev << 3)
                | ((u32) fn);
}


static inline u32
pci_sbf(u16 seg, u8 bus, u8 fn)
{
        return ((u32) seg << 16) | ((u32) bus << 8) | ((u32) fn);
}


static inline u16
pci_sbdf_seg(u32 sbdf)
{
        return sbdf >> 16;
}


static inline u8
pci_sbdf_bus(u32 sbdf)
{
        return (sbdf >> 8) & 0xff;
}


static inline u8
pci_sbdf_dev(u32 sbdf)
{
        return (sbdf >> 3) & 0x1f;
}


static inline u8
pci_sbdf_fn(u32 sbdf)
{
        return sbdf & 0x07;
}


static inline u16
pci_sbf_seg(u32 sbf)
{
        return sbf >> 16;
}


static inline u8
pci_sbf_bus(u32 sbf)
{
        return (sbf >> 8) & 0xff;
}


static inline u8
pci_sbf_fn(u32 sbf)
{
        return sbf & 0xff;
}


struct pci_segment {
        u16 id;
        void *cfg_base_addr;
        unsigned int bus_start, bus_end;
        struct dlist_node entry;
};


enum PCIBARType {
        PCI_BAR_UNKNOWN,
        PCI_BAR_MEM32,
        PCI_BAR_MEM32_PREF,
        PCI_BAR_MEM64,
        PCI_BAR_MEM64_PREF,
        PCI_BAR_IO
};


static inline bool
pci_bar_type_is_mem32(enum PCIBARType type)
{
        return PCI_BAR_UNKNOWN < type && type <= PCI_BAR_MEM32_PREF;
}


static inline bool
pci_bar_type_is_mem64(enum PCIBARType type)
{
        return PCI_BAR_MEM64 <= type && type <= PCI_BAR_MEM64_PREF;
}


static inline bool
pci_bar_type_is_io(enum PCIBARType type)
{
        return type == PCI_BAR_IO;
}


struct pci_bar {
        enum PCIBARType type;
        unsigned long long base;
        size_t size;
};


struct pci_capability {
        u16 capability;
        u16 offset;
        struct dlist_node node;
};


enum PCIDeviceType {
        PCI_DEVICE_UNKNOWN,
        PCI_DEVICE_ROOT_PORT,
        PCI_DEVICE_UPSTREAM_SWITCH_PORT,
        PCI_DEVICE_DOWNSTREAM_SWITCH_PORT,
        PCI_DEVICE_PCIE_PCI_BRIDGE,
        PCI_DEVICE_PCI_PCIE_BRIDGE, /* Hope to never see such thing */
        PCI_DEVICE_PCI_PCI_BRIDGE,
        PCI_DEVICE_LEGACY_ENDPOINT,
        PCI_DEVICE_EXPRESS_ENDPOINT,
        PCI_DEVICE_RCIEP,
        PCI_DEVICE_RCEV
};


static inline bool
pci_device_type_is_bridge(enum PCIDeviceType type)
{
        return PCI_DEVICE_UNKNOWN < type && type <= PCI_DEVICE_PCI_PCI_BRIDGE;
}


static inline bool
pci_device_type_is_endpoint(enum PCIDeviceType type)
{
        return PCI_DEVICE_LEGACY_ENDPOINT <= type && type <= PCI_DEVICE_RCEV;
}


static inline bool
pci_device_type_is_hotpluggable(enum PCIDeviceType type)
{
        return type != PCI_DEVICE_ROOT_PORT && type != PCI_DEVICE_RCIEP;
}


const char *pci_device_type_to_str(enum PCIDeviceType type);


#define PCI_BARS_MAX_NR 6


struct pci_device;
struct pci_root_bridge {
        uacpi_namespace_node *acpi_node;
        u8 bus;
        struct pci_segment *segment;
        struct node *node;
        bool hotplug_native_prefer;

        spinlock_t resource_lock;
        /* Freelist of resources */
        struct dlist_node io_resources;
        struct dlist_node mem32_resources;
        struct dlist_node mem64_resources;

        /* Inclusive */
        unsigned int bus_min;
        unsigned int bus_max;

        struct dlist_node entry;
};


struct pci_device_msi {
        bool bits64 : 1;
        bool per_vector_masking : 1;
        bool extended_data : 1;
        unsigned int vecs_available;
        unsigned int vecs_requested;
        
        u16 msg_cntl;
        u16 msg_addr;
        u16 msg_addr_hi;
        u16 msg_data;
        u16 msg_data_ext;
        u16 mask_bits;
        u16 pending_bits;
};


struct pci_device_msix {

};


struct pci_device_pcie_data {

};


struct pci_hotplug_native {
        u16 slot, port;
        bool attention_button_present : 1;
        bool power_controller_present : 1;
        bool mrl_sensor_present : 1;
        bool attention_indicator_present : 1;
        bool power_indicator_present : 1;
};


struct pci_device_sriov_data {
        unsigned int sriov_off;
        unsigned int num_vfs;
        unsigned int total_vfs;
        unsigned int first_vf;
        unsigned int stride_vf;
        unsigned int device_id_vf;
        unsigned int dependency_link_pf;
        bool ari_capable;
        struct pci_bar vbars[PCI_BARS_MAX_NR];
        struct dlist_node vfs;
};


struct pci_bridge_information {
        u32 primary_bus;
        u32 secondary_bus;
        u32 subordinate_bus;

        /* Whether secondary and subordinate bus numbers have been allocated */
        bool bus_nrs_allocated;

        /* Freelist of resources */
        struct dlist_node io_resources;
        struct dlist_node mem32_resources;
        struct dlist_node mem64_resources;
        /* Ranges are inclusive. */
        u32 io_base, io_limit;
        u64 mem_base, mem_limit;        /* Memory is always 32 bit addresses. */
        u64 pref_base, pref_limit;      /* Can be 32 bit or 64 bit. */

        /* Whether these kind of resources can be forwarded */
        bool io : 1, io32 : 1, pref : 1, pref64 : 1;
        
        /* Whether these resources are actually being forwarded */
        bool io_present : 1, mem_present : 1, pref_present : 1;

        /* Whether the bridge can forward requests to ARI enabled devices */
        bool ari_forwarding : 1;
        /* Whether ARI forwarding is enabled */
        bool ari_forwarding_enabled : 1;
};


struct pci_device {
        spinlock_t lock;
        enum PCIDeviceType type;

        u32 address;

        u16 vendor_id;
        u16 device_id;
        u8 base_class_code, sub_class_code, programming_interface;

        union {
                struct dlist_node functions;            /* For function = 0 */
                struct dlist_node functions_node;       /* For function > 0 */
        };

        unsigned int bars_nr;
        struct pci_bar bars[PCI_BARS_MAX_NR];

        struct dlist_node capabilities;
        struct dlist_node extended_capabilities;

        struct device *device;
        struct pci_device *master_function;
        struct pci_root_bridge *root_bridge;
        uacpi_namespace_node *acpi_node;

        union {
                /* if ->type_1_header is false */
                struct {
                        u16 subsystem_vendor;
                        u16 subsystem_device;
                } endpoint_information;
                /* if ->type_1_header is true */
                struct pci_bridge_information bridge_information;
        };

        struct pci_device_msi msi_info;
        struct pci_device_msix msix_info;
        struct irq_descriptor_group *msi_group;

        struct pci_hotplug_native hotplug_native_info;

        bool in_root_bridge : 1;
        bool ari_enabled : 1;   /* Controls the format of the address in cfg io */
        bool mulifunction : 1;
        bool type_1_header : 1;
        bool is_pcie : 1;

        bool mem_enabled : 1;
        bool io_enabled : 1;
        bool bus_master_enabled : 1;
        bool perr_enabled : 1;
        bool serr_enabled : 1;

        bool msi_supported : 1;
        bool msix_supported : 1;
        bool msi_enabled : 1;
        bool msix_enabled : 1;

        bool is_slot : 1;
        bool hotplug_acpi_capable : 1;
        bool hotplug_native_capable : 1;

        bool iommu_setup : 1;
        bool function_acs : 1;

        bool ats_supported : 1;
        bool pasid_supported : 1;
        bool pasid_x_supported : 1;
        bool pasid_s_supported : 1;

        bool ats_enabled : 1;
        bool pasid_enabled : 1;

        bool is_pf : 1;
        bool is_vf : 1;

        unsigned int pasid_max;
        unsigned int ats_queue_depth;

        /* SR-IOV information */
        struct pci_device *pf;
        union {
                /* Applicable if is_pf */
                struct pci_device_sriov_data sriov_data;
                /* Applicable if is_vf */
                struct {
                        unsigned int vf_nr;
                        struct dlist_node vf_node;
                };
        };

        void *private_data;
};


static inline u8
pci_addr_fn(struct pci_device *pci_device)
{
        return pci_device->ari_enabled ? pci_sbdf_fn(pci_device->address)
                                       : pci_sbf_fn(pci_device->address);
}


extern struct bus pci_bus;


static inline bool
device_is_pci(struct device *device)
{
        return device->bus == &pci_bus;
}


void pci_early_init(void);
void pci_init(void);


#define PCI_CFG_VENDOR 0x00
#define PCI_CFG_DEVICE 0x02

#define PCI_CFG_COMMAND 0x04
#define PCI_CFG_COMMAND_IO_EN   (1 << 0)
#define PCI_CFG_COMMAND_MEM_EN  (1 << 1)
#define PCI_CFG_COMMAND_BUS_MASTER_EN (1 << 2)
#define PCI_CFG_COMMAND_PERR_EN (1 << 6)
#define PCI_CFG_COMMAND_SERR_EN (1 << 8)
#define PCI_CFG_COMMAND_INT_DIS (1 << 10)

#define PCI_CFG_STATUS 0x06
#define PCI_CFG_STATUS_INT_STATUS (1 << 3)
#define PCI_CFG_STATUS_CAPLIST (1 << 4)
#define PCI_CFG_STATUS_MASTER_PERR (1 << 8)
#define PCI_CFG_STATUS_SIGNALED_TARGET_ABORT (1 << 11)
#define PCI_CFG_STATUS_RECEIVED_TARGET_ABORT (1 << 12)
#define PCI_CFG_STATUS_RECEIVED_MASTER_ABORT (1 << 13)
#define PCI_CFG_STATUS_SIGNALED_SYSTEM_ERROR (1 << 14)

#define PCI_CFG_REVISION 0x08
#define PCI_CFG_CLASS_CODE 0x09
#define PCI_CFG_CACHE_LINE_SIZE 0x0c
#define PCI_CFG_LATENCY_TIMER 0x0d

#define PCI_CFG_HEADER_TYPE 0x0e

#define PCI_CFG_HEADER_LAYOUT_MASK 0x3f
#define PCI_CFG_HEADER_LAYOUT_TYPE_0 0
#define PCI_CFG_HEADER_LAYOUT_TYPE_1 1
#define PCI_CFG_HEADER_MULTIFUNCTION (1 << 7)

#define PCI_CFG_BAR 0x10

#define PCI_CFG_CAP_PTR 0x34
#define PCI_CAP_ID_OFF 0x00
#define PCI_CAP_NEXT_OFF 0x01

#define PCI_CFG_CAP_MASK ~0x03

#define PCI_CFG_INT_PIN 0x3d

#define PCI_CFG_T0_SUBSYS_VENDOR 0x2c
#define PCI_CFG_T0_SUBSYS_DEVICE 0x3e

#define PCI_CFG_T1_PRIMARY_BUS 0x18
#define PCI_CFG_T1_SECONDARY_BUS 0x19
#define PCI_CFG_T1_SUBORDINATE_BUS 0x1a
#define PCI_CFG_T1_SECONDARY_LATENCY_TIMER 0x1b
#define PCI_CFG_T1_IO_BASE 0x1c
#define PCI_CFG_T1_IO_LIMIT 0x1d
#define PCI_CFG_T1_SECONDARY_STATUS 0x1e
#define PCI_CFG_T1_MEMORY_BASE 0x20
#define PCI_CFG_T1_MEMORY_LIMIT 0x22
#define PCI_CFG_T1_PREF_MEMORY_BASE 0x24
#define PCI_CFG_T1_PREF_MEMORY_LIMIT 0x26
#define PCI_CFG_T1_PREF_MEMORY_BASE_U32 0x28
#define PCI_CFG_T1_PREF_MEMORY_LIMIT_U32 0x2c

#define PCI_CFG_T1_BRIDGE_CONTROL 0x3e
#define PCI_CFG_T1_BRIDGE_CONTROL_PERR_EN (1 << 0)
#define PCI_CFG_T1_BRIDGE_CONTROL_SERR_EN (1 << 1)

#define PCI_EXT_CAP 0x100
#define PCI_EXT_CAP_ID_MASK 0xffff
#define PCI_EXT_CAP_REVISION_SHIFT 16
#define PCI_EXT_CAP_REVISION_MASK 0x0f
#define PCI_EXT_CAP_NEXT_CAP_OFF_SHIFT 20
#define PCI_EXT_CAP_NEXT_CAP_OFF_MASK 0x0ffc

#define PCI_BAR_MEMORY_SPACE_MASK 0x01
#define PCI_BAR_MEMORY_SPACE 0x00

#define PCI_BAR_MEMORY_TYPE_MASK 0x0f
#define PCI_BAR_MEMORY_TYPE_MEM32 0x00
#define PCI_BAR_MEMORY_TYPE_MEM64 0x04
#define PCI_BAR_MEMORY_TYPE_PREF32 0x08
#define PCI_BAR_MEMORY_TYPE_PREF64 0x0c

#define PCI_BAR_IO_SPACE_MASK 0x03
#define PCI_BAR_IO_SPACE 0x01

#define PCI_CAP_MSI 0x05
#define PCI_MSI_CNTL 0x02
#define PCI_MSI_CNTL_ENABLE 0x01
#define PCI_MSI_CNTL_VECTORS_SHIFT 1
#define PCI_MSI_CNTL_VECTORS_MASK 0x07
#define PCI_MSI_CNTL_VECTORS_ENABLE_SHIFT 4
#define PCI_MSI_CNTL_VECTORS_ENABLE_MASK 0x07
#define PCI_MSI_CNTL_64_CAPABLE (1 << 7)
#define PCI_MSI_CNTL_PER_VECTOR_MASKING (1 << 8)
#define PCI_MSI_CNTL_EXTENDED_MSG_DATA_CAP (1 << 9)
#define PCI_MSI_CNTL_EXTENDED_MSG_DATA_EN (1 << 10)
#define PCI_MSI_MSG_ADDR 0x04
#define PCI_MSI_MSG_DATA 0x08
#define PCI_MSI_EXT_MSG_DATA 0x0a
#define PCI_MSI_MASK_BITS 0x0c
#define PCI_MSI_PENDING_BITS 0x10
#define PCI_MSI_64_MSG_ADDR 0x04
#define PCI_MSI_64_MSG_ADDR_UPPER 0x08
#define PCI_MSI_64_MSG_DATA 0x0c
#define PCI_MSI_64_EXT_MSG_DATA 0x0e
#define PCI_MSI_64_MASK_BITS 0x10
#define PCI_MSI_64_PENDING_BITS 0x14


#define PCI_CAP_MSIX 0x11
#define PCI_MSIX_CNTL 0x02
#define PCI_MSIX_CNTL_MASK (1 << 14)
#define PCI_MSIX_CNTL_EN (1 << 15)


#define PCI_CAP_PCIE 0x10
#define PCI_CAP_PCIE_PCIE_CAP 0x02
#define PCI_CAP_PCIE_PCIE_CAP_PORT_TYPE_SHIFT 4
#define PCI_CAP_PCIE_PCIE_CAP_PORT_TYPE_MASK 0x0f
#define PCI_CAP_PCIE_PCIE_PORT_TYPE_PCIE_ENDPOINT 0x00
#define PCI_CAP_PCIE_PCIE_PORT_TYPE_PCIE_LEGACY_ENDPOINT 0x01
#define PCI_CAP_PCIE_PCIE_PORT_TYPE_RCIEP 0x09
#define PCI_CAP_PCIE_PCIE_PORT_TYPE_RCEV 0x0a
#define PCI_CAP_PCIE_PCIE_PORT_TYPE_ROOT_PORT 0x04
#define PCI_CAP_PCIE_PCIE_PORT_TYPE_SWITCH_UPSTREAM_PORT 0x05
#define PCI_CAP_PCIE_PCIE_PORT_TYPE_SWITCH_DOWNSTREAM_PORT 0x06
#define PCI_CAP_PCIE_PCIE_PORT_TYPE_PCIE_PCI_BRIDGE 0x07
#define PCI_CAP_PCIE_PCIE_PORT_TYPE_PCI_PCIE_BRIDGE 0x08
#define PCI_CAP_PCIE_PCIE_CAP_INTERRUPT_MSG_SHIFT 9
#define PCI_CAP_PCIE_PCIE_CAP_INTERRIPT_MSG_MASK 0x1f
#define PCI_CAP_PCIE_DEV_CAP_2 0x24
#define PCI_CAP_PCIE_DEV_CAP_2_ARIFWD (1 << 5)
#define PCI_CAP_PCIE_DEV_CNTL_2 0x28
#define PCI_CAP_PCIE_DEV_CNTL_2_ARIFWD (1 << 5)


#define PCI_CAP_PCIE_ACS_CAP 0x0d
#define PCI_CAP_PCIE_ACS_CAP_REG 0x04
#define PCI_CAP_PCIE_ACS_CAP_REG_ACS_SRC_VALIDATION (1 << 0)
#define PCI_CAP_PCIE_ACS_CAP_REG_ACS_TRANSLATION_BLOCKING (1 << 1)
#define PCI_CAP_PCIE_ACS_CAP_REG_ACS_P2P_REQUEST_REDIRECT (1 << 2)
#define PCI_CAP_PCIE_ACS_CAP_REG_ACS_P2P_COMPLETION_REDIRECT (1 << 3)
#define PCI_CAP_PCIE_ACS_CAP_REG_ACS_P2P_UPSTREAM_FORWARDING (1 << 4)
#define PCI_CAP_PCIE_ACS_CAP_REG_ACS_P2P_EGRESS_CONTROL (1 << 5)
#define PCI_CAP_PCIE_ACS_CAP_REG_ACS_DIRECT_TRANSLATED_P2P (1 << 6)
#define PCI_CAP_PCIE_ACS_CAP_REG_ACS_ENHANCED_CAPABILITY (1 << 7)
#define PCI_CAP_PCIE_ACS_CAP_REG_EGRESS_CONTROL_VECTOR_SIZE_SHIFT 8
#define PCI_CAP_PCIE_ACS_CAP_REG_EGRESS_CONTROL_VECTOR_SIZE_MASK 0xff
#define PCI_CAP_PCIE_ACS_CNTL_REG 0x06
#define PCI_CAP_PCIE_ACS_CNTL_SOURCE_VALIDATION_EN (1 << 0)
#define PCI_CAP_PCIE_ACS_CNTL_TRANSLATION_BLOCKING_EN (1 << 1)
#define PCI_CAP_PCIE_ACS_CNTL_P2P_REQUEST_REDIRECT_EN (1 << 2)
#define PCI_CAP_PCIE_ACS_CNTL_P2P_COMPLETION_REDIRECT_EN (1 << 3)
#define PCI_CAP_PCIE_ACS_CNTL_UPSTREAM_FORWARDING_EN (1 << 4)
#define PCI_CAP_PCIE_ACS_CNTL_P2P_EGRESS_CONTROL_EN (1 << 5)
#define PCI_CAP_PCIE_ACS_CNTL_P2P_DIRECT_TRANSLATED_P2P_EN (1 << 6)
#define PCI_CAP_PCIE_ACS_CNTL_IO_REQUEST_BLOCKING_EN (1 << 7)
#define PCI_CAP_PCIE_ACS_CNTL_DSP_MEMORY_TARGET_ACCESS_CNTL_MASK 0x03
#define PCI_CAP_PCIE_ACS_CNTL_DSP_MEMORY_TARGET_ACCESS_CNTL_SHIFT 8
#define PCI_CAP_PCIE_ACS_CNTL_DSP_MEMORY_TARGET_ACCESS_CNTL_DIRECT_EN 0
#define PCI_CAP_PCIE_ACS_CNTL_DSP_MEMORY_TARGET_ACCESS_CNTL_REQUEST_BLOCKING_EN 1
#define PCI_CAP_PCIE_ACS_CNTL_DSP_MEMORY_TARGET_ACCESS_CNTL_REQUEST_REDIRECT_EN 2
#define PCI_CAP_PCIE_ACS_CNTL_USP_MEMORY_TARGET_ACCESS_CNTL_MASK 0x03
#define PCI_CAP_PCIE_ACS_CNTL_USP_MEMORY_TARGET_ACCESS_CNTL_SHIFT 10
#define PCI_CAP_PCIE_ACS_CNTL_USP_MEMORY_TARGET_ACCESS_CNTL_DIRECT_EN 0
#define PCI_CAP_PCIE_ACS_CNTL_USP_MEMORY_TARGET_ACCESS_CNTL_REQUEST_BLOCKING_EN 1
#define PCI_CAP_PCIE_ACS_CNTL_USP_MEMORY_TARGET_ACCESS_CNTL_REQUEST_REDIRECT_EN 2
#define PCI_CAP_PCIE_ACS_CNTL_UNCLAIMED_REQUEST_REDIRECT_CNTL (1 << 12)


#define PCI_CAP_PCIE_ARI_CAP 0x0e


#define PCI_CAP_PCIE_ATS_CAP 0x0f
#define PCI_CAP_PCIE_ATS_CAP_REG 0x04
#define PCI_CAP_PCIE_ATS_CAP_INVALIDATE_QUEUE_DEPTH_MASK 0x1f
#define PCI_CAP_PCIE_ATS_CNTL_REG 0x06
#define PCI_CAP_PCIE_ATS_CNTL_STU_MASK 0x1f
#define PCI_CAP_PCIE_ATS_CNTL_STU_SHIFT 0
#define PCI_CAP_PCIE_ATS_CNTL_STU_4096 0
#define PCI_CAP_PCIE_ATS_CNTL_ENABLE (1 << 15)


#define PCI_CAP_PCIE_SRIOV_CAP 0x10
#define PCI_CAP_PCIE_SRIOV_CAP_REG 0x04
#define PCI_CAP_PCIE_SRIOV_CNTL_REG 0x08
#define PCI_CAP_PCIE_SRIOV_CNTL_VF_ENABLE (1 << 0)
#define PCI_CAP_PCIE_SRIOV_CNTL_VF_MSE (1 << 3)
#define PCI_CAP_PCIE_SRIOV_CNTL_ARI_CAPABLE (1 << 4)
#define PCI_CAP_PCIE_SRIOV_CNTL_STATUS 0x12
#define PCI_CAP_PCIE_SRIOV_INITIALVFS 0x0c
#define PCI_CAP_PCIE_SRIOV_TOTALVFS 0x0e
#define PCI_CAP_PCIE_SRIOV_NUMVFS 0x10
#define PCI_CAP_PCIE_SRIOV_FUNCTION_DEPENDENCY_LINK 0x12
#define PCI_CAP_PCIE_SRIOV_FIRSTVFS 0x14
#define PCI_CAP_PCIE_SRIOV_VF_STRIDE 0x16
#define PCI_CAP_PCIE_SRIOV_VF_DEVICE_ID 0x1a
#define PCI_CAP_PCIE_SRIOV_SUP_PAGE_SIZES 0x1c
#define PCI_CAP_PCIE_SRIOV_SYSTEM_PAGE_SIZE 0x20
#define PCI_CAP_PCIE_SRIOV_VF_BAR 0x24
#define PCI_CAP_PCIE_SRIOV_MIGRATION_STATE 0x3c


#define PCI_CAP_PCIE_PASID_CAP 0x1b
#define PCI_CAP_PCIE_PASID_CAP_REG 0x04
#define PCI_CAP_PCIE_PASID_CAP_X_SUP (1 << 1)
#define PCI_CAP_PCIE_PASID_CAP_S_SUP (1 << 2)
#define PCI_CAP_PCIE_PASID_CAP_WIDTH_SHIFT 8
#define PCI_CAP_PCIE_PASID_CAP_WIDTH_MASK 0x1f
#define PCI_CAP_PCIE_PASID_CNTL_REG 0x06
#define PCI_CAP_PCIE_PASID_CNTL_PASID_EN (1 << 0)
#define PCI_CAP_PCIE_PASID_CNTL_X_EN (1 << 1)
#define PCI_CAP_PCIE_PASID_CNTL_S_EN (1 << 2)


u8 pci_cfg_readb_raw(u32 pci_id, u16 offset);
u16 pci_cfg_readw_raw(u32 pci_id, u16 offset);
u32 pci_cfg_readd_raw(u32 pci_id, u16 offset);
void pci_cfg_writeb_raw(u32 pci_id, u8 data, u16 offset);
void pci_cfg_writew_raw(u32 pci_id, u16 data, u16 offset);
void pci_cfg_writed_raw(u32 pci_id, u32 data, u16 offset);

u8 pci_cfg_readb_ari_raw(u32 pci_id, u16 offset);
u16 pci_cfg_readw_ari_raw(u32 pci_id, u16 offset);
u32 pci_cfg_readd_ari_raw(u32 pci_id, u16 offset);
void pci_cfg_writeb_ari_raw(u32 pci_id, u8 data, u16 offset);
void pci_cfg_writew_ari_raw(u32 pci_id, u16 data, u16 offset);
void pci_cfg_writed_ari_raw(u32 pci_id, u32 data, u16 offset);


static inline u8
pci_cfg_readb(struct pci_device *pci_device, u16 offset)
{
        return pci_cfg_readb_raw(pci_device->address, offset);
}


static inline u16
pci_cfg_readw(struct pci_device *pci_device, u16 offset)
{
        return pci_cfg_readw_raw(pci_device->address, offset);
}


static inline u32
pci_cfg_readd(struct pci_device *pci_device, u16 offset)
{
        return pci_cfg_readd_raw(pci_device->address, offset);
}


static inline void
pci_cfg_writeb(struct pci_device *pci_device, u8 data, u16 offset)
{
        return pci_cfg_writeb_raw(pci_device->address, data, offset);
}


static inline void
pci_cfg_writew(struct pci_device *pci_device, u16 data, u16 offset)
{
        return pci_cfg_writew_raw(pci_device->address, data, offset);
}


static inline void
pci_cfg_writed(struct pci_device *pci_device, u32 data, u16 offset)
{
        return pci_cfg_writed_raw(pci_device->address, data, offset);
}


int pci_msi_vectors_capable(struct pci_device *pci_device);
int pci_msi_vectors_request(struct pci_device *pci_device, unsigned int vectors);

int pci_msi_irqs_register(struct pci_device *pci_device, unsigned int vectors_requested);
int pci_msix_irq_register(struct pci_device *pci_device, unsigned int vector);

void pci_memory_enable(struct pci_device *pci_device);
void pci_memory_disable(struct pci_device *pci_device);
void pci_io_enable(struct pci_device *pci_device);
void pci_io_disable(struct pci_device *pci_device);
void pci_bus_master_enable(struct pci_device *pci_device);
void pci_bus_master_disable(struct pci_device *pci_device);

void *pci_bar_map(struct pci_device *pci_device, unsigned int bar);

static inline struct pci_device *
pci_parent_get(struct pci_device *pci_device)
{
        struct device *device = device_parent_get(pci_device->device);
        if (device) {
                return (struct pci_device *) device->bus_data;
        } else {
                return nullptr;
        }
}


struct pci_device *pci_device_find_by_addr(u32 address);
struct pci_device *pci_device_find_by_acpi_node(uacpi_namespace_node *acpi_node);

struct pci_capability *pci_device_find_capability(struct pci_device *pci_device, u8 capability_id);
struct pci_capability *pci_device_find_extended_capability(struct pci_device *pci_device, u16 capability_id);


struct pci_driver_ops {
        /* Called with the bus lock */
        int (*setup)(struct pci_device *);
        int (*remove)(struct pci_device *);
};


#define PCI_SUBCLASS_ANY
struct pci_driver_ids {
        u16 vendor;
        u16 device;
        u8 class, subclass, interface;
};

struct pci_driver {
        const char *name;
        struct pci_driver_ops *ops;
        struct pci_driver_ids *ids;
        unsigned int ids_count;
        struct driver *driver;
};

void pci_driver_register(struct pci_driver *pci_driver);

void pci_ats_enable(struct pci_device *pci_device);
void pci_ats_disable(struct pci_device *pci_device);

void pci_pasid_enable(struct pci_device *pci_device);
void pci_pasid_disable(struct pci_device *pci_device);

int pci_sriov_vfs_set(struct pci_device *pci_device, unsigned int vfs);

