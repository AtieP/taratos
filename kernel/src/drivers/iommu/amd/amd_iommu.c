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
#include <lib/lists.h>
#include <lib/spinlock.h>
#include <lib/print.h>
#include <mm/mm.h>
#include <panic.h>


#include "amd_iommu_internal.h"


/*
 * TODO:
 * - PPR support
 * - Remove the insane amount of panics in the MSI registering
 * - Implement memory and interrupt remapping
 * - Implement SMI and SMRAM filters
 */

struct iommu_ops amd_iommu_ops;
struct dlist_node amd_iommu_list;

static_assert(PAGE_SIZE == 4096);
static_assert(HUGE_PAGE_SIZE == 1 * 1024 * 1024 * 1024);


static void
amd_iommu_features_print(struct amd_iommu *iommu)
{
        print("amd_iommu: PCI SBDF %x, Hypertransport ID %x,\n"
              "           event log MSI vector %u, MMIO base address %#llx\n"
              "           Recommended settings:\n"
              "           - ht_tun_en:      %hhu\n"
              "           - ht_pass_pwd:    %hhu\n"
              "           - ht_res_pass_pw: %hhu\n"
              "           - ht_isoc:        %hhu\n"
              "           - ht_coherent:    %hhu\n"
              "           Features:\n"
              "           - INVALIDATE_IOMMU_ALL:      %hhu\n",
                        iommu->pci_address, iommu->unit_id,
                        iommu->msi_event_log, iommu->mmio_base_address,
                        iommu->recommended_settings.ht_tun_en,
                        iommu->recommended_settings.ht_pass_pw,
                        iommu->recommended_settings.ht_res_pass_pw,
                        iommu->recommended_settings.ht_isoc,
                        iommu->recommended_settings.ht_coherent,
                        iommu->features.invalidate_all_supported);

        print("           - Host address translation:  %hhu\n",
                        iommu->features.hat_supported);
        if (iommu->features.hat_supported) {
                print("             - Maximum levels: %hhu\n", iommu->features.host_address_levels_max);
        }

        print("           - Guest address translation: %hhu\n",
                        iommu->features.gt_supported);
        if (iommu->features.gt_supported) {
                print("             - Maximum levels: %hhu\n"
                      "             - Maximum PASIDs: %u\n"
                      "             - Maximum guest CR3s levels: %u\n"
                      "             - Guest I/O Protection (no PASID = PASID 0): %hhu\n"
                      "             - PASID PMR and EXE: %hhu\n"
                      "             - ATS: %hhu\n"
                      "             - PPR: %hhu\n",
                        iommu->features.guest_address_levels_max,
                        iommu->features.pasid_max, iommu->features.gcr3_max_levels,
                        iommu->features.gio_supported, iommu->features.nx_supported,
                        iommu->features.us_supported, iommu->features.ats_supported,
                        iommu->features.ppr_supported);

                        if (iommu->features.ppr_supported) {        
                                print("             - PPR MSI: %u\n",
                                      iommu->msi_ppr_log);        
                        }
        }

        print("           - Interrupt remapping:       %hhu\n",
                        iommu->features.int_tr_supported);
        if (iommu->features.int_tr_supported) {
                print("             - X2APIC interrupt remapping: %hhu\n"
                      "             - Guest Virtual APIC support: %hhu\n"
                      "             - GAPPI support: %hhu\n",
                        iommu->features.x2apic_int_tr_supported,
                        iommu->features.gvapic_supported,
                        iommu->features.gappi_supported);
        }

        print("           - Performance counters:      %hhu\n",
                        iommu->features.performance_counters_supported);
        if (iommu->features.performance_counters_supported) {
                print("             - Performance counter banks:      %hhu\n"
                      "             - Performance counters per bank:  %hhu\n",
                        iommu->features.performance_counter_banks,
                        iommu->features.performance_counters_per_bank);
        }

        print("           - SMI Filters:               %hhu\n",
                        iommu->features.smi_filter_supported
                        ? iommu->features.smi_filters
                        : 0);
}


/*
 * Sets the value of a 64-bit register.
 * The variadic arguments are expected to be tuples of shift, mask, value.
 */
void
amd_iommu_mmio_setq(struct amd_iommu *iommu, unsigned int offset, unsigned int n, ...)
{
        va_list v;
        u64 shift, mask, value, data = 0;

        va_start(v, n);

        while (n--) {
                shift = va_arg(v, u64);
                mask = va_arg(v, u64);
                value = va_arg(v, u64);

                data |= ((value & mask) << shift);
        }

        amd_iommu_mmio_writeq(iommu, offset, data);
}


/*
 * Updates the value of a 64-bit register.
 * The variadic arguments are expected to be tuples of shift, mask, value.
 */
void
amd_iommu_mmio_updateq(struct amd_iommu *iommu, unsigned int offset, unsigned int n, ...)
{
        va_list v;
        u64 shift, mask, value, data;

        data = readq(iommu->mmio + offset);
        va_start(v, n);

        while (n--) {
                shift = va_arg(v, u64);
                mask = va_arg(v, u64);
                value = va_arg(v, u64);

                data &= ~(mask << shift);
                data |= (value & mask) << shift;
        }

        va_end(v);

        amd_iommu_mmio_writeq(iommu, offset, data);
}


/*
 * Updates a DTE entry.
 * The variadic arguments are expected to be tuples of shift, mask, value.
 */
void
amd_iommu_dte_update_raw(struct device *device, unsigned int n, ...)
{
        va_list v;
        u64 shift, mask, value, *data;
        struct amd_iommu_device_data *iommu_device = device_to_amd_iommu_data(device);
        struct amd_iommu_dte *dte = &iommu_device->dte_cur;

        va_start(v, n);

        while (n--) {
                shift = va_arg(v, u64);
                mask = va_arg(v, u64);
                value = va_arg(v, u64);

                if (shift < 64) {
                        data = &dte->dte[0];
                } else if (shift < 128) {
                        shift -= 64;
                        data = &dte->dte[1];
                } else if (shift < 192) {
                        shift -= 128;
                        data = &dte->dte[2];
                } else if (shift < 256) {
                        shift -= 192;
                        data = &dte->dte[3];
                } else {
                        panic("amd_iommu: invalid shift %llx\n", shift);
                }

                *data &= ~(mask << shift);
                *data |= (value & mask) << shift;
        }

        va_end(v);
}


static unsigned int
amd_iommu_domain_id_get(struct amd_iommu *amd_iommu)
{
        unsigned int ret;

        ret = atomic_fetch_inc(&amd_iommu->domain_id_counter, memory_order_relaxed);
        if (ret == 65536) {
                panic("amd_iommu: exhausted Domain IDs\n");
        }

        return ret;
}


/*
 * Does not call amd_iommu_command_wait.
 */
void
amd_iommu_dte_commit(struct device *device)
{
        struct amd_iommu_device_data *iommu_data = device_to_amd_iommu_data(device);
        struct amd_iommu *iommu = iommu_to_amd_iommu(device->iommu_group->iommu);
        struct amd_iommu_dte *dte = &iommu->device_table[iommu_data->dte_idx];
        struct amd_iommu_command_invalidate_devtab_entry cmd;

        writeq(&dte->dte[3], iommu_data->dte_cur.dte[3]);
        writeq(&dte->dte[2], iommu_data->dte_cur.dte[2]);
        arch_cmpxchg128(&dte->dte128[0], dte->dte128[0], iommu_data->dte_cur.dte128[0]);

        iommu_data->dte_old = iommu_data->dte_cur;

        /*
         * In some cases, it is not necessary to invalidate the devtab entry,
         * but QEMU forces us to do so...
         */

        amd_iommu_command_invalidate_devtab_entry(&cmd, iommu_data->dte_idx);
        amd_iommu_command_send(iommu, &cmd);
}


void
amd_iommu_command_copy_tail_update(struct amd_iommu *iommu, void *command)
{
        u64 head, tail;

        spinlock(&iommu->command_buffer_lock);

        tail = amd_iommu_mmio_readq(iommu, AMD_IOMMU_MMIO_COMMAND_TAIL) % iommu->command_buffer_size;

        /* Little polling won't hurt */
        head = amd_iommu_mmio_readq(iommu, AMD_IOMMU_MMIO_COMMAND_HEAD) % iommu->command_buffer_size;
        while (head == (tail + 16) % iommu->command_buffer_size) {
                head = amd_iommu_mmio_readq(iommu, AMD_IOMMU_MMIO_COMMAND_HEAD);
        }

        memcpy(iommu->command_buffer + tail, command, 16);
        tail = (tail + 16) % iommu->command_buffer_size;
        amd_iommu_mmio_writeq(iommu, AMD_IOMMU_MMIO_COMMAND_TAIL, tail);

        spinunlock(&iommu->command_buffer_lock);
}


void
amd_iommu_command_send(struct amd_iommu *iommu, void *command)
{
        amd_iommu_command_copy_tail_update(iommu, command);
}


void
amd_iommu_invalidate_all(struct amd_iommu *iommu)
{
        if (iommu->features.invalidate_all_supported) {
                struct amd_iommu_command_invalidate_iommu_all cmd;
                amd_iommu_command_invalidate_iommu_all(&cmd);
                amd_iommu_command_send(iommu, &cmd);
                amd_iommu_command_wait(iommu);
        } else {
                print("amd_iommu: invalidate all not supported!\n");
                /* TODO */
        }
}


struct amd_iommu_wait_request {
        u64 completed __align(8);
        struct wait_queue wq;
        struct dlist_node node;
};


void
amd_iommu_command_wait(struct amd_iommu *iommu)
{
        struct amd_iommu_command_completion_wait wait;
        struct amd_iommu_wait_request *req;
        bool irq_flags;

        /*
         * We are going to exploit the fact that when the IOMMU executes a
         * COMPLETION_WAIT command, it can write to an arbitrary SPA.
         * When all the commands preceding it are completed, then @req->completed = 1,
         * the IOMMU will raise an event log interrupt to signal the ComWaitInt status
         * bit has been set, and the IRQ handler will wake all tasks waiting for their
         * commands to complete.
         */

        req = malloc(sizeof(struct amd_iommu_wait_request), OBJECT_ALLOC_NO_WAIT);
        if (!req) {
                print("amd_iommu: could not allocate wait request\n");
                return;
        }

        req->completed = 0;
        wait_queue_init(&req->wq);

        spinlock_irq(&iommu->command_buffer_wait_requests_lock, &irq_flags);
        dlist_add_tail(&iommu->command_buffer_wait_requests, &req->node);
        spinunlock_irq(&iommu->command_buffer_wait_requests_lock, &irq_flags);

        amd_iommu_command_completion_wait(&wait, phys_rvmap(&req->completed), 1, true, true, false);

        wait_queue_block_wakers(&req->wq, &irq_flags);
        amd_iommu_command_copy_tail_update(iommu, &wait);
        wait_queue_wait_locked(&req->wq, false);
        if (irq_flags) {
                arch_cpu_irqs_enable();
        }

        free(req);
}


static void
amd_iommu_irq_handle_completion_wait(struct amd_iommu *iommu, u64 status)
{
        struct amd_iommu_wait_request *wait_request;

        if (status & AMD_IOMMU_STATUS_COMWAITINT) {
                /* Wake up tasks waiting on command completion */
                amd_iommu_mmio_writeq(iommu, AMD_IOMMU_MMIO_STATUS, AMD_IOMMU_STATUS_COMWAITINT);

                spinlock(&iommu->command_buffer_wait_requests_lock);
                for_each_dlist_entry_safe(&iommu->command_buffer_wait_requests, wait_request_) {
                        wait_request = dlist_entry(wait_request_, struct amd_iommu_wait_request, node);
                        if (wait_request->completed) {
                                wait_queue_wake_tasks(&wait_request->wq, WAKE_ALL_TASKS);
                                dlist_del(&wait_request->node);
                        }
                }
                spinunlock(&iommu->command_buffer_wait_requests_lock);
        }
}


/* TODO: clean up this. */
static void
amd_iommu_irq_handle_event_log(struct amd_iommu *iommu, u64 status)
{
        if (status & AMD_IOMMU_STATUS_EVENTLOGINT) {
                print("amd_iommu: Event log interrupt\n");
                        amd_iommu_mmio_writeq(iommu, AMD_IOMMU_MMIO_STATUS, AMD_IOMMU_STATUS_EVENTLOGINT);

                u64 head = amd_iommu_mmio_readq(iommu, AMD_IOMMU_MMIO_EVENT_LOG_HEAD),
                tail = amd_iommu_mmio_readq(iommu, AMD_IOMMU_MMIO_EVENT_LOG_TAIL);
                while (head != tail) {
                        u32 datum = readd(iommu->event_log + head + 4);
                        print("---- event is %llx\n", datum>>28);
                        if ((datum>>28) == 2) {
                                print("io page fault: address %llx\n", readq(iommu->event_log + head + 8));
                                print("io page fault: device id %hx\n", readw(iommu->event_log + head + 0));
                                print("io page fault: %s%s%s%s%s%s%s%s%s\n",
                                        datum&(1<<24)?"TransationReq ":"TransaCtionReq ",
                                        datum&(1<<23)?"Non-zeroReserved ":"InvalidLevel ",
                                        datum&(1<<22)?"NoPerm ":"YesPerm ",
                                        datum&(1<<21)?"Write ":"Read ",
                                        datum&(1<<20)?"Present":"NonPresent ",
                                        datum&(1<<19)?"InterruptReq ":"MemoryReq ",
                                        datum&(1<<18)?"User ":"Supervisor ",
                                        datum&(1<<17)?"NX ":"NoPASIDNX ",
                                        datum&(1<<16)?"GVA ":"GPA ");
                                if (datum&(1<<16))
                                        print("io page fault: pasid %hu\n", (u16)datum);
                        }
                        head += 16;
                        head %= iommu->event_log_size;
                        amd_iommu_mmio_writeq(iommu, AMD_IOMMU_MMIO_EVENT_LOG_HEAD, head);
                        tail = amd_iommu_mmio_readq(iommu, AMD_IOMMU_MMIO_EVENT_LOG_TAIL);
                }
        }
}


static void
amd_iommu_irq_handle_gvapic_log(struct amd_iommu *iommu, u64 status)
{
        if (!iommu->features.gvapic_supported) {
                return;
        }

        if (status & AMD_IOMMU_STATUS_GAINT) {
                amd_iommu_mmio_writeq(iommu, AMD_IOMMU_MMIO_STATUS, AMD_IOMMU_STATUS_GAINT);
                print("amd_iommu: Guest virtual APIC log interrupt\n");
        }

        if (status & AMD_IOMMU_STATUS_GALOVERFLOW) {
                // todo
        }
}


static void
amd_iommu_irq_handle(void *ptr)
{
        struct amd_iommu *iommu = ptr;
        u64 status = amd_iommu_mmio_readq(iommu, AMD_IOMMU_MMIO_STATUS);

        amd_iommu_irq_handle_completion_wait(iommu, status);
        amd_iommu_irq_handle_event_log(iommu, status);
        amd_iommu_irq_handle_gvapic_log(iommu, status);
}


struct amd_iommu *
amd_iommu_alloc(void)
{
        struct amd_iommu *iommu = malloc(sizeof(struct amd_iommu), OBJECT_ALLOC_ZERO);
        if (!iommu) {
                print("amd_iommu: could not allocate amd_iommu structure\n");
                return nullptr;
        }

        spinlock_init(&iommu->command_buffer_lock);
        spinlock_init(&iommu->command_buffer_wait_requests_lock);
        dlist_init(&iommu->command_buffer_wait_requests);
        dlist_init(&iommu->amd_iommu_pci_device_fw_info);
        dlist_init(&iommu->amd_iommu_acpi_device_fw_info);
        dlist_init(&iommu->amd_iommu_special_device_fw_info);

        return iommu;
}


static void
amd_iommu_insert(struct amd_iommu *iommu)
{
        dlist_add_tail(&amd_iommu_list, &iommu->entry);
}


static void
amd_iommu_free_device_info(struct amd_iommu *iommu)
{
        for_each_dlist_entry(&iommu->amd_iommu_pci_device_fw_info, info_) {
                free(dlist_entry(info_, struct amd_iommu_pci_device_fw_info, node));
        }

        for_each_dlist_entry(&iommu->amd_iommu_acpi_device_fw_info, info_) {
                free(dlist_entry(info_, struct amd_iommu_acpi_device_fw_info, node));
        }

        for_each_dlist_entry(&iommu->amd_iommu_special_device_fw_info, info_) {
                free(dlist_entry(info_, struct amd_iommu_special_device_fw_info, node));
        }
}


static int
amd_iommu_mmio_map(struct amd_iommu *iommu)
{
        /* TODO: use i/o memory allocator once its done */
        size_t size = iommu->features.performance_counters_supported ?
                        512 * 1024 : 16 * 1024;
        int err;

        iommu->mmio = phys_map(iommu->mmio_base_address);

        err = kernel_address_space_map_io(
                (vaddr_t) HHDM_BASE + iommu->mmio_base_address,
                (vaddr_t) HHDM_BASE + iommu->mmio_base_address + size,
                (paddr_t) iommu->mmio_base_address,
                (paddr_t) iommu->mmio_base_address,
                AS_REGION_READ | AS_REGION_WRITE | AS_REGION_UC
        );

        if (err) {
                print("amd_iommu: could not map IOMMU %x %#lx-%#lx\n",
                      iommu->pci_address, iommu->mmio_base_address,
                      iommu->mmio_base_address + size);
                return err;
        }

        return 0;
}


static void
amd_iommu_mmio_unmap(struct amd_iommu *iommu)
{
        /* TODO: use i/o memory allocator (unallocator, hah) */
        size_t size = iommu->features.performance_counters_supported ?
                        512 * 1024 : 16 * 1024;
        kernel_address_space_unmap((vaddr_t) iommu->mmio, (vaddr_t) iommu->mmio + size);
}


static int
amd_iommu_tables_alloc(struct amd_iommu *iommu)
{
        iommu->event_log_head = 0;
        iommu->event_log_size = 512 * 1024;
        iommu->event_log_base_address = pages_alloc_phys(7, PAGES_ALLOC_KERNEL_ZERO);
        if (!iommu->event_log_base_address) {
                print("amd_iommu: could not allocate 512 KiB event log\n");
                return -ERROR_OUT_OF_MEMORY;
        }
        iommu->event_log = phys_map(iommu->event_log_base_address);

        iommu->command_buffer_size = 512 * 1024;
        iommu->command_buffer_base_address = pages_alloc_phys(7, PAGES_ALLOC_KERNEL_ZERO);
        if (!iommu->command_buffer_base_address) {
                print("amd_iommu: could not allocate 512 KiB command buffer\n");
                pages_free_phys(iommu->event_log_base_address);
                return -ERROR_OUT_OF_MEMORY;
        }
        iommu->command_buffer = phys_map(iommu->command_buffer_base_address);

        iommu->device_table_base_address = pages_alloc_phys(9, PAGES_ALLOC_KERNEL_ZERO);
        if (!iommu->device_table_base_address) {
                print("amd_iommu: could not allocate 2 MiB device table\n");
                pages_free_phys(iommu->event_log_base_address);
                pages_free_phys(iommu->command_buffer_base_address);
                return -ERROR_OUT_OF_MEMORY;
        }
        iommu->device_table = phys_map(iommu->device_table_base_address);

        amd_iommu_mmio_writeq(iommu, AMD_IOMMU_MMIO_DEVTAB_BASE_ADDR,
                iommu->device_table_base_address | 0x1ff);

        amd_iommu_mmio_writeq(iommu, AMD_IOMMU_MMIO_COMMAND_BASE_ADDR,
                (0x0fULL << 56) | iommu->command_buffer_base_address);
        amd_iommu_mmio_writeq(iommu, AMD_IOMMU_MMIO_COMMAND_HEAD, 0);
        amd_iommu_mmio_writeq(iommu, AMD_IOMMU_MMIO_COMMAND_TAIL, 0);

        amd_iommu_mmio_writeq(iommu, AMD_IOMMU_MMIO_EVENT_LOG_BASE_ADDR,
                (0x0fULL << 56) | iommu->event_log_base_address);
        amd_iommu_mmio_writeq(iommu, AMD_IOMMU_MMIO_EVENT_LOG_HEAD, 0);
        amd_iommu_mmio_writeq(iommu, AMD_IOMMU_MMIO_EVENT_LOG_TAIL, 0);

        amd_iommu_updateq_four(iommu, AMD_IOMMU_MMIO_CONTROL_REG,
                AMD_IOMMU_CONTROL_EVENTLOGEN, 1,
                AMD_IOMMU_CONTROL_EVENTINTEN, 1,
                AMD_IOMMU_CONTROL_COMWAITINTEN, 1,
                AMD_IOMMU_CONTROL_CMDBUFEN, 1
        );

        return 0;
}


static void
amd_iommu_tables_free(struct amd_iommu *iommu)
{
        pages_free_phys(iommu->device_table_base_address);
        pages_free_phys(iommu->command_buffer_base_address);
        pages_free_phys(iommu->event_log_base_address);
}


static void
amd_iommu_hypertransport_control_setup(struct amd_iommu *iommu)
{
        if (iommu->recommended_settings.ht_tun_en) {
                amd_iommu_updateq_one(iommu, AMD_IOMMU_MMIO_CONTROL_REG,
                                      AMD_IOMMU_CONTROL_HTTUNEN, 1);
        }

        if (iommu->recommended_settings.ht_pass_pw) {
                amd_iommu_updateq_one(iommu, AMD_IOMMU_MMIO_CONTROL_REG,
                                      AMD_IOMMU_CONTROL_PASSPW, 1);
        }

        if (iommu->recommended_settings.ht_res_pass_pw) {
                amd_iommu_updateq_one(iommu, AMD_IOMMU_MMIO_CONTROL_REG,
                                      AMD_IOMMU_CONTROL_RESPASSPW, 1);
        }

        if (iommu->recommended_settings.ht_coherent) {
                amd_iommu_updateq_one(iommu, AMD_IOMMU_MMIO_CONTROL_REG,
                                      AMD_IOMMU_CONTROL_COHERENT, 1);
        }

        if (iommu->recommended_settings.ht_isoc) {
                amd_iommu_updateq_one(iommu, AMD_IOMMU_MMIO_CONTROL_REG,
                                      AMD_IOMMU_CONTROL_ISOC, 1);
        }
}



static void
amd_iommu_guest_translation_setup(struct amd_iommu *iommu)
{
        if (iommu->features.gt_supported) {
                amd_iommu_updateq_one(iommu, AMD_IOMMU_MMIO_CONTROL_REG,
                                      AMD_IOMMU_CONTROL_GTEN, 1);
        }
}


static int
amd_iommu_guest_vapic_setup(struct amd_iommu *iommu)
{
        if (iommu->features.gvapic_supported) {
                iommu->gvapic_log_size = 64 * 1024;
                iommu->gvapic_log_base_address = pages_alloc_phys(4, PAGES_ALLOC_KERNEL_ZERO);
                if (!iommu->gvapic_log_base_address) {
                        print("amd_iommu: could not allocate 64 KiB Guest Virtual APIC Log\n");
                        return -ERROR_OUT_OF_MEMORY;
                }
                iommu->gvapic_log = phys_map(iommu->gvapic_log_base_address);

                amd_iommu_updateq_four(iommu, AMD_IOMMU_MMIO_CONTROL_REG,
                        AMD_IOMMU_CONTROL_GAEN, 1,
                        AMD_IOMMU_CONTROL_GAMEN, 1,
                        AMD_IOMMU_CONTROL_GALOGEN, 1,
                        AMD_IOMMU_CONTROL_GAINTEN, 1);

                if (iommu->features.gappi_supported) {
                        amd_iommu_updateq_one(iommu, AMD_IOMMU_MMIO_CONTROL_REG,
                                AMD_IOMMU_CONTROL_GAPPIEN, 1);
                }

                amd_iommu_mmio_writeq(iommu, AMD_IOMMU_MMIO_GUEST_VAPIC_LOG_TAIL, 0);
                amd_iommu_mmio_writeq(iommu, AMD_IOMMU_MMIO_GUEST_VAPIC_LOG_HEAD, 0);
                amd_iommu_mmio_writeq(iommu, AMD_IOMMU_MMIO_GUEST_VAPIC_LOG_BASE_ADDR,
                                (0x0cULL << 56) | iommu->gvapic_log_base_address);
        }

        return 0;
}


void
amd_iommu_setup(struct amd_iommu *iommu)
{
        int err;

        amd_iommu_features_print(iommu);
        err = amd_iommu_mmio_map(iommu);
        if (err) {
                goto fail_mmio_map;
        }

        /* Disable IOMMU command processing, event log, upstream translations */
        amd_iommu_setq_one(iommu, AMD_IOMMU_MMIO_CONTROL_REG, AMD_IOMMU_CONTROL_IOMMUEN, 0);

        /* Clear status */
        amd_iommu_mmio_writeq(iommu, AMD_IOMMU_MMIO_STATUS, ~0ULL);

        amd_iommu_hypertransport_control_setup(iommu);

        err = amd_iommu_tables_alloc(iommu);
        if (err) {
                goto fail_tables_alloc;
        }

        amd_iommu_guest_translation_setup(iommu);
        err = amd_iommu_guest_vapic_setup(iommu);
        if (err) {
                goto fail_gvapic_setup;
        }

        /* Enable IOMMU */
        amd_iommu_updateq_one(iommu, AMD_IOMMU_MMIO_CONTROL_REG, AMD_IOMMU_CONTROL_IOMMUEN, 1);

        iommu->iommu.name = "AMD IOMMU";
        iommu->iommu.ops = &amd_iommu_ops;
        iommu->iommu.private_data = iommu;

        amd_iommu_insert(iommu);
        iommu_register(&iommu->iommu);

        return;

fail_gvapic_setup:
        amd_iommu_tables_free(iommu);
fail_tables_alloc:
        amd_iommu_mmio_unmap(iommu);
fail_mmio_map:
        amd_iommu_free_device_info(iommu);
        free(iommu);
        return;
}


struct amd_iommu *
amd_iommu_find(unsigned int pci_address)
{
        struct amd_iommu *iommu;
        for_each_dlist_entry(&amd_iommu_list, iommu_) {
                iommu = dlist_entry(iommu_, struct amd_iommu, entry);
                if (iommu->pci_address == pci_address) {
                        return iommu;
                }
        }
        return nullptr;
}


int
amd_iommu_init(void)
{
        int ret;

        dlist_init(&amd_iommu_list);

        ret = amd_iommu_discover();
        if (ret < 0) {
                return ret;
        }

        return 0;
}


static void
amd_iommu_msi_setup(struct amd_iommu *iommu)
{
        struct pci_device *pci_device;
        unsigned int vecs;

        pci_device = iommu->pci_device;

        /* Some IOMMUs advertise more MSIs than they actually use. */
        vecs = iommu->msi_event_log;
        if (iommu->features.gvapic_supported) {
                vecs = max(vecs, iommu->msi_gvapic_log);
        }

        vecs += 1;

        if (pci_msi_vectors_request(pci_device, vecs) < 0) {
                panic("amd_iommu: could not request %u MSIs\n", vecs);
        }

        if ((iommu->msi_irq_base = pci_msi_irqs_register(pci_device, vecs)) < 0) {
                panic("amd_iommu: could not register %u MSIs\n", vecs);
        }

        if (irq_register("IOMMU", iommu->msi_irq_base + iommu->msi_event_log,
                         amd_iommu_irq_handle, iommu, IRQ_TRIGGER_EDGE, nullptr) < 0) {
                panic("amd_iommu: could not register handler for event log MSI\n");
        }

        if (irq_enable(iommu->msi_irq_base + iommu->msi_event_log) < 0) {
                panic("amd_iommu: could not enable event log MSI\n");
        }

        if (iommu->msi_event_log != iommu->msi_gvapic_log) {
                if (irq_register("IOMMU", iommu->msi_irq_base + iommu->msi_gvapic_log,
                                 amd_iommu_irq_handle, iommu, IRQ_TRIGGER_EDGE, nullptr) < 0) {
                        panic("amd_iommu: could not register handler for guest virtual APIC MSI\n");
                }

                if (irq_enable(iommu->msi_irq_base + iommu->msi_gvapic_log) < 0) {
                        panic("amd_iommu: could not enable guest virtual APIC MSI\n");
                }
        }
}


static void
amd_iommu_msix_setup(struct amd_iommu *iommu)
{
        (void) iommu;
        print("todo: MSI-X setup\n");
}


static void
amd_iommu_interrupts_setup(struct amd_iommu *iommu)
{
        if (iommu->pci_device->msi_supported) {
                amd_iommu_msi_setup(iommu);
        } else if (iommu->pci_device->msix_supported) {
                amd_iommu_msix_setup(iommu);
        } else {
                panic("amd_iommu: IOMMU SBDF %x does not support MSI/MSIX???\n",
                      iommu->pci_address);
        }
}


void
amd_iommu_pci_post_init(void)
{
        struct amd_iommu *iommu;

        /*
         * We now have the entire PCI hierarchy initialized.
         * We can initialize the IRQ handler for the IOMMUs, and we can start
         * working with devices.
         */
        bus_lock(&pci_bus);

        for_each_dlist_entry(&amd_iommu_list, iommu_) {
                iommu = dlist_entry(iommu_, struct amd_iommu, entry);
                iommu->pci_device = pci_device_find_by_addr(iommu->pci_address);
                if (!iommu->pci_device) {
                        print("amd_iommu: PCI device structure not found for SBDF %x!\n",
                              iommu->pci_address);
                        continue;
                }

                amd_iommu_interrupts_setup(iommu);
                amd_iommu_invalidate_all(iommu);

                iommu->iommu.initialized = true;
        }

        bus_unlock(&pci_bus);
}


/* Address must contain seg = 0 */
static struct amd_iommu_pci_device_fw_info *
amd_iommu_pci_device_fw_info_find(struct amd_iommu *iommu, struct amd_iommu_pci_device_fw_info *prev, u32 address, bool alias)
{
        struct amd_iommu_pci_device_fw_info *ret;
        struct dlist_node *node;

        if (prev) {
                node = prev->node.next;
        } else {
                node = iommu->amd_iommu_pci_device_fw_info.next;
        }

        while (node != &iommu->amd_iommu_pci_device_fw_info) {
                ret = dlist_entry(node, struct amd_iommu_pci_device_fw_info, node);

                if ((alias && ret->alias && ret->alias_start <= address && address <= ret->alias_end)
                    || (ret->addr_start <= address && address <= ret->addr_end)) {
                        return ret;
                }

                node = ret->node.next;
        }

        return nullptr;
}


static int
amd_iommu_device_check_pci(struct iommu *iommu, struct device *device)
{
        struct amd_iommu *amd_iommu = iommu_to_amd_iommu(iommu);
        struct pci_device *pci_device = device->bus_data;

        if (pci_sbdf_seg(pci_device->address) != pci_sbdf_seg(amd_iommu->pci_address)) {
                return -ERROR_INVALID_VALUE;
        }

        if (amd_iommu_pci_device_fw_info_find(amd_iommu, nullptr,
                pci_sbdf(0, pci_sbdf_bus(pci_device->address),
                pci_sbdf_dev(pci_device->address),
                pci_sbdf_fn(pci_device->address)),
                false)
        ) {
                return 0;
        } else {
                return -ERROR_INVALID_VALUE;
        }
}


static int
amd_iommu_device_check(struct iommu *iommu, struct device *device)
{
        if (device_is_pci(device)) {
                return amd_iommu_device_check_pci(iommu, device);
        } else {
                print("amd_iommu: unsupported checking %s-bus device\n", device->bus->name);
                return -ERROR_INVALID_VALUE;
        }
}


static inline unsigned int
pci_device_to_dte_idx(struct pci_device *device)
{
        return (pci_sbdf_bus(device->address) << 8)
                | (pci_sbdf_dev(device->address) << 3)
                | (pci_sbdf_fn(device->address));
}


static void
amd_iommu_device_setup_apply_settings(struct amd_iommu *iommu, struct device *device, u8 setting)
{
        if (setting & AMD_IOMMU_DEVICE_SETTING_INITPASS) {
                amd_iommu_dte_update_one(device, AMD_IOMMU_DTE_INIT_PASS, 1);
        }

        if (setting & AMD_IOMMU_DEVICE_SETTING_EXTINTPASS) {
                amd_iommu_dte_update_one(device, AMD_IOMMU_DTE_EXT_INT_PASS, 1);
        }

        if (setting & AMD_IOMMU_DEVICE_SETTING_NMIPASS) {
                amd_iommu_dte_update_one(device, AMD_IOMMU_DTE_NMI_PASS, 1);
        }

        if ((setting & AMD_IOMMU_DEVICE_SETTING_ATCPERMIT) && iommu->features.ats_supported) {
                amd_iommu_dte_update_one(device, AMD_IOMMU_DTE_I, 1);
        }

        if (setting & AMD_IOMMU_DEVICE_SETTING_LINT0_PASS) {
                amd_iommu_dte_update_one(device, AMD_IOMMU_DTE_LINT0_PASS, 1);
        }

        if (setting & AMD_IOMMU_DEVICE_SETTING_LINT1_PASS) {
                amd_iommu_dte_update_one(device, AMD_IOMMU_DTE_LINT1_PASS, 1);
        }

        if (setting) {
                amd_iommu_dte_commit(device);
                amd_iommu_command_wait(iommu);
        }
}


static struct amd_iommu_device_data *
amd_iommu_device_data_alloc(void)
{
        return malloc(sizeof(struct amd_iommu_device_data), OBJECT_ALLOC_ZERO);
}


static int
amd_iommu_device_setup_pci(struct device *device)
{
        struct iommu_group *iommu_group = device_iommu_group_get(device);
        struct iommu *iommu = iommu_group->iommu;
        struct amd_iommu *amd_iommu = iommu_to_amd_iommu(iommu);
        struct pci_device *pci_device = device->bus_data;
        struct amd_iommu_pci_device_fw_info *fw_info;
        struct amd_iommu_device_data *iommu_data;
        struct amd_iommu_command_invalidate_iotlb_pages inval_iotlb_pages;

        if (amd_iommu->pci_info_all_info_present) {
                fw_info = &amd_iommu->pci_info_all_info;
        } else {
                fw_info = amd_iommu_pci_device_fw_info_find(amd_iommu, nullptr,
                        pci_sbdf(0,
                                pci_sbdf_bus(pci_device->address),
                                pci_sbdf_dev(pci_device->address),
                                pci_sbdf_fn(pci_device->address)), false);
        }

        if (!fw_info) {
                panic("amd_iommu: fw info gone for PCI SBDF %x\n", pci_device->address);
        }

        iommu_data = amd_iommu_device_data_alloc();
        if (!iommu_data) {
                print("amd_iommu: could not allocate data for PCI SBDF %x\n",
                      pci_device->address);
                return -ERROR_OUT_OF_MEMORY;
        }

        device->iommu_private_data = iommu_data;
        iommu_data->dte_idx = pci_device_to_dte_idx(pci_device);

        if (fw_info->alias) {
                amd_iommu_device_setup_apply_settings(amd_iommu, device, fw_info->setting);
        }

        if (pci_device->ats_supported && amd_iommu->features.ats_supported) {
                iommu_data->has_iotlb = true;
                iommu_data->inval_iotlb_queue_depth = pci_device->ats_queue_depth;
                pci_ats_enable(pci_device);
                amd_iommu_dte_update_one(device, AMD_IOMMU_DTE_I, 1);
                amd_iommu_dte_commit(device);
        }

        if (pci_device->pasid_enabled && amd_iommu->features.gt_supported) {
                pci_pasid_enable(pci_device);
        }

        if (iommu_data->has_iotlb) {
                amd_iommu_command_invalidate_iotlb_pages(&inval_iotlb_pages,
                        0, 0x8000000000000000ULL,
                        iommu_data->dte_idx, iommu_data->inval_iotlb_queue_depth,
                        false, 0);
                amd_iommu_command_send(amd_iommu, &inval_iotlb_pages);
                amd_iommu_command_wait(amd_iommu);
        }

        return 0;
}


static int
amd_iommu_device_setup(struct device *device)
{
        if (device_is_pci(device)) {
                return amd_iommu_device_setup_pci(device);
        } else {
                print("amd_iommu: unsupported setting up %s-bus device\n", device->bus->name);
                return -ERROR_INVALID_VALUE;
        }
}


static int
amd_iommu_group_setup(struct iommu_group *iommu_group)
{
        (void) iommu_group;
        return 0;
}


static bool
valid_range(unsigned int levels, unsigned long long addr, size_t size)
{
        /* overflow check */
        if (addr + size < addr) {
                return false;
        }

        if (levels >= 6) {
                return true;
        }

        if ((addr + size - 1) >> (levels * 9 + 12)) {
                return false;
        }

        return true;
}


static const unsigned int level_shifts[] = {
        [1] = 12,
        [2] = 12 + 9 * 1,
        [3] = 12 + 9 * 2,
        [4] = 12 + 9 * 3,
        [5] = 12 + 9 * 4,
        [6] = 12 + 9 * 5
};


static int
amd_iommu_map_gpa_spa(void *page_table, unsigned int levels,
                      unsigned long long dpstart, paddr_t pstart,
                      bool read, bool write, bool huge)
{
        u64 ent, *pt, perms = 0, full_perms = AMD_IOMMU_PT_IR | AMD_IOMMU_PT_IW;
        unsigned int idx, level, next_level;

        if ((dpstart % PAGE_SIZE)                || (pstart % PAGE_SIZE)             ||
            (huge && ((dpstart % HUGE_PAGE_SIZE) || (pstart % HUGE_PAGE_SIZE)))      ||
             !valid_range(levels, dpstart, huge ? HUGE_PAGE_SIZE : PAGE_SIZE)) {
                return -ERROR_INVALID_VALUE;
        }

        pt = page_table;
        level = levels;

        if (read) {
                perms |= AMD_IOMMU_PT_IR;
        }
        if (write) {
                perms |= AMD_IOMMU_PT_IW;
        }

        /* TODO: unmap on failure. Although, will be painful, because we also
         * have to invalidate our iotlb and possibly remote ones too, and if we
         * fail because of no free pages left, we will be in bigger trouble... */
        for (;;) {
                idx = (dpstart >> level_shifts[level]) & 0x1ff;
                ent = volatile_read(pt[idx]);
                next_level = (ent >> AMD_IOMMU_PT_NEXT_LEVEL_SHIFT)
                             & AMD_IOMMU_PT_NEXT_LEVEL_MASK;

                if ((ent & AMD_IOMMU_PT_P) && (next_level == 0 || next_level == 7)) {
                        return -ERROR_INVALID_VALUE;
                }

                if (level == 1 || (level == 3 && huge)) {
                        volatile_write(pt[idx], pstart | perms | AMD_IOMMU_PT_P |
                                                (0 << AMD_IOMMU_PT_NEXT_LEVEL_SHIFT));
                        return 0;
                }

                next_level = level - 1;

                if (!(ent & AMD_IOMMU_PT_P)) {
                        ent = pages_alloc_phys(0, PAGES_ALLOC_KERNEL_ZERO);
                        if (!ent) {
                                return -ERROR_OUT_OF_MEMORY;
                        }
                        volatile_write(pt[idx], ent | AMD_IOMMU_PT_P | full_perms |
                                        (next_level << AMD_IOMMU_PT_NEXT_LEVEL_SHIFT));
                }

                level = next_level;
                pt = phys_map(ent & AMD_IOMMU_PT_ADDR_MASK);
        }

        return 0;
}


/* Copied from kernel/arch/x86/mm.c */
static inline unsigned long long
min_align_up(unsigned long long dpstart, unsigned long long dpend, unsigned long long shift)
{
        vaddr_t ret;
        size_t size = 1ULL << shift;

        /* Handle overflow */
        if (align_up(dpstart + 1, size) < dpstart) {
                ret = dpend;
        } else {
                ret = min(align_up(dpstart + 1, size), dpend);
        }

        return ret;
}


static void
unmap_gpa_spa(u64 *pt, unsigned int level, unsigned long long dpstart,
              unsigned long long dpend, bool *multilevel_flush,
              struct dlist_node *pages_to_free)
{
        unsigned int idx, ent_next_level;
        unsigned long long addr, next_addr;
        u64 ent, *under_pt;
        struct page *page_pt;

        addr = dpstart;

        while (addr < dpend) {
                idx = (addr >> level_shifts[level]) & 0x1ff;
                next_addr = min_align_up(addr, dpend, level_shifts[level]);

                ent = volatile_read(pt[idx]);
                if (!(ent & AMD_IOMMU_PT_P)) {
                        addr = next_addr;
                        continue;
                }

                ent_next_level = (ent >> AMD_IOMMU_PT_NEXT_LEVEL_SHIFT)
                                 & AMD_IOMMU_PT_NEXT_LEVEL_MASK;

                /* If at last level or mapping a huge page, remove */
                if (level == 1
                    || (level == 3 && (ent_next_level == 0 || ent_next_level == 7)
                        && addr % HUGE_PAGE_SIZE == 0)
                ) {
                        volatile_write(pt[idx], 0);
                } else {
                        under_pt = phys_map(ent & AMD_IOMMU_PT_ADDR_MASK);
                        unmap_gpa_spa(under_pt, level - 1, addr, next_addr, multilevel_flush,
                                      pages_to_free);;
                        /* If we have recursed the full range, we can free the page table */
                        if ((addr % (1ULL << level_shifts[level])) == 0
                            && (next_addr % (1ULL << level_shifts[level])) == 0) {
                                volatile_write(pt[idx], 0);
                                page_pt = virt_to_page(under_pt);
                                dlist_add_tail(pages_to_free,
                                        &page_pt->free_page_directory_node);
                                *multilevel_flush = true;
                        }
                }

                addr = next_addr;
        }
}


static void
invalidate_pages(struct iommu_dma_domain *dma_domain, unsigned long long dpstart,
                 size_t size, bool invalidate_directories, bool nested, u32 pasid)
{
        struct amd_iommu *amd_iommu = iommu_to_amd_iommu(dma_domain->iommu);
        struct amd_iommu_dma_domain_data *dma_domain_data = iommu_dma_domain_to_amd(dma_domain);
        struct amd_iommu_command_invalidate_iommu_pages inval_iommu_pages;
        struct amd_iommu_command_invalidate_iotlb_pages inval_iotlb_pages;
        struct iommu_group *group;
        struct device *device;
        struct amd_iommu_device_data *iommu_data;

        /* To make things simple, but not too dumb, be generous with the range
         * to flush, by aligning it to a near power of 2. */
        if ((dpstart && (clzl(dpstart) < (63 - 51))) || clzl(size) < (63 - 51)) {
                /* Flush full address space. */
                size = 0x7ffffffffffffULL + 1;
                dpstart = 0;
        } else {
                size = 1ULL << (63 - clzl(size) + 1);
                dpstart = align_down(dpstart, size);
        }

        amd_iommu_command_invalidate_iommu_pages(&inval_iommu_pages, dpstart,
                                                 size, dma_domain_data->domain_id,
                                                 invalidate_directories,
                                                 nested, pasid);
        amd_iommu_command_send(amd_iommu, &inval_iommu_pages);

        /* Invalidate remote IOTLB */
        for_each_dlist_entry(&dma_domain->iommu_groups, group_) {
                group = dlist_entry(group_, struct iommu_group, dma_domain_node);
                for_each_dlist_entry(&group->devices, device_) {
                        device = dlist_entry(device_, struct device, iommu_group_node);
                        iommu_data = device_to_amd_iommu_data(device);
                        if (iommu_data->has_iotlb) {
                                amd_iommu_command_invalidate_iotlb_pages(
                                        &inval_iotlb_pages, dpstart, size,
                                        iommu_data->dte_idx, iommu_data->inval_iotlb_queue_depth,
                                        nested, pasid
                                );
                                amd_iommu_command_send(amd_iommu, &inval_iotlb_pages);
                        }
                }
        }

        amd_iommu_command_wait(amd_iommu);
}


static int
amd_iommu_unmap_gpa_spa(struct iommu_dma_domain *dma_domain,
                        void *page_table, unsigned int levels,
                        unsigned long long dpstart, size_t size)
{
        (void) dma_domain;
        (void) page_table;
        bool multilevel_flush;
        struct dlist_node pages_to_free;
        struct page *page_to_free;

        if ((dpstart % PAGE_SIZE) || (dpstart != 0 && size != UINT64_MAX && size % PAGE_SIZE) ||
            !valid_range(levels, dpstart, size)) {
                return -ERROR_INVALID_VALUE;
        }

        multilevel_flush = false;
        dlist_init(&pages_to_free);
        unmap_gpa_spa(page_table, levels, dpstart, dpstart + size, &multilevel_flush,
                      &pages_to_free);
        invalidate_pages(dma_domain, dpstart, size, multilevel_flush, false, 0);
        for_each_dlist_entry_safe(&pages_to_free, page_to_free_) {
                page_to_free = dlist_entry(page_to_free_, struct page, free_page_directory_node);
                dlist_del(&page_to_free->free_page_directory_node);
                pages_free(page_to_free);
        }

        return 0;
}


static bool
amd_iommu_dma_domain_supported(struct iommu *iommu,
                               enum IOMMUDMADomainType type, unsigned int flags)
{
        struct amd_iommu *amd_iommu = iommu_to_amd_iommu(iommu);

        switch (type) {
                case IOMMU_DMA_DOMAIN_PASSTHROUGH:
                        return true;
                case IOMMU_DMA_DOMAIN_TRANSLATED:
                        if (!amd_iommu->features.hat_supported) {
                                return false;
                        }
                        return true;
                case IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED:
                        if (!amd_iommu->features.hat_supported) {
                                return false;
                        }
                        if (!(amd_iommu->features.gt_supported)) {
                                return false;
                        }
                        if ((flags & IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED_NO_PASID_AS_PASID_0)
                            && !amd_iommu->features.gio_supported) {
                                return false;
                        }
                        return true;
                default:
                        return false;
        }
}


static void
dma_domain_passthrough_group_setup(struct iommu_group *group,
                                   unsigned int domain_id, bool restricted)
{
        struct device *device;
        struct amd_iommu *amd_iommu = iommu_to_amd_iommu(group->iommu);

        for_each_dlist_entry(&group->devices, device_) {
                device = dlist_entry(device_, struct device, iommu_group_node);

                amd_iommu_dte_update_six(device,
                        AMD_IOMMU_DTE_V, 1,
                        AMD_IOMMU_DTE_TV, 1,
                        AMD_IOMMU_DTE_PAGING_MODE, 0,
                        AMD_IOMMU_DTE_DOMAINID, domain_id,
                        AMD_IOMMU_DTE_IR, restricted ? 0 : 1,
                        AMD_IOMMU_DTE_IW, restricted ? 0 : 1
                );
                amd_iommu_dte_commit(device);
        }

        amd_iommu_command_wait(amd_iommu);
}


static int
amd_iommu_dma_domain_passthrough_group_add(struct iommu_dma_domain *dma_domain,
                                           struct iommu_group *group)
{
        struct amd_iommu_dma_domain_data *dma_domain_data;

        dma_domain_data = iommu_dma_domain_to_amd(dma_domain);

        dma_domain_passthrough_group_setup(group, dma_domain_data->domain_id,
                dma_domain->flags & IOMMU_DMA_DOMAIN_PASSTHROUGH_RESTRICTED);

        return 0;
}


static int
amd_iommu_dma_domain_group_del(struct iommu_dma_domain *dma_domain,
                               struct iommu_group *group)
{
        (void) dma_domain;
        struct device *device;
        struct amd_iommu_device_data *iommu_data;
        
        for_each_dlist_entry(&group->devices, device_) {
                device = dlist_entry(device_, struct device, iommu_group_node);
                iommu_data = device_to_amd_iommu_data(device);

                iommu_data->dte_cur.dte[0] = 0;
                amd_iommu_dte_update_eight(device,
                        AMD_IOMMU_DTE_GCR3_TRP_HI, 0,
                        AMD_IOMMU_DTE_GCR3_TRP_MID, 0,
                        AMD_IOMMU_DTE_GCR3_TRP, 0,
                        AMD_IOMMU_DTE_GLX, 0,
                        AMD_IOMMU_DTE_GUEST_PAGING_MODE, 0,
                        AMD_IOMMU_DTE_GV, 0,
                        AMD_IOMMU_DTE_GIOV, 0,
                        AMD_IOMMU_DTE_V, 1);
                amd_iommu_dte_commit(device);
        }

        return 0;
}


static int
amd_iommu_dma_domain_passthrough_restrict_unrestrict(struct iommu_dma_domain *dma_domain)
{
        struct iommu_group *group;
        struct amd_iommu_dma_domain_data *dma_domain_data;

        dma_domain_data = iommu_dma_domain_to_amd(dma_domain);

        for_each_dlist_entry(&dma_domain->iommu_groups, group_) {
                group = dlist_entry(group_, struct iommu_group, dma_domain_node);
                dma_domain_passthrough_group_setup(group, dma_domain_data->domain_id,
                        dma_domain->flags & IOMMU_DMA_DOMAIN_PASSTHROUGH_RESTRICTED);
        }

        return 0;
}


static struct iommu_dma_domain_ops amd_iommu_dma_domain_passthrough_ops = {
        .dma_domain_passthrough_group_add = amd_iommu_dma_domain_passthrough_group_add,
        .dma_domain_passthrough_group_del = amd_iommu_dma_domain_group_del,
        .dma_domain_passthrough_restrict = amd_iommu_dma_domain_passthrough_restrict_unrestrict,
        .dma_domain_passthrough_unrestrict = amd_iommu_dma_domain_passthrough_restrict_unrestrict
};


static int
amd_iommu_dma_domain_init_passthrough(struct iommu_dma_domain *dma_domain)
{
        dma_domain->ops = &amd_iommu_dma_domain_passthrough_ops;
        return 0;
}


static int
amd_iommu_dma_domain_destroy_passthrough(struct iommu_dma_domain *dma_domain)
{
        (void) dma_domain;
        return 0;
}


static int
amd_iommu_dma_domain_translated_group_add(struct iommu_dma_domain *dma_domain,
                                          struct iommu_group *group)
{
        struct device *device;
        struct amd_iommu *amd_iommu = iommu_to_amd_iommu(dma_domain->iommu);
        struct amd_iommu_dma_domain_data *dma_domain_data = iommu_dma_domain_to_amd(dma_domain);

        for_each_dlist_entry(&group->devices, device_) {
                device = dlist_entry(device_, struct device, iommu_group_node);
                
                amd_iommu_dte_update_seven(device,
                        AMD_IOMMU_DTE_IR, 1,
                        AMD_IOMMU_DTE_IW, 1,
                        AMD_IOMMU_DTE_TV, 1,
                        AMD_IOMMU_DTE_DOMAINID, dma_domain_data->domain_id,
                        AMD_IOMMU_DTE_PAGE_TABLE_ROOT_POINTER,
                                dma_domain_data->translated.page_table_root_pointer_address >> 12,
                        AMD_IOMMU_DTE_PAGING_MODE,
                                dma_domain_data->translated.page_table_levels,
                        AMD_IOMMU_DTE_V, 1);
                amd_iommu_dte_commit(device);
        }

        amd_iommu_command_wait(amd_iommu);

        return 0;
}


static int
amd_iommu_dma_domain_translated_map(struct iommu_dma_domain *dma_domain,
                                    unsigned long long dpstart, paddr_t pstart,
                                    bool read, bool write, bool huge)
{
        struct amd_iommu_dma_domain_data *dma_domain_data;

        dma_domain_data = iommu_dma_domain_to_amd(dma_domain);

        return amd_iommu_map_gpa_spa(dma_domain_data->translated.page_table_root_pointer,
                                     dma_domain_data->translated.page_table_levels,
                                     dpstart, pstart, read, write, huge);
}


static int
amd_iommu_dma_domain_translated_unmap(struct iommu_dma_domain *dma_domain,
                                      unsigned long long dpstart, size_t size)
{
        struct amd_iommu_dma_domain_data *dma_domain_data;

        dma_domain_data = iommu_dma_domain_to_amd(dma_domain);

        return amd_iommu_unmap_gpa_spa(dma_domain,
                                       dma_domain_data->translated.page_table_root_pointer,
                                       dma_domain_data->translated.page_table_levels,
                                       dpstart, size);
}


static struct iommu_dma_domain_ops amd_iommu_dma_domain_translated_ops = {
        .dma_domain_translated_group_add = amd_iommu_dma_domain_translated_group_add,
        .dma_domain_translated_group_del = amd_iommu_dma_domain_group_del,
        .dma_domain_translated_map = amd_iommu_dma_domain_translated_map,
        .dma_domain_translated_unmap = amd_iommu_dma_domain_translated_unmap
};


static int
amd_iommu_dma_domain_init_translated(struct iommu_dma_domain *dma_domain)
{
        struct amd_iommu_dma_domain_data *dma_domain_data;
        struct amd_iommu *amd_iommu;
        paddr_t page_table_root_pointer;

        dma_domain_data = iommu_dma_domain_to_amd(dma_domain);
        amd_iommu = iommu_to_amd_iommu(dma_domain->iommu);

        page_table_root_pointer = pages_alloc_phys(0, PAGES_ALLOC_KERNEL_ZERO);
        if (!page_table_root_pointer) {
                return -ERROR_OUT_OF_MEMORY;
        }

        dma_domain_data->translated.page_table_root_pointer_address = page_table_root_pointer;
        dma_domain_data->translated.page_table_root_pointer = phys_map(page_table_root_pointer);
        dma_domain_data->translated.page_table_levels = amd_iommu->features.host_address_levels_max;
        dma_domain->ops = &amd_iommu_dma_domain_translated_ops;

        return 0;
}


static int
amd_iommu_dma_domain_destroy_translated(struct iommu_dma_domain *dma_domain)
{
        struct amd_iommu_dma_domain_data *dma_domain_data = iommu_dma_domain_to_amd(dma_domain);

        amd_iommu_unmap_gpa_spa(dma_domain,
                                dma_domain_data->translated.page_table_root_pointer,
                                dma_domain_data->translated.page_table_levels,
                                0,
                                dma_domain_data->translated.page_table_levels == 6
                                        ? UINT64_MAX
                                        : 1ULL << level_shifts[dma_domain_data->translated.page_table_levels]);
        pages_free_phys(dma_domain_data->translated.page_table_root_pointer_address);

        return 0;
}


static void
dma_domain_double_translated_group_setup(struct iommu_dma_domain *dma_domain,
                                         struct iommu_group *group,
                                         bool no_pasid_as_0, bool passthrough,
                                         bool restricted)
{
        struct device *device;
        struct amd_iommu *amd_iommu;
        struct amd_iommu_dma_domain_data *dma_domain_data;
        paddr_t page_table_root_pointer, gcr3;

        amd_iommu = iommu_to_amd_iommu(dma_domain->iommu);
        dma_domain_data = iommu_dma_domain_to_amd(dma_domain);

        page_table_root_pointer = dma_domain_data->double_translated.page_table_root_pointer_address;
        gcr3 = dma_domain_data->double_translated.gcr3_address;

        for_each_dlist_entry(&group->devices, device_) {
                device = dlist_entry(device_, struct device, iommu_group_node);

                /* amd_iommu_dte_update_fourteen is excessive, imo. */
                amd_iommu_dte_update_eight(device,
                        AMD_IOMMU_DTE_GCR3_TRP_HI, gcr3 >> 31ULL,
                        AMD_IOMMU_DTE_GCR3_TRP_MID, gcr3 >> 15ULL,
                        AMD_IOMMU_DTE_GCR3_TRP, gcr3 >> 12ULL,
                        AMD_IOMMU_DTE_GIOV, no_pasid_as_0 ? 1 : 0,
                        AMD_IOMMU_DTE_GV, 1,
                        AMD_IOMMU_DTE_GLX, dma_domain_data->double_translated.pasid_levels - 1,
                        AMD_IOMMU_DTE_GUEST_PAGING_MODE, dma_domain_data->double_translated.guest_paging_levels - 4,
                        AMD_IOMMU_DTE_DOMAINID, dma_domain_data->domain_id
                );
                amd_iommu_dte_update_six(device,
                        AMD_IOMMU_DTE_IW, passthrough && restricted ? 0 : 1,
                        AMD_IOMMU_DTE_IR, passthrough && restricted ? 0 : 1,
                        AMD_IOMMU_DTE_PAGE_TABLE_ROOT_POINTER,
                                page_table_root_pointer >> 12,
                        AMD_IOMMU_DTE_PAGING_MODE,
                                passthrough ? 0 : dma_domain_data->double_translated.page_table_levels,
                        AMD_IOMMU_DTE_TV, 1,
                        AMD_IOMMU_DTE_V, 1);
                amd_iommu_dte_commit(device);
        }

        amd_iommu_command_wait(amd_iommu);
}


static int
amd_iommu_dma_domain_double_translated_group_add(struct iommu_dma_domain *dma_domain,
                                                 struct iommu_group *group)
{        
        dma_domain_double_translated_group_setup(dma_domain, group,
                dma_domain->flags & IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED_NO_PASID_AS_PASID_0,
                dma_domain->flags & IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED_PASSTHROUGH,
                dma_domain->flags & IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED_RESTRICTED);
        return 0;
}


static int
amd_iommu_dma_domain_double_translated_map(struct iommu_dma_domain *dma_domain,
                                           unsigned long long dpstart,
                                           paddr_t pstart,
                                           bool read, bool write, bool huge)
{
        struct amd_iommu_dma_domain_data *dma_domain_data;

        dma_domain_data = iommu_dma_domain_to_amd(dma_domain);

        return amd_iommu_map_gpa_spa(dma_domain_data->double_translated.page_table_root_pointer,
                                     dma_domain_data->double_translated.page_table_levels,
                                     dpstart, pstart, read, write, huge);
}


static int
amd_iommu_dma_domain_double_translated_unmap(struct iommu_dma_domain *dma_domain,
                                             unsigned long long dpstart,
                                             size_t size)
{
        struct amd_iommu_dma_domain_data *dma_domain_data;

        dma_domain_data = iommu_dma_domain_to_amd(dma_domain);

        return amd_iommu_unmap_gpa_spa(dma_domain,
                                       dma_domain_data->double_translated.page_table_root_pointer,
                                       dma_domain_data->double_translated.page_table_levels,
                                       dpstart, size);
}


static int
amd_iommu_dma_domain_double_translated_passthrough(struct iommu_dma_domain *dma_domain,
                                                   bool passthrough, bool restricted)
{
        struct iommu_group *group;

        for_each_dlist_entry(&dma_domain->iommu_groups, group_) {
                group = dlist_entry(group_, struct iommu_group, dma_domain_node);
                dma_domain_double_translated_group_setup(dma_domain, group,
                        dma_domain->flags & IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED_NO_PASID_AS_PASID_0,
                        passthrough, restricted);
        }

        return 0;
}


static int
amd_iommu_dma_domain_double_translated_page_directory_set(struct iommu_dma_domain *dma_domain,
                                                          unsigned int pasid, paddr_t page_directory)
{
        struct amd_iommu_dma_domain_data *dma_domain_data;
        u64 *gcr3_table;

        dma_domain_data = iommu_dma_domain_to_amd(dma_domain);

        gcr3_table = dma_domain_data->double_translated.gcr3;
        volatile_write(gcr3_table[pasid & 0x1ff], page_directory | AMD_IOMMU_GCR3_V);
        invalidate_pages(dma_domain, 0, UINT64_MAX, true, true, pasid);

        return 0;
}


static int
amd_iommu_dma_domain_double_translated_page_directory_remove(struct iommu_dma_domain *dma_domain,
                                                             unsigned int pasid)
{
        struct amd_iommu_dma_domain_data *dma_domain_data;
        u64 *gcr3_table;

        dma_domain_data = iommu_dma_domain_to_amd(dma_domain);

        gcr3_table = dma_domain_data->double_translated.gcr3;
        volatile_write(gcr3_table[pasid & 0x1ff], 0);
        invalidate_pages(dma_domain, 0, UINT64_MAX, true, true, pasid);

        return 0;
}


static int
amd_iommu_dma_domain_double_translated_flush(struct iommu_dma_domain *dma_domain,
                                             unsigned int pasid, unsigned long long dvstart,
                                             size_t size, bool invalidate_directories)
{
        invalidate_pages(dma_domain, dvstart, size, invalidate_directories,
                         true, pasid);

        return 0;
}


static struct iommu_dma_domain_ops amd_iommu_dma_domain_double_translated_ops = {
        .dma_domain_double_translated_group_add = amd_iommu_dma_domain_double_translated_group_add,
        .dma_domain_double_translated_group_del = amd_iommu_dma_domain_group_del,
        .dma_domain_double_translated_map = amd_iommu_dma_domain_double_translated_map,
        .dma_domain_double_translated_unmap = amd_iommu_dma_domain_double_translated_unmap,
        .dma_domain_double_translated_passthrough = amd_iommu_dma_domain_double_translated_passthrough,
        .dma_domain_double_translated_pasid_page_directory_set = amd_iommu_dma_domain_double_translated_page_directory_set,
        .dma_domain_double_translated_pasid_page_directory_remove = amd_iommu_dma_domain_double_translated_page_directory_remove,
        .dma_domain_double_translated_flush = amd_iommu_dma_domain_double_translated_flush
};


static int
amd_iommu_dma_domain_init_double_translated(struct iommu_dma_domain *dma_domain)
{
        struct amd_iommu *amd_iommu;
        struct amd_iommu_dma_domain_data *dma_domain_data;
        paddr_t gcr3, page_table_root_pointer;

        amd_iommu = iommu_to_amd_iommu(dma_domain->iommu);
        dma_domain_data = iommu_dma_domain_to_amd(dma_domain);

        dma_domain_data->double_translated.page_table_levels =
                amd_iommu->features.host_address_levels_max;
        dma_domain_data->double_translated.pasid_levels = 1; /* TODO: support more. */
        dma_domain_data->double_translated.guest_paging_levels = 4;

        gcr3 = pages_alloc_phys(0, PAGES_ALLOC_KERNEL_ZERO);
        if (!gcr3) {
                goto fail_alloc_gcr3;
        }

        page_table_root_pointer = pages_alloc_phys(0, PAGES_ALLOC_KERNEL_ZERO);
        if (!page_table_root_pointer) {
                goto fail_alloc_page_table_root_pointer;
        }

        dma_domain_data->double_translated.gcr3 = phys_map(gcr3);
        dma_domain_data->double_translated.gcr3_address = gcr3;

        dma_domain_data->double_translated.page_table_root_pointer =
                phys_map(page_table_root_pointer);
        dma_domain_data->double_translated.page_table_root_pointer_address =
                page_table_root_pointer;

        dma_domain->ops = &amd_iommu_dma_domain_double_translated_ops;
        
        return 0;

fail_alloc_page_table_root_pointer:
        pages_free_phys(gcr3);
fail_alloc_gcr3:
        return -ERROR_OUT_OF_MEMORY;
}


static int
amd_iommu_dma_domain_destroy_double_translated(struct iommu_dma_domain *dma_domain)
{
        struct amd_iommu_dma_domain_data *dma_domain_data;

        dma_domain_data = iommu_dma_domain_to_amd(dma_domain);

        amd_iommu_unmap_gpa_spa(dma_domain,
                                dma_domain_data->double_translated.page_table_root_pointer,
                                dma_domain_data->double_translated.page_table_levels,
                                0,
                                dma_domain_data->double_translated.page_table_levels == 6
                                        ? UINT64_MAX
                                        : 1ULL << level_shifts[dma_domain_data->double_translated.page_table_levels]);

        pages_free_map(dma_domain_data->double_translated.gcr3);
        pages_free_map(dma_domain_data->double_translated.page_table_root_pointer);

        return 0;
}


static int
amd_iommu_dma_domain_init(struct iommu_dma_domain *dma_domain)
{
        struct amd_iommu *amd_iommu;
        struct amd_iommu_dma_domain_data *dma_domain_data;
        int ret;

        amd_iommu = iommu_to_amd_iommu(dma_domain->iommu);
        dma_domain_data = malloc(sizeof(struct amd_iommu_dma_domain_data),
                                 OBJECT_ALLOC_ZERO);
        if (!dma_domain_data) {
                return -ERROR_OUT_OF_MEMORY;
        }

        dma_domain_data->domain_id = amd_iommu_domain_id_get(amd_iommu);
        dma_domain->iommu_private_data = dma_domain_data;

        switch (dma_domain->type) {
                case IOMMU_DMA_DOMAIN_PASSTHROUGH:
                        ret = amd_iommu_dma_domain_init_passthrough(dma_domain);
                        break;
                case IOMMU_DMA_DOMAIN_TRANSLATED:
                        ret = amd_iommu_dma_domain_init_translated(dma_domain);
                        break;
                case IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED:
                        ret = amd_iommu_dma_domain_init_double_translated(dma_domain);
                        break;
                default:
                        ret = -ERROR_INVALID_VALUE;
                        break;
        }

        if (ret) {
                free(dma_domain_data);
                dma_domain->iommu_private_data = nullptr;
        }

        return ret;
}


static int
amd_iommu_dma_domain_destroy(struct iommu_dma_domain *dma_domain)
{
        int ret;

        switch (dma_domain->type) {
                case IOMMU_DMA_DOMAIN_PASSTHROUGH:
                        ret = amd_iommu_dma_domain_destroy_passthrough(dma_domain);
                        break;
                case IOMMU_DMA_DOMAIN_TRANSLATED:
                        ret = amd_iommu_dma_domain_destroy_translated(dma_domain);
                        break;
                case IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED:
                        ret = amd_iommu_dma_domain_destroy_double_translated(dma_domain);
                        break;
                default:
                        ret = -ERROR_INVALID_VALUE;
        }

        if (!ret) {
                free(dma_domain->iommu_private_data);
        }

        return ret;
}


struct iommu_ops amd_iommu_ops = {
        .device_check = amd_iommu_device_check,
        .device_setup = amd_iommu_device_setup,
        .group_setup =  amd_iommu_group_setup,
        .dma_domain_supported = amd_iommu_dma_domain_supported,
        .dma_domain_init = amd_iommu_dma_domain_init,
        .dma_domain_destroy = amd_iommu_dma_domain_destroy
};

