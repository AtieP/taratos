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


#include <acpi/acpi.h>
#include <lib/print.h>
#include <panic.h>

#include "amd_iommu_internal.h"

struct acpi_ivrs_ivhd_common {
        u8 type;
        u8 flags;
        u16 length;
        u16 iommu_device_id;
        u16 capability_offset;
} __packed;


#define IVHD_11H_FLAGS_COHERENT  (1 << 5)
#define IVHD_11H_FLAGS_IOTLBSUP  (1 << 4)
#define IVHD_11H_FLAGS_ISOC      (1 << 3)
#define IVHD_11H_FLAGS_RESPASSPW (1 << 2)
#define IVHD_11H_FLAGS_PASSPW    (1 << 1)
#define IVHD_11H_FLAGS_HTTUNEN   (1 << 0)

#define IVHD_11H_INFO_UNITID_SHIFT 8
#define IVHD_11H_INFO_UNITID_MASK  0x1f
#define IVHD_11H_INFO_MSINUM_SHIFT 0
#define IVHD_11H_INFO_MSINUM_MASK  0x1f

#define IVHD_11H_ATTRIBUTES_MSINUMPPR_SHIFT  23
#define IVHD_11H_ATTRIBUTES_MSINUMPPR_MASK   0x1f
#define IVHD_11H_ATTRIBUTES_PNBANKS_SHIFT    17
#define IVHD_11H_ATTRIBUTES_PNBANKS_MASK     0x3f
#define IVHD_11H_ATTRIBUTES_PNCOUNTERS_SHIFT 13
#define IVHD_11H_ATTRIBUTES_PNCOUNTERS_MASK  0x0f
#define IVHD_11H_ATTRIBUTES_HATDIS_SHIFT     0
#define IVHD_11H_ATTRIBUTES_HATDIS_MASK      0x01


struct acpi_ivrs_ivhd_type_11h {
        struct acpi_ivrs_ivhd_common hdr;
        u64 iommu_base_address;
        u16 pci_segment_group;
        u16 iommu_info;
        u32 iommu_attributes;
        u64 efr_register_image;
        u64 efr_register_image_2;
        char ivhd_device_entries[];
} __packed;


struct acpi_ivrs_ivhd_type_40h {
        struct acpi_ivrs_ivhd_common hdr;
        u64 iommu_base_address;
        u16 pci_segment_group;
        u16 iommu_info;
        u32 iommu_attributes;
        u64 efr_register_image;
        u64 efr_register_image_2;
        char ivhd_device_entries[];
} __packed;


struct acpi_ivhd_device_entry_4 {
        u8 type;
        u16 device_id;
        u8 dte_setting;
} __packed;


struct acpi_ivhd_device_entry_8 {
        u8 type;
        u16 device_id_a;
        u8 dte_setting;
        u16 device_id_b;
        u8 zero;
} __packed;


struct acpi_ivhd_device_entry_special {
        u8 type;
        u16 zero;
        u8 dte_setting;
        u8 handle;
        u16 device_id;
        u8 variety;
} __packed;


struct acpi_ivhd_device_entry_acpi {
        u8 type;
        u16 device_id;
        u8 dte_setting;
        char hid[8];
        char cid[8];
        u8 uid_format;
        u8 uid_len;
        char uid[];
} __packed;


#define IVINFO_HTATSRESV_SHIFT         22
#define IVINFO_HTATSRESV_MASK          0x01
#define IVINFO_VASIZE_SHIFT            21
#define IVINFO_VASIZE_MASK             0x7f
#define IVINFO_PASIZE_SHIFT            8
#define IVINFO_PASIZE_MASK             0x7f
#define IVINFO_GVASIZE_SHIFT           5
#define IVINFO_GVASIZE_MASK            0x07
#define IVINFO_DMA_REMAP_SUPPORT_SHIFT 1
#define IVINFO_DMA_REMAP_SUPPORT_MASK  1
#define IVINFO_EFRSUP_SHIFT            0
#define IVINFO_EFRSUP_MASK             1

struct acpi_ivrs {
        struct acpi_sdt_hdr hdr;
        u32 ivinfo;
        u64 reserved;
        char ivdbs[];
} __packed;


static u32 ivinfo;


static void
process_ivrs_entries(struct acpi_ivrs *ivrs, unsigned char type, void (*callback)(void *))
{
        size_t i;
        struct acpi_ivrs_ivhd_common *ivhd;

        for (i = 0; i < ivrs->hdr.length - sizeof(*ivrs);) {
                ivhd = (struct acpi_ivrs_ivhd_common *) &ivrs->ivdbs[i];
                if (ivhd->type == type) {
                        callback(ivhd);
                }
                i += ivhd->length;
        }
}


static void
process_11h_entry_features(struct amd_iommu *iommu, struct acpi_ivrs_ivhd_type_11h *ivhd)
{
        u64 efr = ivhd->efr_register_image;

        iommu->pci_address = pci_sbdf(
                ivhd->pci_segment_group, 
                ivhd->hdr.iommu_device_id >> 8,
                (ivhd->hdr.iommu_device_id >> 3) & 0x1f,
                ivhd->hdr.iommu_device_id & 0x07);
        iommu->pci_secure_dev_cap_off = ivhd->hdr.capability_offset;
        iommu->mmio_base_address = ivhd->iommu_base_address;

        iommu->recommended_settings.ht_coherent =
                ivhd->hdr.flags & IVHD_11H_FLAGS_COHERENT;
        iommu->features.ats_supported =
                ivhd->hdr.flags & IVHD_11H_FLAGS_IOTLBSUP;
        iommu->recommended_settings.ht_isoc =
                ivhd->hdr.flags & IVHD_11H_FLAGS_ISOC;
        iommu->recommended_settings.ht_res_pass_pw =
                ivhd->hdr.flags & IVHD_11H_FLAGS_RESPASSPW;
        iommu->recommended_settings.ht_pass_pw =
                ivhd->hdr.flags & IVHD_11H_FLAGS_PASSPW;
        iommu->recommended_settings.ht_tun_en =
                ivhd->hdr.flags & IVHD_11H_FLAGS_HTTUNEN;

        iommu->unit_id =
                (ivhd->iommu_info >> IVHD_11H_INFO_UNITID_SHIFT) & IVHD_11H_INFO_UNITID_MASK;
        iommu->msi_event_log =
                (ivhd->iommu_info >> IVHD_11H_INFO_MSINUM_SHIFT) & IVHD_11H_INFO_MSINUM_MASK;

        iommu->features.hat_supported = 
                !((ivhd->iommu_attributes >> IVHD_11H_ATTRIBUTES_HATDIS_SHIFT) & IVHD_11H_ATTRIBUTES_HATDIS_MASK);
        if (iommu->features.hat_supported) {
                iommu->features.host_address_levels_max =
                        4 + ((efr >> AMD_IOMMU_EFR_HATS_SHIFT) & AMD_IOMMU_EFR_HATS_MASK);
                iommu->iommu.dpa_bits =
                        12 + 9 * iommu->features.host_address_levels_max;
        }

        iommu->features.invalidate_all_supported =
                (efr >> AMD_IOMMU_EFR_IASUP_SHIFT) & AMD_IOMMU_EFR_IASUP_MASK;

        iommu->features.gt_supported =
                (efr >> AMD_IOMMU_EFR_GTSUP_SHIFT) & AMD_IOMMU_EFR_GTSUP_MASK;
        if (iommu->features.gt_supported) {
                iommu->features.guest_address_levels_max =
                        4 + ((efr >> AMD_IOMMU_EFR_GATS_SHIFT) & AMD_IOMMU_EFR_GATS_MASK);
                iommu->iommu.dva_bits =
                        12 + 9 * iommu->features.guest_address_levels_max;
                iommu->features.gio_supported =
                        (efr >> AMD_IOMMU_EFR_GIOSUP_SHIFT) & AMD_IOMMU_EFR_GIOSUP_MASK;
                iommu->features.nx_supported =
                        (efr >> AMD_IOMMU_EFR_NXSUP_SHIFT) & AMD_IOMMU_EFR_NXSUP_MASK;
                iommu->features.us_supported =
                        (efr >> AMD_IOMMU_EFR_USSUP_SHIFT) & AMD_IOMMU_EFR_USSUP_MASK;
                iommu->features.pasid_max =
                        (1U << ((efr >> AMD_IOMMU_EFR_PASMAX_SHIFT) & AMD_IOMMU_EFR_PASMAX_MASK)) - 1;
                /* TODO: implement multiple levels of PASIDs. */
                iommu->features.pasid_max = min(511U, iommu->features.pasid_max);
                iommu->iommu.pasid_max =
                        iommu->features.pasid_max;
                iommu->features.gcr3_max_levels =
                        1 + (1U << ((efr >> AMD_IOMMU_EFR_GLXSUP_SHIFT) & AMD_IOMMU_EFR_GLXSUP_MASK));
                iommu->features.ppr_supported =
                        (efr >> AMD_IOMMU_EFR_PPRSUP_SHIFT) & AMD_IOMMU_EFR_PPRSUP_MASK;
                if (iommu->features.ppr_supported) {
                        iommu->msi_ppr_log =
                                (ivhd->iommu_attributes >> IVHD_11H_ATTRIBUTES_MSINUMPPR_SHIFT) & IVHD_11H_ATTRIBUTES_MSINUMPPR_MASK;
                }
        }


        /*
         * Even Linux assumes it's true (unless I am missing something.) If your
         * IOMMU doesn't support interrupt remapping, then that sucks, lol, I 
         * am not going to probe anything
         */
        iommu->features.int_tr_supported = true;
        if (iommu->features.int_tr_supported) {
                iommu->features.x2apic_int_tr_supported =
                        (efr >> AMD_IOMMU_EFR_XTSUP_SHIFT) & AMD_IOMMU_EFR_XTSUP_MASK;
                iommu->features.gvapic_supported =
                        ((efr >> AMD_IOMMU_EFR_GASUP_SHIFT) & AMD_IOMMU_EFR_GASUP_MASK)
                        && ((efr >> AMD_IOMMU_EFR_GAMSUP_SHIFT) & AMD_IOMMU_EFR_GAMSUP_MASK);
                if (iommu->features.gvapic_supported) {
                        iommu->features.gappi_supported =
                                (efr >> AMD_IOMMU_EFR_GAPPISUP_SHIFT) & AMD_IOMMU_EFR_GAPPISUP_MASK;
                        if (pci_cfg_readd_raw(iommu->pci_address, iommu->pci_secure_dev_cap_off + AMD_IOMMU_CAP_SECURE_DEV_HDR) & AMD_IOMMU_CAP_SECURE_DEV_HDR_CAPEXT) {
                                iommu->msi_gvapic_log =
                                        pci_cfg_readd_raw(iommu->pci_address, iommu->pci_secure_dev_cap_off + AMD_IOMMU_CAP_SECURE_DEV_MISC_INFO_1) & 0x1f;
                        } else {
                                panic("amd_iommu: Guest Virtual APIC supported, but cannot retrieve its log's MSI!");
                        }
                }
        }

        iommu->features.performance_counters_supported =
                (efr >> AMD_IOMMU_EFR_PCSUP_SHIFT) & AMD_IOMMU_EFR_PCSUP_MASK;
        if (iommu->features.performance_counters_supported) {
                iommu->features.performance_counter_banks =
                        (ivhd->iommu_attributes >> IVHD_11H_ATTRIBUTES_PNBANKS_SHIFT) & IVHD_11H_ATTRIBUTES_PNBANKS_MASK;
                iommu->features.performance_counters_per_bank =
                        (ivhd->iommu_attributes >> IVHD_11H_ATTRIBUTES_PNCOUNTERS_SHIFT) & IVHD_11H_ATTRIBUTES_PNCOUNTERS_MASK;
        }

        iommu->features.smi_filter_supported =
                (efr >> AMD_IOMMU_EFR_SMIFSUP_SHIFT) & AMD_IOMMU_EFR_SMIFSUP_MASK;
        if (iommu->features.smi_filter_supported) {
                iommu->features.smi_filters =
                        1 << ((efr >> AMD_IOMMU_EFR_SMIFRC_SHIFT) & AMD_IOMMU_EFR_SMIFRC_MASK);
        }

        if (!iommu->features.hat_supported) {
                print("amd_iommu: warning: IOMMU at BDF %x does not support "
                      "Host Address Translation! This means that DMA remapping "
                      "is not supported. If using QEMU, make sure you're including "
                      "the dma_remap=on,dma_translation=on options.\n");
        }
}


static struct amd_iommu_pci_device_fw_info *
iommu_pci_device_fw_info_alloc(void)
{
        struct amd_iommu_pci_device_fw_info *info;        
        info = malloc(sizeof(struct amd_iommu_pci_device_fw_info), OBJECT_ALLOC_ZERO | OBJECT_ALLOC_NO_FAIL);
        return info;
}


static struct amd_iommu_special_device_fw_info *
iommu_special_device_fw_info_alloc(void)
{
        struct amd_iommu_special_device_fw_info *info;        
        info = malloc(sizeof(struct amd_iommu_special_device_fw_info), OBJECT_ALLOC_ZERO | OBJECT_ALLOC_NO_FAIL);
        return info;
}


static struct amd_iommu_acpi_device_fw_info *
iommu_acpi_device_fw_info_alloc(void)
{
        struct amd_iommu_acpi_device_fw_info *info;        
        info = malloc(sizeof(struct amd_iommu_acpi_device_fw_info), OBJECT_ALLOC_ZERO | OBJECT_ALLOC_NO_FAIL);
        return info;
}


static void
process_40h_entry_device_entries(struct amd_iommu *iommu, void *ivdb)
{
        struct acpi_ivrs_ivhd_type_40h *ivhd = ivdb;
        size_t len = ivhd->hdr.length - sizeof(*ivhd), i;
        void *ptr;
        bool exit = false;
        unsigned char type;
        struct amd_iommu_pci_device_fw_info *pci_info = nullptr;
        struct amd_iommu_special_device_fw_info *special_info = nullptr;
        struct amd_iommu_acpi_device_fw_info *acpi_info = nullptr;

        for (i = 0; i < len && !exit; ) {
                ptr = &ivhd->ivhd_device_entries[i];
                type = *(unsigned char *) ptr;

                switch (type) {
                        case 0x00:
                                /* Null */
                                i += 4;
                                break;

                        case 0x01: {
                                /* Applies to all devices */
                                struct acpi_ivhd_device_entry_4 *ent = ptr;
                                iommu->pci_info_all_info_present = true;
                                iommu->pci_info_all_info.setting = ent->dte_setting;
                                i += 4;
                                break;
                        }

                        case 0x02: {
                                /* Applies to specific device */
                                struct acpi_ivhd_device_entry_4 *ent = ptr;
                                pci_info = iommu_pci_device_fw_info_alloc();
                                pci_info->addr_start = ent->device_id;
                                pci_info->addr_end = ent->device_id;
                                pci_info->setting = ent->dte_setting;
                                dlist_add_tail(&iommu->amd_iommu_pci_device_fw_info, &pci_info->node);
                                pci_info = nullptr;
                                i += 4;
                                break;
                        }

                        case 0x03: {
                                /* Start device range */
                                struct acpi_ivhd_device_entry_4 *ent = ptr;
                                pci_info = iommu_pci_device_fw_info_alloc();
                                pci_info->addr_start = ent->device_id;
                                pci_info->setting = ent->dte_setting;
                                i += 4;
                                break;
                        }

                        case 0x04: {
                                /* End device range */
                                struct acpi_ivhd_device_entry_4 *ent = ptr;
                                if (!pci_info) {
                                        panic("amd_iommu: buggy firmware (mismatched end device range)\n");
                                }
                                pci_info->addr_end = ent->device_id;
                                dlist_add_tail(&iommu->amd_iommu_pci_device_fw_info, &pci_info->node);
                                pci_info = nullptr;
                                i += 4;
                                break;
                        }
                                
                        case 0x20:
                        case 0x21:
                        case 0x22:
                                /* I/O Virtualization Memory Definition Block */
                                print("amd_iommu: unimplemented IVMDB entry %hhx\n", type);
                                i += 8;
                                break;

                        case 0x05 ... 0x1f:
                        case 0x23 ... 0x41:
                                /* Reserved */
                                print("amd_iommu: unimplemented entry %hhx\n", type);
                                i += 4;
                                break;
                        
                        case 0x42: {
                                /* Alias specific device */
                                struct acpi_ivhd_device_entry_8 *ent = ptr;
                                pci_info = iommu_pci_device_fw_info_alloc();
                                pci_info->alias = true;
                                pci_info->addr_start = ent->device_id_a;
                                pci_info->addr_end = ent->device_id_a;
                                pci_info->alias_start = ent->device_id_b;
                                pci_info->alias_end = ent->device_id_b;
                                pci_info->setting = ent->dte_setting;
                                dlist_add_tail(&iommu->amd_iommu_pci_device_fw_info, &pci_info->node);
                                pci_info = nullptr;
                                i += 8;
                                break;
                        }

                        case 0x43: {
                                /* Start alias device range */
                                struct acpi_ivhd_device_entry_8 *ent = ptr;
                                pci_info = iommu_pci_device_fw_info_alloc();
                                pci_info->alias = true;
                                pci_info->addr_start = ent->device_id_a;
                                pci_info->addr_end = ent->device_id_a;
                                pci_info->alias_start = ent->device_id_b;
                                pci_info->alias_end = ent->device_id_b;
                                pci_info->setting = ent->dte_setting;
                                i += 8;
                                break;
                        }

                        case 0x48: {
                                /* Special device */
                                struct acpi_ivhd_device_entry_special *ent = ptr;
                                special_info = iommu_special_device_fw_info_alloc();
                                special_info->addr = ent->device_id;
                                special_info->handle = ent->handle;
                                special_info->setting = ent->dte_setting;
                                special_info->variety = ent->variety;
                                dlist_add_tail(&iommu->amd_iommu_special_device_fw_info, &special_info->node);
                                i += 8;
                                break;
                        }

                        case 0x44 ... 0x47:
                        case 0x49 ... 0x7f:
                                print("amd_iommu: unimplemented entry %hhx\n", type);
                                i += 8;
                                break;

                        case 0xf0: {
                                struct acpi_ivhd_device_entry_acpi *ent = ptr;
                                acpi_info = iommu_acpi_device_fw_info_alloc();
                                acpi_info->addr = ent->device_id;
                                acpi_info->settings = ent->dte_setting;
                                memcpy(acpi_info->hid, ent->hid, sizeof(acpi_info->hid));
                                memcpy(acpi_info->cid, ent->cid, sizeof(acpi_info->cid));
                                if (ent->uid_len != 0 && ent->type == 2) {
                                        acpi_info->uid = true;
                                        acpi_info->uid_str = malloc(ent->uid_len + 1, OBJECT_ALLOC_ZERO | OBJECT_ALLOC_NO_FAIL);
                                        memcpy(acpi_info->uid_str, ent->uid, ent->uid_len);
                                } else if (ent->uid_len != 0 && ent->type == 1) {
                                        print("amd_iommu: TODO: handle integral UID in ACPI device entry\n");
                                }
                                dlist_add_tail(&iommu->amd_iommu_acpi_device_fw_info, &acpi_info->node);
                                i += sizeof(*ent) + ent->uid_len;
                                break;
                        }

                        case 0x80 ... 0xef:
                        case 0xf1 ... 0xff:
                                print("amd_iommu: unimplemented variable length entry %hhx - skipping other entries\n", type);
                                exit = true;
                                break;
                }
        }
}


static void
process_40h_entry(void *ivdb)
{
        struct acpi_ivrs_ivhd_type_40h *ivhd = ivdb;
        struct amd_iommu *iommu = amd_iommu_find(ivhd->hdr.iommu_device_id);

        if (iommu) {
                return;
        }

        iommu = amd_iommu_alloc();
        if (!iommu) {
                return;
        }

        process_11h_entry_features(iommu, ivdb);
        process_40h_entry_device_entries(iommu, ivdb);

        amd_iommu_setup(iommu);
}


static void
process_40h_entries(struct acpi_ivrs *ivrs)
{
        process_ivrs_entries(ivrs, 0x40, process_40h_entry);
}


static void
process_11h_entries(struct acpi_ivrs *ivrs)
{
        /*
         * The only difference is that there are no 0x40 entries inside describing
         * ACPI stuff
         */
        process_ivrs_entries(ivrs, 0x11, process_40h_entry);
}


int
amd_iommu_discover(void)
{
        struct acpi_ivrs *ivrs = acpi_table_get("IVRS");
        if (!ivrs) {
                print("amd_iommu: no IVRS table\n");
                return -ERROR_UNSUPPORTED;
        }

        ivinfo = ivrs->ivinfo;

        if (((ivinfo >> IVINFO_EFRSUP_SHIFT) & IVINFO_EFRSUP_MASK) == 0) {
                print("amd_iommu: EFR (Extended Feature Register) not supported\n");
                return -ERROR_UNSUPPORTED;
        }

        if (ivrs->hdr.revision >= 0x02) {
                process_40h_entries(ivrs);
        }

        process_11h_entries(ivrs);

        /* Willingly not supporting 10h entries */
        return 0;
}