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

static unsigned int amd_iommu_domain_id;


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
                data |= ((value & mask) << shift);
        }

        amd_iommu_mmio_writeq(iommu, offset, data);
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


static void
amd_iommu_irq_handle_event_log(struct amd_iommu *iommu, u64 status)
{
        if (status & AMD_IOMMU_STATUS_EVENTLOGINT) {
                amd_iommu_mmio_writeq(iommu, AMD_IOMMU_MMIO_STATUS, AMD_IOMMU_STATUS_EVENTLOGINT);
                print("amd_iommu: Event log interrupt\n");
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
        struct pci_capability *cap;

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
                    || (ret->addr_start <= address && ret->addr_end)) {
                        return ret;
                }

                node = ret->node.next;
        }

        return nullptr;
}


static int
amd_iommu_device_check_pci(struct iommu *iommu, struct device *device)
{
        struct amd_iommu *amd_iommu = iommu->private_data;
        struct pci_device *pci_device = device->bus_data;
        struct amd_iommu_pci_device_fw_info *pci_dev_info;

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


static int
amd_iommu_device_setup_pci(struct device *device)
{
        struct iommu_group *iommu_group = device_iommu_group_get(device);
        struct iommu *iommu = iommu_group->iommu;
        struct amd_iommu *amd_iommu = iommu->private_data;
        struct pci_device *pci_device = device->bus_data;
        bool settings_applies;

        if (amd_iommu->pci_info_all_info_present) {
                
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
        struct iommu *iommu = iommu_group->iommu;
        struct amd_iommu_group_data *amd_iommu_group = malloc(sizeof(struct amd_iommu_group_data),
                                                              OBJECT_ALLOC_ZERO);
        if (!amd_iommu_group) {
                return -ERROR_OUT_OF_MEMORY;
        }

        amd_iommu_group->domain_id = atomic_fetch_inc(&amd_iommu_domain_id, memory_order_relaxed);

        iommu_group->iommu_private_data = amd_iommu_group;

        return 0;
}


struct iommu_ops amd_iommu_ops = {
        .device_check = amd_iommu_device_check,
        .device_setup = amd_iommu_device_setup,
        .group_setup =  amd_iommu_group_setup,
};

