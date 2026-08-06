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
#include <drivers/pci/pci.h>
#include <task/work.h>
#include <lib/print.h>
#include <uacpi/namespace.h>
#include <uacpi/uacpi.h>
#include <panic.h>
#include "pci_internal.h"


/*
 * TODO:
 *
 * - Implement hotplug
 * - Implement PCIe hotunplug
 * - Investigate why unplugging a NVME controller causes QEMU to segfault (does
 *   not happen on Linux)
 */


static struct work_queue *pci_hotplug_work_queue;
static struct dlist_node pci_hotplug_requests;


struct pci_hotplug_request {
        enum PCIHotplugType type;

        bool os_initiated;

        /*
         * We cannot store here a @pci_device struct directly,
         * because there might be a request pending for a device
         * that is long gone.
         */
        union {
                uacpi_namespace_node *acpi_node;        /* For ACPI requests */
                u32 address;                            /* For PCI native requests */
        };
        
        /*
         * This is filled by the processing code.
         */
        struct pci_device *pci_device;

        struct work_queue_work work;
};


static int
pci_hotplug_request_begin_acpi_hotunplug(struct pci_hotplug_request *hotplug_request)
{
        struct pci_device *pci_device = hotplug_request->pci_device;
        int err = 0;

        if (!pci_device->hotplug_acpi_capable) {
                /* This flag is set only if _EJ0 is present on the device */
                print("pci: Cannot hotunplug device SBDF %x (Hot removal not supported)\n",
                      pci_device->address);
                return -1;
        }

        if (hotplug_request->os_initiated) {
                err = acpi_device_eject_in_progress(hotplug_request->acpi_node, true);
                if (err) {
                        print("pci: Failure communicating ejection in progress for SBDF %x\n",
                              pci_device->address);
                }
        }

        if (!err) {
                err = acpi_device_lock(hotplug_request->acpi_node, false);
        }

        return err;
}


static int
pci_hotplug_request_finish_acpi_hotunplug(struct pci_hotplug_request *hotplug_request)
{
        struct pci_device *pci_device = hotplug_request->pci_device;
        u16 vendor;
        int err;

        err = acpi_device_eject_method(pci_device->acpi_node, 0, true);
        if (err) {
                print("pci: Device with SBDF %x _EJ0(1) failure\n");
                return err;
        }

        /*
         * We have the ACPI node because we have looked for it via _ADR, so per the
         * specification, we have to query from the bus whether the device is truly
         * off.
         */
        vendor = pci_cfg_readw(pci_device, PCI_CFG_VENDOR);
        if (vendor != 0xffff) {
                print("pci: Device with SBDF %x not completely unplugged\n",
                      pci_device);
                return -1;
        }

        return 0;
}


static int
pci_hotplug_request_cancel_acpi_hotunplug(struct pci_hotplug_request *hotplug_request)
{
        return acpi_device_eject_in_use(hotplug_request->acpi_node, hotplug_request->os_initiated);
}


static struct pci_device *
pci_hotplug_request_acpi_find_device(struct pci_hotplug_request *hotplug_request)
{
        const uacpi_char *path;
        struct pci_device *pci_device;
        struct uacpi_namespace_node *acpi_node;
        bool hotplug = hotplug_request->type == PCI_ACPI_HOTPLUG;
        const char *str = hotplug ? "plugging in" : "plugging out";

        /* When plugging a device in, we are interested in the parent struct. */
        acpi_node = hotplug ? uacpi_namespace_node_parent(hotplug_request->acpi_node)
                    : hotplug_request->acpi_node;

        path = uacpi_namespace_node_generate_absolute_path(acpi_node);
find:
        pci_device = pci_device_find_by_acpi_node(acpi_node);
        if (!pci_device) {
                if (hotplug_request->type == PCI_ACPI_HOTPLUG) {
                        /**
                         * For hotplug requests, we are interested in a starting
                         * point.
                         * If we can't find the PCI device associated to the
                         * ACPI node, then try to find a parent.
                         */
                        if (acpi_node != uacpi_namespace_root()) {
                                acpi_node = uacpi_namespace_node_parent(acpi_node);
                                goto find;
                        }
                }

                print("pci: could not find PCI device for ACPI node %s for %s\n",
                      path, str);
                uacpi_free_absolute_path(path);
                return nullptr;
        }

        print("pci: %s PCI device at SBDF %x (ACPI node %s)\n",
                str, pci_device->address, path);
        uacpi_free_absolute_path(path);

        return pci_device;
}


static int
pci_hotplug_request_do_hotplug(struct pci_hotplug_request *hotplug_request)
{
        struct pci_device *pci_device = hotplug_request->pci_device;

        pci_enumerate_bus(pci_sbdf_seg(pci_device->address),
                          pci_sbdf_bus(pci_device->address));

        bus_device_drivers_match(&pci_bus);

        return 0;
}


static int
pci_hotplug_request_do_hotunplug(struct pci_hotplug_request *hotplug_request)
{
        return pci_device_remove(hotplug_request->pci_device);
}


static struct pci_device *
pci_hotplug_request_native_find_device(struct pci_hotplug_request *hotplug_request)
{
        /* TODO */
        return nullptr;
}


static void
pci_hotplug_request_process(void *ptr)
{
        struct pci_hotplug_request *hotplug_request;
        struct pci_device *pci_device = nullptr;
        const uacpi_char *path;
        int err = 0;

        hotplug_request = ptr;

        bus_lock(&pci_bus);

        /*
         * For ACPI requests, acpi_node references the device.
         * For PCIe native requests, address references the downstream port.
         */

        /*
         * Find the PCI device known to us that is responsible for the event
         */
        switch (hotplug_request->type) {
                case PCI_ACPI_HOTPLUG:
                case PCI_ACPI_HOTUNPLUG:
                        pci_device = pci_hotplug_request_acpi_find_device(hotplug_request);
                        break;
                case PCI_NATIVE_HOTPLUG:
                case PCI_NATIVE_HOTUNPLUG:
                        pci_device = pci_hotplug_request_native_find_device(hotplug_request);
                        break;
        }

        if (!pci_device) {
                bus_unlock(&pci_bus);
                return;
        }

        hotplug_request->pci_device = pci_device;

        /*
         * Preliminary platform specific work before handling the event
         */
        switch (hotplug_request->type) {
                case PCI_ACPI_HOTUNPLUG:
                        err = pci_hotplug_request_begin_acpi_hotunplug(hotplug_request);
                        break;
        }
        if (err) {
                bus_unlock(&pci_bus);
                return;
        }

        /*
         * Perform request specific work before finishing the event
         */
        switch (hotplug_request->type) {
                case PCI_ACPI_HOTPLUG:
                case PCI_NATIVE_HOTPLUG:
                        err = pci_hotplug_request_do_hotplug(hotplug_request);
                        break;
                case PCI_ACPI_HOTUNPLUG:
                case PCI_NATIVE_HOTUNPLUG:
                        err = pci_hotplug_request_do_hotunplug(hotplug_request);
                        break;
        }

        /*
         * Finish the event
         */
        switch (hotplug_request->type) {
                case PCI_ACPI_HOTUNPLUG:
                        err = pci_hotplug_request_finish_acpi_hotunplug(hotplug_request);
                        break;
        }

        bus_unlock(&pci_bus);
}


int
pci_hotplug_request_acpi(enum PCIHotplugType type, uacpi_namespace_node *acpi_node, bool os_initiated)
{
        struct pci_hotplug_request *hotplug_request;
        
        hotplug_request = malloc(sizeof(struct pci_hotplug_request),
                                 OBJECT_ALLOC_ZERO | OBJECT_ALLOC_NO_WAIT);
        if (!hotplug_request) {
                print("pci: warning: could not allocate hotplug request\n");
                return -ERROR_OUT_OF_MEMORY;
        }

        hotplug_request->type = type;
        hotplug_request->acpi_node = acpi_node;
        hotplug_request->os_initiated = os_initiated;

        work_init(&hotplug_request->work, pci_hotplug_request_process, hotplug_request);
        work_queue_enqueue_work(pci_hotplug_work_queue, &hotplug_request->work);

        return 0;
}


int
pci_hotplug_request_native(enum PCIHotplugType type, u32 address, bool os_initiated)
{
        struct pci_hotplug_request *hotplug_request = malloc(sizeof(struct pci_hotplug_request),
                                                             OBJECT_ALLOC_ZERO | OBJECT_ALLOC_NO_WAIT);
        if (!hotplug_request) {
                print("pci: warning: could not allocate hotplug request\n");
                return -ERROR_OUT_OF_MEMORY;
        }

        hotplug_request->type = type;
        hotplug_request->address = address;
        hotplug_request->os_initiated = os_initiated;

        work_init(&hotplug_request->work, pci_hotplug_request_process, hotplug_request);
        work_queue_enqueue_work(pci_hotplug_work_queue, &hotplug_request->work);

        return 0;
}


static int
pci_hotplug_setup_native(struct pci_device *pci_device)
{
        struct pci_device *pci_parent;
        struct pci_capability *pcie_cap;
        u16 slot_cap;
        
        pci_parent = pci_parent_get(pci_device);
        if (!pci_parent) {
                return 0;
        }

        pcie_cap = pci_device_find_capability(pci_device, PCI_CAP_PCIE);
        if (!pcie_cap) {
                return 0;
        }

        // TODO
        // slot_cap = pci_cfg_readw(pcie_cap->offset, PCI_CAP_PCIE_SLOT_CAP);

        return 0;
}


static int
pci_hotplug_setup_acpi(struct pci_device *pci_device)
{
        char eject_methods[][5] = {"_EJ0", "_EJ1", "_EJ2", "_EJ3", "_EJ4"};
        unsigned int eject_method;
        bool ej0_available = false;

        if (!pci_device->acpi_node) {
                return 0;
        }

        for (eject_method = 0; eject_method <= 4; eject_method++) {
                if (uacpi_namespace_node_find(pci_device->acpi_node,
                                              eject_methods[eject_method],
                                              nullptr) == UACPI_STATUS_OK) {
                        if (eject_method == 0) {
                                ej0_available = true;
                                print("pci: Device SBDF %x supports ACPI hot removal\n",
                                      pci_device->address);
                                break;
                        } else {
                                print("pci: Device SBDF %x supports (unsupported) "
                                      "ACPI warm removal in S%u\n", pci_device->address,
                                      eject_method);
                        }
                }
        }

        if (!ej0_available) {
                return 0;
        }

        pci_device->hotplug_acpi_capable = true;

        return 0;
}


int
pci_device_hotplug_setup(struct pci_device *pci_device)
{
        struct pci_root_bridge *root_bridge = pci_device->root_bridge;
        int ret = 0;

        ret = pci_hotplug_setup_native(pci_device);

        if (!ret) {
                ret = pci_hotplug_setup_acpi(pci_device);
        }

        return ret;
}


bool
pci_hotplug_capable(struct pci_device *pci_device)
{
        return pci_device->hotplug_acpi_capable || pci_device->hotplug_native_capable;
}


static void
pci_hotplug_request_destroy(struct work_queue *, struct work_queue_work *work)
{
        free(work->private_data);
}


void
pci_hotplug_init(void)
{
        struct work_queue_create wq;
        struct work_queue_create_cpu_affinity wq_cpu_affinity;
        CPUSET_STATIC_STRUCT_MEMBER_INIT(&wq_cpu_affinity, cpu_affinity);
        cpuset_zero(&wq_cpu_affinity.cpu_affinity);
        cpuset_set(&wq_cpu_affinity.cpu_affinity, cpu_boot_id);      /* Avoid possible firmware bugs */

        wq.name = "PCI Hotplug Work";
        wq.private_data = nullptr;
        wq.cpu_affinity = &wq_cpu_affinity;
        wq.work_destroy = pci_hotplug_request_destroy;

        pci_hotplug_work_queue = work_queue_create(&wq);
        if (!pci_hotplug_work_queue) {
                panic("pci: Could not create hotplug workqueue\n");
        }

        dlist_init(&pci_hotplug_requests);
}

