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

#include <stdarg.h>
#include <drivers/pci/pci.h>
#include <lib/lists.h>


struct amd_iommu_recommended_settings {
        /* Hyper-transport settings */
        bool ht_tun_en          : 1;
        bool ht_pass_pw         : 1;
        bool ht_res_pass_pw     : 1;
        bool ht_isoc            : 1;
        bool ht_coherent        : 1;
};


struct amd_iommu_features {
        bool invalidate_all_supported           : 1;

        bool ht_supported                       : 1; /* Hypertransport */

        bool hat_supported                      : 1; /* AKA, can we remap DMA? */

        bool gt_supported                       : 1;
        bool gio_supported                      : 1; /* Treat no PASID as PASID = 0 */
        bool nx_supported                       : 1; /* U/S and N/X supported for TLPs with PASID */
        bool us_supported                       : 1; /* Can lockdown supervisor pages */
        bool ats_supported                      : 1;
        bool ppr_supported                      : 1;

        bool int_tr_supported                   : 1;
        bool x2apic_int_tr_supported            : 1;
        bool gvapic_supported                     : 1;
        bool gappi_supported                    : 1;

        bool performance_counters_supported     : 1;

        bool smi_filter_supported               : 1;

        unsigned char host_address_levels_max;
        unsigned char guest_address_levels_max;

        unsigned int pasid_max;
        unsigned int gcr3_max_levels;

        unsigned char performance_counter_banks;
        unsigned char performance_counters_per_bank;

        unsigned char smi_filters;
};


#define AMD_IOMMU_BASE_ADDRESS_SIZE (512 * 1024)


#define AMD_IOMMU_SPECIAL_DEVICE_IOAPIC 0x01
#define AMD_IOMMU_SPECIAL_DEVICE_HPET 0x02

#define AMD_IOMMU_DEVICE_SETTING_INITPASS       (1 << 0)
#define AMD_IOMMU_DEVICE_SETTING_EXTINTPASS     (1 << 1)
#define AMD_IOMMU_DEVICE_SETTING_NMIPASS        (1 << 2)
#define AMD_IOMMU_DEVICE_SETTING_ATCPERMIT      (1 << 3)
#define AMD_IOMMU_DEVICE_SETTING_SYSMGT_0       (1 << 4)
#define AMD_IOMMU_DEVICE_SETTING_SYSMGT_1       (1 << 5)
#define AMD_IOMMU_DEVICE_SETTING_LINT0_PASS     (1 << 6)
#define AMD_IOMMU_DEVICE_SETTING_LINT1_PASS     (1 << 7)


struct amd_iommu_pci_device_fw_info {
        bool alias;

        u32  addr_start;
        u32  addr_end;

        u32  alias_start;
        u32  alias_end;

        u8 setting;

        struct dlist_node node;
};


struct amd_iommu_acpi_device_fw_info {
        u16 addr;
        u8 settings;
        char hid[8];
        char cid[8];
        bool uid;
        bool uid_is_int;
        union {
                char *uid_str;
                unsigned long uid_int;
        };

        struct dlist_node node;
};


struct amd_iommu_special_device_fw_info {
        u32 addr;
        u8 handle;
        u8 setting;
        u8 variety;

        struct dlist_node node;
};

struct amd_iommu_dte;
struct amd_iommu {
        struct iommu iommu;

        struct mutex mutex;
        u32          pci_address;
        unsigned int pci_secure_dev_cap_off;
        unsigned int unit_id;
        struct pci_device *pci_device; /* If not null, device is fully initialized */

        unsigned char msi_event_log;
        unsigned char msi_ppr_log;
        unsigned char msi_gvapic_log;

        int msi_irq_base;

        u64 mmio_base_address;
        void *mmio;

        struct amd_iommu_dte *device_table;
        u64 device_table_base_address;

        void *event_log;
        u64 event_log_base_address;
        u64 event_log_head;
        u64 event_log_tail;
        u64 event_log_size;

        spinlock_t command_buffer_lock;
        void *command_buffer;
        u64 command_buffer_base_address;
        u64 command_buffer_size;
        spinlock_t command_buffer_wait_requests_lock;
        struct dlist_node command_buffer_wait_requests;

        atomic_uint_t domain_id_counter;

        void *gvapic_log;
        u64 gvapic_log_base_address;
        u64 gvapic_log_head;
        u64 gvapic_log_tail;
        u64 gvapic_log_size;

        struct amd_iommu_features features;
        struct amd_iommu_recommended_settings recommended_settings;

        struct dlist_node entry;
        struct dlist_node amd_iommu_pci_device_fw_info;
        struct dlist_node amd_iommu_acpi_device_fw_info;
        struct dlist_node amd_iommu_special_device_fw_info;

        bool pci_info_all_info_present;
        struct amd_iommu_pci_device_fw_info pci_info_all_info;
};


static inline struct amd_iommu *
iommu_to_amd_iommu(struct iommu *iommu)
{
        return iommu->private_data;
}


#define AMD_IOMMU_CAP_SECURE_DEV_HDR                    0x00
#define AMD_IOMMU_CAP_SECURE_DEV_HDR_CAPEXT             (1 << 28)
#define AMD_IOMMU_CAP_SECURE_DEV_MISC_INFO_1            0x14

#define AMD_IOMMU_MMIO_DEVTAB_BASE_ADDR                 0x00
#define AMD_IOMMU_MMIO_COMMAND_BASE_ADDR                0x08
#define AMD_IOMMU_MMIO_EVENT_LOG_BASE_ADDR              0x10
#define AMD_IOMMU_MMIO_CONTROL_REG                      0x18
#define AMD_IOMMU_MMIO_EXCLUSION_BASE_ADDR              0x20
#define AMD_IOMMU_MMIO_EXCLUSION_LIMIT_ADDR             0x28
#define AMD_IOMMU_MMIO_EXTENDED_FEATURE_REG             0x30
#define AMD_IOMMU_MMIO_PPR_LOG_REG                      0x38
#define AMD_IOMMU_MMIO_GUEST_VAPIC_LOG_BASE_ADDR        0xe0
#define AMD_IOMMU_MMIO_GUEST_VAPIC_LOG_TAIL_SHADOW      0xe8

#define AMD_IOMMU_MMIO_COMMAND_HEAD             0x2000
#define AMD_IOMMU_MMIO_COMMAND_TAIL             0x2008
#define AMD_IOMMU_MMIO_EVENT_LOG_HEAD           0x2010
#define AMD_IOMMU_MMIO_EVENT_LOG_TAIL           0x2018
#define AMD_IOMMU_MMIO_STATUS                   0x2020
#define AMD_IOMMU_MMIO_GUEST_VAPIC_LOG_HEAD     0x2040
#define AMD_IOMMU_MMIO_GUEST_VAPIC_LOG_TAIL     0x2048

/* Device table entry bits */
#define AMD_IOMMU_DTE_LINT1_PASS_MASK                   0x01ULL
#define AMD_IOMMU_DTE_LINT1_PASS_SHIFT                  191ULL
#define AMD_IOMMU_DTE_LINT0_PASS_MASK                   0x01ULL
#define AMD_IOMMU_DTE_LINT0_PASS_SHIFT                  190ULL
#define AMD_IOMMU_DTE_INTCTL_INT_TARGET_ABORT           0ULL
#define AMD_IOMMU_DTE_INTCTL_INT_UNMAPPED               1ULL
#define AMD_IOMMU_DTE_INTCTL_INT_REMAP                  2ULL
#define AMD_IOMMU_DTE_INTCTL_MASK                       0x03ULL
#define AMD_IOMMU_DTE_INTCTL_SHIFT                      188ULL
#define AMD_IOMMU_DTE_HPTMODE_MASK                      0x01ULL
#define AMD_IOMMU_DTE_HPTMODE_SHIFT                     187ULL
#define AMD_IOMMU_DTE_NMI_PASS_MASK                     0x01ULL
#define AMD_IOMMU_DTE_NMI_PASS_SHIFT                    186ULL
#define AMD_IOMMU_DTE_EXT_INT_PASS_MASK                 0x01ULL
#define AMD_IOMMU_DTE_EXT_INT_PASS_SHIFT                185ULL
#define AMD_IOMMU_DTE_INIT_PASS_MASK                    0x01ULL
#define AMD_IOMMU_DTE_INIT_PASS_SHIFT                   184ULL
#define AMD_IOMMU_DTE_GUEST_PAGING_MODE_5               1ULL
#define AMD_IOMMU_DTE_GUEST_PAGING_MODE_4               0ULL
#define AMD_IOMMU_DTE_GUEST_PAGING_MODE_MASK            0x03ULL
#define AMD_IOMMU_DTE_GUEST_PAGING_MODE_SHIFT           182ULL
#define AMD_IOMMU_DTE_INTERRUPT_TRP_MASK                0x3fffffffffffULL
#define AMD_IOMMU_DTE_INTERRUPT_TRP_SHIFT               134ULL
#define AMD_IOMMU_DTE_IG_MASK                           0x01ULL
#define AMD_IOMMU_DTE_IG_SHIFT                          133ULL
#define AMD_IOMMU_DTE_INTTABLEN_MASK                    0x0fULL
#define AMD_IOMMU_DTE_INTTABLEN_SHIFT                   129ULL
#define AMD_IOMMU_DTE_IV_MASK                           0x01ULL
#define AMD_IOMMU_DTE_IV_SHIFT                          128ULL
#define AMD_IOMMU_DTE_GCR3_TRP_HI_MASK                  0x1fffffULL
#define AMD_IOMMU_DTE_GCR3_TRP_HI_SHIFT                 107ULL
#define AMD_IOMMU_DTE_SATS_MASK                         0x01ULL
#define AMD_IOMMU_DTE_SATS_SHIFT                        106ULL
#define AMD_IOMMU_DTE_SYSMGT_NOT_ALLOWED                0ULL
#define AMD_IOMMU_DTE_SYSMGT_UNTRANSLATED               1ULL
#define AMD_IOMMU_DTE_SYSMGT_INTX_UNTRANSLATED          2ULL
#define AMD_IOMMU_DTE_SYSMGT_DMA_TRANSLATED             3ULL
#define AMD_IOMMU_DTE_SYSMGT_MASK                       0x03ULL
#define AMD_IOMMU_DTE_SYSMGT_SHIFT                      104ULL
#define AMD_IOMMU_DTE_EX_MASK                           0x01ULL
#define AMD_IOMMU_DTE_EX_SHIFT                          103ULL
#define AMD_IOMMU_DTE_SD_MASK                           0x01ULL
#define AMD_IOMMU_DTE_SD_SHIFT                          102ULL
#define AMD_IOMMU_DTE_CACHE_MASK                        0x01ULL
#define AMD_IOMMU_DTE_CACHE_SHIFT                       101ULL  /* for disabling caching :^) */
#define AMD_IOMMU_DTE_IOCTL_NOT_ALLOWED                 0ULL
#define AMD_IOMMU_DTE_IOCTL_UNTRANSLATED                1ULL
#define AMD_IOMMU_DTE_IOCTL_REMAPPED                    2ULL
#define AMD_IOMMU_DTE_IOCTL_MASK                        0x03ULL
#define AMD_IOMMU_DTE_IOCTL_SHIFT                       99ULL
#define AMD_IOMMU_DTE_SA_MASK                           0x01ULL
#define AMD_IOMMU_DTE_SA_SHIFT                          98ULL
#define AMD_IOMMU_DTE_SE_MASK                           0x01ULL
#define AMD_IOMMU_DTE_SE_SHIFT                          97ULL
#define AMD_IOMMU_DTE_I_MASK                            0x01ULL
#define AMD_IOMMU_DTE_I_SHIFT                           96ULL
#define AMD_IOMMU_DTE_GCR3_TRP_MID_MASK                 0xffffULL
#define AMD_IOMMU_DTE_GCR3_TRP_MID_SHIFT                80ULL
#define AMD_IOMMU_DTE_DOMAINID_MASK                     0xffffULL
#define AMD_IOMMU_DTE_DOMAINID_SHIFT                    64ULL
#define AMD_IOMMU_DTE_IW_MASK                           0x01ULL
#define AMD_IOMMU_DTE_IW_SHIFT                          62ULL
#define AMD_IOMMU_DTE_IR_MASK                           0x01ULL
#define AMD_IOMMU_DTE_IR_SHIFT                          61ULL
#define AMD_IOMMU_DTE_GCR3_TRP_MASK                     0x07ULL
#define AMD_IOMMU_DTE_GCR3_TRP_SHIFT                    58ULL
#define AMD_IOMMU_DTE_GLX_MASK                          0x03ULL
#define AMD_IOMMU_DTE_GLX_SHIFT                         56ULL
#define AMD_IOMMU_DTE_GV_MASK                           0x01ULL
#define AMD_IOMMU_DTE_GV_SHIFT                          55ULL
#define AMD_IOMMU_DTE_GIOV_MASK                         0x01ULL
#define AMD_IOMMU_DTE_GIOV_SHIFT                        54ULL
#define AMD_IOMMU_DTE_GPRP_MASK                         0x01ULL
#define AMD_IOMMU_DTE_GPRP_SHIFT                        53ULL
#define AMD_IOMMU_DTE_PPR_ENABLE_MASK                   0x01ULL
#define AMD_IOMMU_DTE_PPR_ENABLE_SHIFT                  52ULL
#define AMD_IOMMU_DTE_PAGE_TABLE_ROOT_POINTER_MASK      0xffffffffffULL
#define AMD_IOMMU_DTE_PAGE_TABLE_ROOT_POINTER_SHIFT     12ULL
#define AMD_IOMMU_DTE_PAGING_MODE_MASK                  0x07ULL
#define AMD_IOMMU_DTE_PAGING_MODE_SHIFT                 9ULL
#define AMD_IOMMU_DTE_HAD_MASK                          0x03ULL
#define AMD_IOMMU_DTE_HAD_SHIFT                         7ULL
#define AMD_IOMMU_DTE_TV_MASK                           0x01ULL
#define AMD_IOMMU_DTE_TV_SHIFT                          1ULL
#define AMD_IOMMU_DTE_V_MASK                            0x01ULL
#define AMD_IOMMU_DTE_V_SHIFT                           0ULL

/* Control bits */
#define AMD_IOMMU_CONTROL_SNPAVICEN_MASK                0x03ULL
#define AMD_IOMMU_CONTROL_SNPAVICEN_SHIFT               61ULL
#define AMD_IOMMU_CONTROL_GSTBUFFERTRPMODE_MASK         0x01ULL
#define AMD_IOMMU_CONTROL_GSTBUFFERTRPMODE_SHIFT        60ULL
#define AMD_IOMMU_CONTROL_IRTCACHEDHIS_MASK             0x01ULL
#define AMD_IOMMU_CONTROL_IRTCACHEDIS_SHIFT             59ULL
#define AMD_IOMMU_CONTROL_GCR3TRPMODE_MASK              0x01ULL
#define AMD_IOMMU_CONTROL_GCR3TRPMODE_SHIFT             58ULL
#define AMD_IOMMU_CONTROL_TMPMEEN_MASK                  0x01ULL
#define AMD_IOMMU_CONTROL_TMPMEEN_SHIFT                 56ULL
#define AMD_IOMMU_CONTROL_GAPPIEN_MASK                  0x01ULL
#define AMD_IOMMU_CONTROL_GAPPIEN_SHIFT                 55ULL
#define AMD_IOMMU_CONTROL_GAUPDATEDIS_MASK              0x01ULL
#define AMD_IOMMU_CONTROL_GAUPDATEDIS_SHIFT             54ULL
#define AMD_IOMMU_CONTROL_VIOMMUEN_MASK                 0x01ULL
#define AMD_IOMMU_CONTROL_VIOMMUEN_SHIFT                53ULL
#define AMD_IOMMU_CONTROL_VCMDEN_MASK                   0x01ULL
#define AMD_IOMMU_CONTROL_VCMDEN_SHIFT                  52ULL
#define AMD_IOMMU_CONTROL_INTCAPXTEN_MASK               0x01ULL
#define AMD_IOMMU_CONTROL_INTCAPXTEN_SHIFT              51ULL
#define AMD_IOMMU_CONTROL_XTEN_MASK                     0x01ULL
#define AMD_IOMMU_CONTROL_XTEN_SHIFT                    50ULL
#define AMD_IOMMU_CONTROL_GPUPDATEDIS_MASK              0x01ULL
#define AMD_IOMMU_CONTROL_GDUPDATEDIS_SHIFT             48ULL
#define AMD_IOMMU_CONTROL_HADUPDATE_MASK                0x03ULL
#define AMD_IOMMU_CONTROL_HADUPDATE_SHIFT               46ULL
#define AMD_IOMMU_CONTROL_EPHEN_MASK                    0x01ULL
#define AMD_IOMMU_CONTROL_EPHEN_SHIFT                   45ULL
#define AMD_IOMMU_CONTROL_NUMINTREMAPMODE_512           0ULL
#define AMD_IOMMU_CONTROL_NUMINTREMAPMODE_2048          1ULL
#define AMD_IOMMU_CONTROL_NUMINTREMAPMODE_MASK          0x03ULL
#define AMD_IOMMU_CONTROL_NUMINTREMAPMODE_SHIFT         43ULL
#define AMD_IOMMU_CONTROL_PPRAUTORSPAON_MASK            0x01ULL
#define AMD_IOMMU_CONTROL_PPRAUTORSPAON_SHIFT           42ULL
#define AMD_IOMMU_CONTROL_BLKSTOPMRKEN_MASK             0x01ULL
#define AMD_IOMMU_CONTROL_BLKSTOPMRKEN_SHIFT            41ULL
#define AMD_IOMMU_CONTROL_MARCEN_MASK                   0x01ULL
#define AMD_IOMMU_CONTROL_MARCEN_SHIFT                  40ULL
#define AMD_IOMMU_CONTROL_PPRAUTORSPEN_MASK             0x01ULL
#define AMD_IOMMU_CONTROL_PPRAUTORSPEN_SHIFT            39ULL
#define AMD_IOMMU_CONTROL_PRIVABRTEN_MASK               0x03ULL
#define AMD_IOMMU_CONTROL_PRIVABRTEN_SHIFT              37ULL
#define AMD_IOMMU_CONTROL_DEVTBLSEGEN_0                 0ULL
#define AMD_IOMMU_CONTROL_DEVTBLSEGEN_2                 1ULL
#define AMD_IOMMU_CONTROL_DEVTBLSEGEN_4                 2ULL
#define AMD_IOMMU_CONTROL_DEVTBLSEGEN_8                 3ULL
#define AMD_IOMMU_CONTROL_DEVTBLSEGEN_MASK              0x07ULL
#define AMD_IOMMU_CONTROL_DEVTBLSEGEN_SHIFT             34ULL
#define AMD_IOMMU_CONTROL_DUALEVENTLOGEN_A              0ULL
#define AMD_IOMMU_CONTROL_DUALEVENTLOGEN_B              1ULL
#define AMD_IOMMU_CONTROL_DUALEVENTLOGEN_AUTO           2ULL
#define AMD_IOMMU_CONTROL_DUALEVENTLOGEN_MASK           0x03ULL
#define AMD_IOMMU_CONTROL_DUALEVENTLOGEN_SHIFT          32ULL
#define AMD_IOMMU_CONTROL_DUALPPRLOGEN_A                0ULL
#define AMD_IOMMU_CONTROL_DUALPPRLOGEN_B                1ULL
#define AMD_IOMMU_CONTROL_DUALPPRLOGEN_AUTO             2ULL
#define AMD_IOMMU_CONTROL_DUALPPRLOGEN_MASK             0x03ULL
#define AMD_IOMMU_CONTROL_DUALPPRLOGEN_SHIFT            30ULL
#define AMD_IOMMU_CONTROL_GAINTEN_MASK                  0x01ULL
#define AMD_IOMMU_CONTROL_GAINTEN_SHIFT                 29ULL
#define AMD_IOMMU_CONTROL_GALOGEN_MASK                  0x01ULL
#define AMD_IOMMU_CONTROL_GALOGEN_SHIFT                 28ULL
#define AMD_IOMMU_CONTROL_GAMEN_MASK                    0x01ULL
#define AMD_IOMMU_CONTROL_GAMEN_SHIFT                   25ULL
#define AMD_IOMMU_CONTROL_SMIFLOGEN_MASK                0x01ULL
#define AMD_IOMMU_CONTROL_SMIFLOGEN_SHIFT               24ULL
#define AMD_IOMMU_CONTROL_SLFWBDIS_MASK                 0x01ULL
#define AMD_IOMMU_CONTROL_SLFWBDIS_SHIFT                23ULL
#define AMD_IOMMU_CONTROL_SMIFEN_MASK                   0x01ULL
#define AMD_IOMMU_CONTROL_SMIFEN_SHIFT                  22ULL
#define AMD_IOMMU_CONTROL_GAEN_MASK                     0x01ULL
#define AMD_IOMMU_CONTROL_GAEN_SHIFT                    17ULL
#define AMD_IOMMU_CONTROL_GTEN_MASK                     0x01ULL
#define AMD_IOMMU_CONTROL_GTEN_SHIFT                    16ULL
#define AMD_IOMMU_CONTROL_PPREN_MASK                    0x01ULL
#define AMD_IOMMU_CONTROL_PPREN_SHIFT                   15ULL
#define AMD_IOMMU_CONTROL_PPRINTEN_MASK                 0x01ULL
#define AMD_IOMMU_CONTROL_PPRINTEN_SHIFT                14ULL
#define AMD_IOMMU_CONTROL_PPRLOGEN_MASK                 0x01ULL
#define AMD_IOMMU_CONTROL_PPRLOGEN_SHIFT                13ULL
#define AMD_IOMMU_CONTROL_CMDBUFEN_MASK                 0x01ULL
#define AMD_IOMMU_CONTROL_CMDBUFEN_SHIFT                12ULL
#define AMD_IOMMU_CONTROL_ISOC_MASK                     0x01ULL
#define AMD_IOMMU_CONTROL_ISOC_SHIFT                    11ULL
#define AMD_IOMMU_CONTROL_COHERENT_MASK                 0x01ULL
#define AMD_IOMMU_CONTROL_COHERENT_SHIFT                10ULL
#define AMD_IOMMU_CONTROL_RESPASSPW_MASK                0x01ULL
#define AMD_IOMMU_CONTROL_RESPASSPW_SHIFT               9ULL
#define AMD_IOMMU_CONTROL_PASSPW_MASK                   0x01ULL
#define AMD_IOMMU_CONTROL_PASSPW_SHIFT                  8ULL
#define AMD_IOMMU_CONTROL_INVTIMEOUT_NONE               0ULL
#define AMD_IOMMU_CONTROL_INVTIMEOUT_1MS                1ULL
#define AMD_IOMMU_CONTROL_INVTIMEOUT_10MS               2ULL
#define AMD_IOMMU_CONTROL_INVTIMEOUT_100MS              3ULL
#define AMD_IOMMU_CONTROL_INVTIMEOUT_1S                 4ULL
#define AMD_IOMMU_CONTROL_INVTIMEOUT_10S                5ULL
#define AMD_IOMMU_CONTROL_INVTIMEOUT_100S               6ULL
#define AMD_IOMMU_CONTROL_INVTIMEOUT_MASK               0x07ULL
#define AMD_IOMMU_CONTROL_INVTIMEOUT_SHIFT              5ULL
#define AMD_IOMMU_CONTROL_COMWAITINTEN_MASK             0x01ULL
#define AMD_IOMMU_CONTROL_COMWAITINTEN_SHIFT            4ULL
#define AMD_IOMMU_CONTROL_EVENTINTEN_MASK               0x01ULL
#define AMD_IOMMU_CONTROL_EVENTINTEN_SHIFT              3ULL
#define AMD_IOMMU_CONTROL_EVENTLOGEN_MASK               0x01ULL
#define AMD_IOMMU_CONTROL_EVENTLOGEN_SHIFT              2ULL
#define AMD_IOMMU_CONTROL_HTTUNEN_MASK                  0x01ULL
#define AMD_IOMMU_CONTROL_HTTUNEN_SHIFT                 1ULL
#define AMD_IOMMU_CONTROL_IOMMUEN_MASK                  0x01ULL
#define AMD_IOMMU_CONTROL_IOMMUEN_SHIFT                 0ULL

/* EFR bits */

#define AMD_IOMMU_EFR_SNPSUP_SHIFT                      63ULL
#define AMD_IOMMU_EFR_SNPSUP_MASK                       0x01ULL
#define AMD_IOMMU_EFR_FORCEPHYDESTSUP_SHIFT             62ULL
#define AMD_IOMMU_EFR_FORCEPHYDESTSUP_MASK              0x01ULL
#define AMD_IOMMU_EFR_V2HADDISSUP_SHIFT                 61ULL
#define AMD_IOMMU_EFR_V2HADDISSUP_MASK                  0x01ULL
#define AMD_IOMMU_EFR_VMGUARDIOSUP_SHIFT                56ULL
#define AMD_IOMMU_EFR_VMGUARDIOSUP_MASK                 0x01ULL
#define AMD_IOMMU_EFR_VIOMMUSUP_SHIFT                   55ULL
#define AMD_IOMMU_EFR_VIOMMUSUP_MASK                    0x01ULL
#define AMD_IOMMU_EFR_INVIOTLBTYPESUP_SHIFT             54ULL
#define AMD_IOMMU_EFR_INVIOTLBTYPESUP_MASK              0x01ULL
#define AMD_IOMMU_EFR_V2HDDISSUP_SHIFT                  53ULL
#define AMD_IOMMU_EFR_V2HDDISUP_MASK                    0x01ULL
#define AMD_IOMMU_EFR_HDSUP_SHIFT                       52ULL
#define AMD_IOMMU_EFR_HDSUP_MASK                        0x01ULL
#define AMD_IOMMU_EFR_ATTRFWSUP_SHIFT                   51ULL
#define AMD_IOMMU_EFR_ATTRFWSUP_MASK                    0x01ULL
#define AMD_IOMMU_EFR_EPHSUP_SHIFT                      50ULL
#define AMD_IOMMU_EFR_EPHSUP_MASK                       0x01ULL
#define AMD_IOMMU_EFR_HASUP_SHIFT                       49ULL
#define AMD_IOMMU_EFR_HASUP_MASK                        0x01ULL
#define AMD_IOMMU_EFR_GIOSUP_SHIFT                      48ULL
#define AMD_IOMMU_EFR_GIOSUP_MASK                       0x01ULL
#define AMD_IOMMU_EFR_SNOOPATTRSUP_SHIFT                47ULL
#define AMD_IOMMU_EFR_SNOOPATTRSUP_MASK                 0x01ULL
#define AMD_IOMMU_EFR_MSICAPMMIOSUP_SHIFT               46ULL
#define AMD_IOMMU_EFR_MSICAPMMIOSUP_MASK                0x01ULL
#define AMD_IOMMU_EFR_PERFOPTSUP_SHIFT                  45ULL
#define AMD_IOMMU_EFR_PERFOPTSUP_MASK                   0x01ULL
#define AMD_IOMMU_EFR_BLKSTOPMRKSUP_SHIFT               44ULL
#define AMD_IOMMU_EFR_BLKSTOPMRKSUP_MASK                0x01ULL
#define AMD_IOMMU_EFR_MARC_SHIFT                        42ULL
#define AMD_IOMMU_EFR_MARC_MASK                         0x02ULL
#define AMD_IOMMU_EFR_PPRAUTORSPSUP_SHIFT               41ULL
#define AMD_IOMMU_EFR_PPRAUTORSPSUP_MASK                0x01ULL
#define AMD_IOMMU_EFR_PPROVRFLWEARLYSUP_SHIFT           40ULL
#define AMD_IOMMU_EFR_PPROVRFLWEARLYSUP_MASK            0x01ULL
#define AMD_IOMMU_EFR_DEVTBLSEGSUP_SHIFT                38ULL
#define AMD_IOMMU_EFR_DEVTBLSEGSUP_MASK                 0x03ULL
#define AMD_IOMMU_EFR_USSUP_SHIFT                       37ULL
#define AMD_IOMMU_EFR_USSUP_MASK                        0x01ULL
#define AMD_IOMMU_EFR_PASMAX_SHIFT                      32ULL
#define AMD_IOMMU_EFR_PASMAX_MASK                       0x1fULL
#define AMD_IOMMU_EFR_SATSSUP_SHIFT                     31ULL
#define AMD_IOMMU_EFR_SATSSUP_MASK                      0x01ULL
#define AMD_IOMMU_EFR_DUALEVENTLOGSUP_SHIFT             28ULL
#define AMD_IOMMU_EFR_DUALEVENTLOGSUP_MASK              0x03ULL
#define AMD_IOMMU_EFR_DUALPPRLOGSUP_SHIFT               24ULL
#define AMD_IOMMU_EFR_DUALPPRLOGSUP_MASK                0x03ULL
#define AMD_IOMMU_EFR_GAMSUP_SHIFT                      21ULL
#define AMD_IOMMU_EFR_GAMSUP_MASK                       0x07ULL
#define AMD_IOMMU_EFR_SMIFRC_SHIFT                      18ULL
#define AMD_IOMMU_EFR_SMIFRC_MASK                       0x07ULL
#define AMD_IOMMU_EFR_SMIFSUP_SHIFT                     16ULL
#define AMD_IOMMU_EFR_SMIFSUP_MASK                      0x03ULL
#define AMD_IOMMU_EFR_GLXSUP_SHIFT                      14ULL
#define AMD_IOMMU_EFR_GLXSUP_MASK                       0x03ULL
#define AMD_IOMMU_EFR_GATS_SHIFT                        12ULL
#define AMD_IOMMU_EFR_GATS_MASK                         0x03ULL
#define AMD_IOMMU_EFR_HATS_SHIFT                        10ULL
#define AMD_IOMMU_EFR_HATS_MASK                         0x03ULL
#define AMD_IOMMU_EFR_PCSUP_SHIFT                       9ULL
#define AMD_IOMMU_EFR_PCSUP_MASK                        0x01ULL
#define AMD_IOMMU_EFR_HESUP_SHIFT                       8ULL
#define AMD_IOMMU_EFR_HESUP_MASK                        0x01ULL
#define AMD_IOMMU_EFR_GASUP_SHIFT                       7ULL
#define AMD_IOMMU_EFR_GASUP_MASK                        0x01ULL
#define AMD_IOMMU_EFR_IASUP_SHIFT                       6ULL
#define AMD_IOMMU_EFR_IASUP_MASK                        0x01ULL
#define AMD_IOMMU_EFR_GAPPISUP_SHIFT                    5ULL
#define AMD_IOMMU_EFR_GAPPISUP_MASK                     0x01ULL
#define AMD_IOMMU_EFR_GTSUP_SHIFT                       4ULL
#define AMD_IOMMU_EFR_GTSUP_MASK                        0x01ULL
#define AMD_IOMMU_EFR_NXSUP_SHIFT                       3ULL
#define AMD_IOMMU_EFR_NXSUP_MASK                        0x01ULL
#define AMD_IOMMU_EFR_XTSUP_SHIFT                       2ULL
#define AMD_IOMMU_EFR_XTSUP_MASK                        0x01ULL
#define AMD_IOMMU_EFR_PPRSUP_SHIFT                      1ULL
#define AMD_IOMMU_EFR_PPRSUP_MASK                       0x01ULL
#define AMD_IOMMU_EFR_PREFSUP_SHIFT                     0ULL
#define AMD_IOMMU_EFR_PREFSUP_MASK                      0x01ULL


#define AMD_IOMMU_STATUS_EVENTOVERFLOW                  (1 << 0)
#define AMD_IOMMU_STATUS_EVENTLOGINT                    (1 << 1)
#define AMD_IOMMU_STATUS_COMWAITINT                     (1 << 2)
#define AMD_IOMMU_STATUS_EVENTLOGRUN                    (1 << 3)
#define AMD_IOMMU_STATUS_CMDBUFRUN                      (1 << 4)
#define AMD_IOMMU_STATUS_PPROVERFLOW                    (1 << 5)
#define AMD_IOMMU_STATUS_PPRINT                         (1 << 6)
#define AMD_IOMMU_STATUS_PPRLOGRUN                      (1 << 7)
#define AMD_IOMMU_STATUS_GALOGRUN                       (1 << 8)
#define AMD_IOMMU_STATUS_GALOVERFLOW                    (1 << 9)
#define AMD_IOMMU_STATUS_GAINT                          (1 << 10)
#define AMD_IOMMU_STATUS_PPROVRFLWB                     (1 << 11)
#define AMD_IOMMU_STATUS_PPRLOGACTIVE                   (1 << 12)
#define AMD_IOMMU_STATUS_EVENTOVRFLWB                   (1 << 15)
#define AMD_IOMMU_STATUS_EVENTLOGACTIVE                 (1 << 16)
#define AMD_IOMMU_STATUS_PPROVRFLWEARLYB                (1 << 17)
#define AMD_IOMMU_STATUS_PPROVRFLWEARLY                 (1 << 18)

#define AMD_IOMMU_PT_P                                  (1ULL << 0)
#define AMD_IOMMU_PT_NEXT_LEVEL_SHIFT                   9ULL
#define AMD_IOMMU_PT_NEXT_LEVEL_MASK                    0x07
#define AMD_IOMMU_PT_IR                                 (1ULL << 61)
#define AMD_IOMMU_PT_IW                                 (1ULL << 62)
#define AMD_IOMMU_PT_ADDR_MASK                          0xffffffffff000ULL                  

#define AMD_IOMMU_GCR3_V                                (1ULL << 0)

static inline void
amd_iommu_mmio_writeq(struct amd_iommu *iommu, unsigned int offset, u64 value)
{
        writeq(iommu->mmio + offset, value);
}


static inline u64
amd_iommu_mmio_readq(struct amd_iommu *iommu, unsigned int offset)
{
        return readq(iommu->mmio + offset);
}


void amd_iommu_mmio_setq(struct amd_iommu *iommu, unsigned int offset, unsigned int n, ...);
void amd_iommu_mmio_updateq(struct amd_iommu *iommu, unsigned int offset, unsigned int n, ...);

/* Macro foolery */

#define amd_iommu_setq(iommu, offset, ...)     \
        amd_iommu_mmio_setq(iommu, offset, sizeof((unsigned long long[]) {__VA_ARGS__}) / sizeof(unsigned long long) / 3, \
                            ##__VA_ARGS__)

#define amd_iommu_updateq(iommu, offset, ...)     \
        amd_iommu_mmio_updateq(iommu, offset, sizeof((unsigned long long[]) {__VA_ARGS__}) / sizeof(unsigned long long) / 3, \
                              ##__VA_ARGS__)

#define amd_iommu_setq_one(iommu, offset, reg, value)   \
        amd_iommu_setq(iommu, offset, reg##_SHIFT, reg##_MASK, value)

#define amd_iommu_updateq_one(iommu, offset, reg, value)   \
        amd_iommu_updateq(iommu, offset, reg##_SHIFT, reg##_MASK, value)

#define amd_iommu_updateq_two(iommu, offset, reg1, value1, reg2, value2)        \
        amd_iommu_updateq(iommu, offset, reg1##_SHIFT, reg1##_MASK, value1,     \
                          reg2##_SHIFT, reg2##_MASK, value2)

#define amd_iommu_updateq_three(iommu, offset, reg1, value1, reg2, value2, reg3, value3)        \
        amd_iommu_updateq(iommu, offset, reg1##_SHIFT, reg1##_MASK, value1,                     \
                          reg2##_SHIFT, reg2##_MASK, value2,                                    \
                          reg3##_SHIFT, reg3##_MASK, value3)

#define amd_iommu_updateq_four(iommu, offset, reg1, value1, reg2, value2, reg3, value3, reg4, value4)   \
        amd_iommu_updateq(iommu, offset, reg1##_SHIFT, reg1##_MASK, value1,                     \
                          reg2##_SHIFT, reg2##_MASK, value2,                                    \
                          reg3##_SHIFT, reg3##_MASK, value3,                                    \
                          reg4##_SHIFT, reg4##_MASK, value4)


void amd_iommu_dte_commit(struct device *device);
void amd_iommu_dte_update_raw(struct device *device, unsigned int n, ...);

#define amd_iommu_dte_update(device, ...)       \
        amd_iommu_dte_update_raw(device,        \
                sizeof((unsigned long long[]) {__VA_ARGS__}) / sizeof(unsigned long long) / 3,  \
                ##__VA_ARGS__                                                                   \
        ) 

#define amd_iommu_dte_update_one(device, reg, value)      \
        amd_iommu_dte_update(device, reg##_SHIFT, reg##_MASK, value)

#define amd_iommu_dte_update_two(device, reg1, value1, reg2, value2)    \
        amd_iommu_dte_update(device, reg1##_SHIFT, reg1##_MASK, value1, \
                             reg2##_SHIFT, reg2##_MASK, value2)

#define amd_iommu_dte_update_three(device, reg1, value1, reg2, value2, reg3, value3)    \
        amd_iommu_dte_update(device, reg1##_SHIFT, reg1##_MASK, value1,                 \
                             reg2##_SHIFT, reg2##_MASK, value2,                         \
                             reg3##_SHIFT, reg3##_MASK, value3)

#define amd_iommu_dte_update_four(device, reg1, value1, reg2, value2, reg3, value3, reg4, value4)       \
        amd_iommu_dte_update(device, reg1##_SHIFT, reg1##_MASK, value1,                                 \
                             reg2##_SHIFT, reg2##_MASK, value2,                                         \
                             reg3##_SHIFT, reg3##_MASK, value3,                                         \
                             reg4##_SHIFT, reg4##_MASK, value4)

#define amd_iommu_dte_update_five(device, reg1, value1, reg2, value2, reg3, value3, reg4, value4, reg5, value5)       \
        amd_iommu_dte_update(device, reg1##_SHIFT, reg1##_MASK, value1,                                 \
                             reg2##_SHIFT, reg2##_MASK, value2,                                         \
                             reg3##_SHIFT, reg3##_MASK, value3,                                         \
                             reg4##_SHIFT, reg4##_MASK, value4,                                         \
                             reg5##_SHIFT, reg5##_MASK, value5)

#define amd_iommu_dte_update_six(device, reg1, value1, reg2, value2, reg3, value3, reg4, value4, reg5, value5, reg6, value6)    \
        amd_iommu_dte_update(device, reg1##_SHIFT, reg1##_MASK, value1,                                 \
                             reg2##_SHIFT, reg2##_MASK, value2,                                         \
                             reg3##_SHIFT, reg3##_MASK, value3,                                         \
                             reg4##_SHIFT, reg4##_MASK, value4,                                         \
                             reg5##_SHIFT, reg5##_MASK, value5,                                         \
                             reg6##_SHIFT, reg6##_MASK, value6)

#define amd_iommu_dte_update_seven(device, reg1, value1, reg2, value2, reg3, value3, reg4, value4, reg5, value5, reg6, value6, reg7, value7)    \
        amd_iommu_dte_update(device, reg1##_SHIFT, reg1##_MASK, value1,                                 \
                             reg2##_SHIFT, reg2##_MASK, value2,                                         \
                             reg3##_SHIFT, reg3##_MASK, value3,                                         \
                             reg4##_SHIFT, reg4##_MASK, value4,                                         \
                             reg5##_SHIFT, reg5##_MASK, value5,                                         \
                             reg6##_SHIFT, reg6##_MASK, value6,                                         \
                             reg7##_SHIFT, reg7##_MASK, value7)

#define amd_iommu_dte_update_eight(device, reg1, value1, reg2, value2, reg3, value3, reg4, value4, reg5, value5, reg6, value6, reg7, value7, reg8, value8)    \
        amd_iommu_dte_update(device, reg1##_SHIFT, reg1##_MASK, value1,                                 \
                             reg2##_SHIFT, reg2##_MASK, value2,                                         \
                             reg3##_SHIFT, reg3##_MASK, value3,                                         \
                             reg4##_SHIFT, reg4##_MASK, value4,                                         \
                             reg5##_SHIFT, reg5##_MASK, value5,                                         \
                             reg6##_SHIFT, reg6##_MASK, value6,                                         \
                             reg7##_SHIFT, reg7##_MASK, value7,                                         \
                             reg8##_SHIFT, reg8##_MASK, value8)


int amd_iommu_discover(void);
struct amd_iommu *amd_iommu_find(unsigned int pci_address);
struct amd_iommu *amd_iommu_alloc(void);

void amd_iommu_setup(struct amd_iommu *iommu);


struct amd_iommu_command_completion_wait {
        u32 store_addr_lo_bits;
        u32 store_addr_hi_cmd;
        u32 store_data_lo;
        u32 store_data_hi;
};


static inline void
amd_iommu_command_completion_wait(struct amd_iommu_command_completion_wait *cmd, u64 addr, u64 data,
                                  bool store, bool interrupt, bool flush)
{
        cmd->store_addr_lo_bits = (addr & 0xfffffff8) | (store ? 1 : 0) | (interrupt ? 2 : 0) | (flush ? 4 : 0);
        cmd->store_addr_hi_cmd = (0x01 << 28) | ((addr >> 32) & 0xffffffff);
        cmd->store_data_lo = data & 0xffffffff;
        cmd->store_data_hi = (data >> 32) & 0xffffffff;
}

struct amd_iommu_command_invalidate_devtab_entry {
        u16 device_id;
        u16 rsvd0;
        u16 rsvd1;
        u8 rsvd2;
        u8 command;
        u32 rsvd3;
        u32 rsvd4;
};


static inline void
amd_iommu_command_invalidate_devtab_entry(struct amd_iommu_command_invalidate_devtab_entry *cmd,
                                          u16 device_id)
{
        memset(cmd, 0, sizeof(*cmd));
        cmd->device_id = device_id;
        cmd->command = 0x02 << 4;
}


struct amd_iommu_command_invalidate_iommu_pages {
        u32 pasid;      /* 0:19 used only */
        u16 domain_id;
        u8 rsdv0;
        u8 command;
        u32 address_lo_flags;
        u32 address_hi;
};


/*
 * - address must be aligned to size.
 */
static inline void
amd_iommu_command_invalidate_iommu_pages(struct amd_iommu_command_invalidate_iommu_pages *cmd,
                                         u64 address, size_t size, u16 domain_id,
                                         bool invalidate_directories,
                                         bool nested, u32 pasid)
{
        memset(cmd, 0, sizeof(*cmd));
        cmd->domain_id = domain_id;
        cmd->command = 0x03 << 4;
        cmd->address_lo_flags = (u32) address;
        cmd->address_hi = address >> 32;
        if (size != PAGE_SIZE) {
                cmd->address_lo_flags |= 0x01; /* S: size */
                if (size <= 0x100000000) {
                        cmd->address_lo_flags |= ((size - 1) >> 1) & ~0xfffU;
                } else {
                        cmd->address_lo_flags |= 0xffffffff << 12;
                        cmd->address_hi |= ((size - 0x100000000ULL - 1) >> 1);
                }
        }
        if (invalidate_directories) {
                cmd->address_lo_flags |= 0x02; /* PDE: page directory entries */
        }
        if (nested) {
                cmd->pasid = pasid;
                cmd->address_lo_flags |= 0x04; /* GN: guest/nested */
        }
}


struct amd_iommu_command_invalidate_iotlb_pages {
        u16 device_id;
        u8 pasid_mid;
        u8 maxpend;
        u16 queue_id;
        u8 pasid_lo;
        u8 cmd_pasid_hi;
        u32 address_lo_flags;
        u32 address_hi;
} __packed;


/*
 * - address must be aligned to size.
 */
static inline void amd_iommu_command_invalidate_iotlb_pages(struct amd_iommu_command_invalidate_iotlb_pages *cmd,
                                                            u64 address, size_t size, u16 device_id,
                                                            unsigned int maxpend,
                                                            bool nested, unsigned int pasid)
{
        memset(cmd, 0, sizeof(*cmd));
        cmd->device_id = device_id;
        cmd->pasid_mid = (pasid >> 8) & 0xff;
        cmd->maxpend = maxpend;
        cmd->pasid_lo = pasid & 0xff;
        cmd->cmd_pasid_hi = (0x04 << 4) | ((pasid >> 16) & 0x0f);
        cmd->address_lo_flags = (u32) address;
        cmd->address_hi = (u32) (address >> 32);
        if (size != PAGE_SIZE) {
                cmd->address_lo_flags |= 0x01; /* S: size */
                if (size <= 0x100000000) {
                        cmd->address_lo_flags |= ((size - 1) >> 1) & ~0xfffU;
                } else {
                        cmd->address_lo_flags |= 0xffffffff << 12;
                        cmd->address_hi |= ((size - 0x100000000ULL - 1) >> 1);
                }
        }
        if (nested) {
                cmd->address_lo_flags |= 0x04;  /* GN: nested */
        }
}



struct amd_iommu_command_invalidate_iommu_all {
        u32 rsvd0;
        u16 rsvd1;
        u8 rsvd2;
        u8 command;
        u32 rsvd4;
        u32 rsvd5;
};


static inline void
amd_iommu_command_invalidate_iommu_all(struct amd_iommu_command_invalidate_iommu_all *cmd)
{
        memset(cmd, 0, sizeof(*cmd));
        cmd->command = 0x08 << 4;
}


union amd_iommu_command {
        struct amd_iommu_command_completion_wait completion_wait;
        struct amd_iommu_command_invalidate_devtab_entry invalidate_devtab_entry;
        struct amd_iommu_command_invalidate_iommu_pages invalidate_iommu_pages;
        struct amd_iommu_command_invalidate_iotlb_pages invalidate_iotlb_pages;
        struct amd_iommu_command_invalidate_iommu_all invalidate_iommu_all;
};


static_assert(sizeof(union amd_iommu_command) == 16);


void amd_iommu_command_send(struct amd_iommu *iommu, void *command);
void amd_iommu_command_wait(struct amd_iommu *iommu);
void amd_iommu_invalidate_all(struct amd_iommu *iommu);


struct amd_iommu_dma_domain_passthrough {
};


struct amd_iommu_dma_domain_translated {
        paddr_t page_table_root_pointer_address;
        void *page_table_root_pointer;
        unsigned int page_table_levels;
};


struct amd_iommu_dma_domain_double_translated {
        paddr_t page_table_root_pointer_address;
        void *page_table_root_pointer;
        unsigned int page_table_levels;

        unsigned int pasid_levels;
        unsigned int guest_paging_levels;
        paddr_t gcr3_address;
        void *gcr3;
};


struct amd_iommu_dma_domain_data {
        unsigned int domain_id;

        union {
                struct amd_iommu_dma_domain_passthrough passthrough;
                struct amd_iommu_dma_domain_translated translated;
                struct amd_iommu_dma_domain_double_translated double_translated;
        };
};


static inline struct amd_iommu_dma_domain_data *
iommu_dma_domain_to_amd(struct iommu_dma_domain *dma_domain)
{
        return dma_domain->iommu_private_data;
}


struct amd_iommu_dte {
        union {
                u64 dte[4];
                u128 dte128[2];
        };
};

static_assert(sizeof(struct amd_iommu_dte) == 32);


struct amd_iommu_device_data {
        bool has_iotlb;
        unsigned int inval_iotlb_queue_depth;
        unsigned int dte_idx;
        struct amd_iommu_dte dte_cur, dte_old;
};


static inline struct amd_iommu_device_data *
device_to_amd_iommu_data(struct device *device)
{
        return device->iommu_private_data;
}

