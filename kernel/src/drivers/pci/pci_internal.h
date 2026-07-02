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
#include "pci.h"


enum PCIHotplugType {
        PCI_ACPI_HOTPLUG, PCI_ACPI_HOTUNPLUG,
        PCI_NATIVE_HOTPLUG, PCI_NATIVE_HOTUNPLUG
};


void pci_mcfg_parse(void);
void pci_enumerate_root_bridges(void);
void pci_acpi_node_for_device_find(struct pci_device *pci_device);
int pci_acpi_install_notify_handler(struct pci_device *pci_device);
void pci_msi_init(void);
void pci_msix_init(void);
void pci_hotplug_init(void);

struct pci_root_bridge *pci_root_bridge_create(uacpi_namespace_node *acpi_node, u16 seg, u8 bus, unsigned int hw_node_id);
int pci_device_create_cfg_read(struct pci_device *pci_device);

struct pci_segment *pci_seg_bus_segment(u16 seg, u8 bus);

int pci_device_hotplug_setup(struct pci_device *pci_device);
bool pci_hotplug_capable(struct pci_device *pci_device);
int pci_hotplug_request_acpi(enum PCIHotplugType type, uacpi_namespace_node *acpi_node, bool os_initiated);
int pci_hotplug_request_native(enum PCIHotplugType type, u32 address, bool os_initiated);

int pci_device_remove(struct pci_device *pci_device);

void pci_iommu_group_setup(struct pci_device *pci_device);

