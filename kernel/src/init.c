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



#include <cpu.h>
#include <panic.h>
#include <irq.h>
#include <lib/print.h>

#include <acpi/acpi.h>
#include <mm/mm.h>
#include <task/percpu_tasks.h>
#include <task/sched.h>
#include <task/task.h>
#include <task/wait.h>

#include <limine.h>
#include <flanterm.h>
#include <flanterm_backends/fb.h>

#include <lib/semaphore.h>
#include <drivers/device.h>
#include <drivers/pci/pci.h>
#include <drivers/iommu/amd/amd_iommu.h>

#include <vm/vm.h>
#include <vm/vobject.h>
#include <vm/vcpu.h>

__section(".limine_requests")
static volatile u64 limine_base_revision[] = LIMINE_BASE_REVISION(4);


__section(".limine_requests")
static volatile struct limine_framebuffer_request limine_framebuffer_request = {
        .id = LIMINE_FRAMEBUFFER_REQUEST_ID,
        .revision = 0
};


__section(".limine_requests")
static volatile struct limine_memmap_request limine_memmap_request = {
        .id = LIMINE_MEMMAP_REQUEST_ID,
        .revision = 0
};


__section(".limine_requests")
static volatile struct limine_hhdm_request limine_hhdm_request = {
        .id = LIMINE_HHDM_REQUEST_ID,
        .revision = 0
};


__section(".limine_requests")
static volatile struct limine_rsdp_request limine_rsdp_request = {
        .id = LIMINE_RSDP_REQUEST_ID,
        .revision = 0
};


__section(".limine_requests")
static volatile struct limine_executable_address_request limine_executable_address_request = {
        .id = LIMINE_EXECUTABLE_ADDRESS_REQUEST_ID,
        .revision = 0
};


__section(".limine_requests_start")
static volatile u64 limine_requests_start_marker[] = LIMINE_REQUESTS_START_MARKER;


__section(".limine_requests_end")
static volatile u64 limine_requests_end_marker[] = LIMINE_REQUESTS_END_MARKER;


static struct task init_task = {};


struct cpu init_cpu = {
        .self = &init_cpu,
        .idle_task = {
                .address_space = &kernel_address_space,
                .numa_policy = {
                        .policy = NUMA_POLICY_DEFAULT,
                        .nodeset = 0xffffffffffffffff
                }
        },
        .current_task = &init_cpu.idle_task
};


struct flanterm_context *ft_ctx;


static void
flanterm_setup_early(void)
{
        struct limine_framebuffer *fb = limine_framebuffer_request.response->framebuffers[0];

        ft_ctx = flanterm_fb_init(
                nullptr, nullptr,       /* No allocator */
                fb->address, fb->width, fb->height, fb->pitch,
                fb->red_mask_size, fb->red_mask_shift,
                fb->green_mask_size, fb->green_mask_shift,
                fb->blue_mask_size, fb->blue_mask_shift,
                nullptr,                /* No canvas */
                nullptr, nullptr,       /* No custom colors */
                nullptr, nullptr, nullptr, nullptr,     /* No custom foreground/background */
                nullptr, 0, 0, 0, 0, 0, /* No custom font */
                0, 0                    /* No margin nor rotation */
        );
}


static void
swapper(void*)
{
        memory_hotplug_init();

        device_subsys_init();
        pci_early_init();

        iommu_init();
        acpi_init();
        amd_iommu_init();
        pci_init();

        amd_iommu_pci_post_init();
        iommu_devices_setup();

        // struct pci_device *nvme1 = pci_device_find_by_addr(pci_sbdf(0, 2, 0, 0));
        /////// struct pci_device *nvme1  = pci_device_find_by_addr(pci_sbdf(0, 1, 0, 0));
        // struct pci_device *nvme2 = pci_device_find_by_addr(pci_sbdf(0, 5, 0, 0));
        /////// if (!nvme1) panic("nvme1 not found");
        // if (!nvme2) panic("nvme2 not found");

        /////// struct iommu_dma_domain *domain = iommu_dma_domain_create(IOMMU_DMA_DOMAIN_PASSTHROUGH, IOMMU_DMA_DOMAIN_PASSTHROUGH_RESTRICTED, nvme1->device->iommu_group->iommu);
        /////// if (IS_ERR_PTR(domain)) panic("error dma domain create %d\n", PTR_ERR(domain));

        /////// int err;
        /////// if ((err = iommu_dma_domain_group_add(domain, nvme1->device->iommu_group)))
        ///////         panic("error add nvme1 %d\n", err);
        
        // if ((err = iommu_dma_domain_group_add(domain, nvme2->device->iommu_group)))
                // panic("error add nvme2 %d\n", err);

        /////// iommu_dma_domain_passthrough_restrict(domain);

        extern void nvme_init();
        nvme_init();

        // if (!vm_subsys_init()) {
        //         struct vm *vm = vm_create();
        //         struct vobject *v1, *v2, *vacc;
        //         struct vaccelerator_interface *vacc_if;
        //         struct vcpu_interface *vcpu_if;

        //         if (IS_ERR_PTR(vm)) 
        //         {
        //                 panic("vm create fail\n");
        //         }

        //         vacc = vobject_create("svm", vm, nullptr);
        //         if (IS_ERR_PTR(vacc)) {
        //                 panic("vacc create fail\n");
        //         }

        //         if (vobject_instantiate(vacc)) {
        //                 panic("vacc inst fail\n");
        //         }

        //         vacc_if = vobject_interface_get(vacc);
        //         v1 = (struct vobject*) vacc_if->vcpu_create(vm);
        //         if (IS_ERR_PTR(v1)) {
        //                 panic("v1 create fail\n");
        //         }

        //         if (vobject_instantiate(v1)) {
        //                 panic("v1 inst fail\n");
        //         }

        //         vcpu_if = vobject_interface_get(v1);

        //         vcpu_if->exec((struct vcpu *) v1);
        // }

        timer_sleep(500);

        /* Sleep indefinely... */
        wait_queue_wait(&current_task()->task_wait_queue, false);
}


static void
kernel_init(void)
{
        kernel_address_space_init(limine_executable_address_request.response->physical_base);
        acpi_tables_map();
        memmap_reclaim();
        nodes_init_memory_blocks();

        timers_init();
        pit_register();
        acpi_pm_timer_register();

        cpu_topology_init();

        arch_init();
        irq_init();

        tasks_init();
        percpu_tasks_init();

        sched_cpu_online();

        percpu_tasks_cpu_online();

        irq_cpu_init();

        arch_smp_init();

        task_create_kernel("swapper", swapper, nullptr, nullptr);

        sched_idle();
}


static void
kernel_init_early(void)
{
        void *stack;

        /* The arch early init will set up our CPU local structure */
        arch_early_init();

        cpu_features_detect();

        if (!limine_memmap_request.response) {
                panic("No memory map from Limine\n");
        }

        if (!limine_rsdp_request.response) {
                panic("No RSDP from Limine\n");
        }

        if (!limine_executable_address_request.response) {
                panic("No kernel executable address from Limine\n");
        }

        memmap_setup_limine(limine_memmap_request.response);
        memmap_print();
        huge_page_init();
        huge_page_memmap_carveout();
        memmap_print();

        acpi_rsdp_set(limine_rsdp_request.response->address);
        acpi_memory_setup_early();
        nodes_init_memory_blocks();

        acpi_cpu_setup_early();
        malloc_init();

        /*
         * At this point, we're still using the bootloader provided stack.
         * We want to reclaim the memory used by the bootloader, so we have
         * to allocate our own.
         */

        stack = pages_alloc_map(KERNEL_STACK_SIZE_ORDER, PAGES_ALLOC_KERNEL_ZERO);
        if (!stack) {
                panic("Could not allocate init kernel stack!\n");
        }

        arch_set_stack_and_jump(stack + KERNEL_STACK_SIZE, kernel_init);
}


void
kernel_entry(void)
{
        if (!LIMINE_BASE_REVISION_SUPPORTED(limine_base_revision)) {
                cpu_play_dead();
        }

        if (!limine_hhdm_request.response || limine_hhdm_request.response->offset != HHDM_BASE) {
                cpu_play_dead();
        }

        if (limine_framebuffer_request.response
            && limine_framebuffer_request.response->framebuffer_count >= 1) {
                flanterm_setup_early();
                extern bool flanterm;
                flanterm = true;
        }

        print("Booting Taratos\n");

        kernel_init_early();
}

