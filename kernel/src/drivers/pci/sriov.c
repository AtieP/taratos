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
#include <lib/print.h>
#include <panic.h>


/**
 * TODO:
 * - figure out what to do with Physical Function dependency links
 */


static void
vfs_disable(struct pci_device *pci_device)
{
        unsigned int off;
        u16 cntl;

        off = pci_device->sriov_data.sriov_off;
        cntl = pci_cfg_readw(pci_device, off + PCI_CAP_PCIE_SRIOV_CNTL_REG);
        cntl &= ~(PCI_CAP_PCIE_SRIOV_CNTL_VF_ENABLE | PCI_CAP_PCIE_SRIOV_CNTL_VF_MSE
                  | PCI_CAP_PCIE_SRIOV_CNTL_ARI_CAPABLE);

        pci_cfg_writew(pci_device, cntl, off + PCI_CAP_PCIE_SRIOV_CNTL_REG);
}


static void
vfs_enable(struct pci_device *pci_device, unsigned int nr)
{
        unsigned int off;
        u16 cntl;

        off = pci_device->sriov_data.sriov_off;
        cntl = pci_cfg_readw(pci_device, off + PCI_CAP_PCIE_SRIOV_CNTL_REG);

        cntl |= PCI_CAP_PCIE_SRIOV_CNTL_VF_ENABLE | PCI_CAP_PCIE_SRIOV_CNTL_VF_MSE;
        if (pci_device->sriov_data.ari_capable) {
                cntl |= PCI_CAP_PCIE_SRIOV_CNTL_ARI_CAPABLE;
        }

        pci_cfg_writew(pci_device, nr, off + PCI_CAP_PCIE_SRIOV_NUMVFS);
        pci_cfg_writew(pci_device, cntl, off + PCI_CAP_PCIE_SRIOV_CNTL_REG);

        timer_sleep(100);       /* Mandated per specification */
}


static void
sriov_data_read(struct pci_device *pci_device)
{
        struct pci_device_sriov_data *sriov_data;

        sriov_data = &pci_device->sriov_data;
        sriov_data->num_vfs = 0;
        sriov_data->total_vfs = pci_cfg_readw(pci_device, sriov_data->sriov_off
                                              + PCI_CAP_PCIE_SRIOV_TOTALVFS);
        sriov_data->device_id_vf = pci_cfg_readw(pci_device, sriov_data->sriov_off
                                              + PCI_CAP_PCIE_SRIOV_VF_DEVICE_ID);
        sriov_data->ari_capable = pci_device->ari_enabled;
        sriov_data->dependency_link_pf = pci_cfg_readw(pci_device, sriov_data->sriov_off
                                                       + PCI_CAP_PCIE_SRIOV_FUNCTION_DEPENDENCY_LINK);

        if (sriov_data->dependency_link_pf != pci_sbdf_fn(pci_device->address)) {
                print("pci: SR-IOV: Physical function %u of SBDF %x is dependent "
                      "on %u. This is not handled explicitely, expect possible instability\n",
                      pci_sbdf_fn(pci_device->address), pci_device->address,
                      sriov_data->dependency_link_pf);
        }
}


static void
sriov_vbars_read(struct pci_device *pci_device)
{
        struct pci_bar *bar;
        unsigned int idx, prev_idx;
        struct pci_device_sriov_data *sriov_data;

        sriov_data = &pci_device->sriov_data;

        for (idx = 0; idx < PCI_BARS_MAX_NR; ) {
                bar = &sriov_data->vbars[idx];
                prev_idx = idx;
                idx = pci_bar_read(pci_device, bar, idx,
                                   sriov_data->sriov_off + PCI_CAP_PCIE_SRIOV_VF_BAR);
                if (bar->type == PCI_BAR_IO) {
                        print("pci: SR-IOV: Buggy implementation, IO bars are not "
                              "possible with Virtual Functions! (VBAR %u, BDF %x) "
                              "Allowing them, anyways.\n",
                              prev_idx, pci_device->address);
                }
                if (bar->type != PCI_BAR_UNKNOWN) {
                        bar->base = 0;
                        print("pci: SR-IOV: SBDF %x VBAR %d size %llx type %d\n",
                             pci_device->address, prev_idx, bar->size, bar->type);
                }
        }
}


static void
sriov_vbars_free(struct pci_device *pci_device, unsigned int vfs)
{
        struct pci_device_sriov_data *sriov_data = &pci_device->sriov_data;
        struct pci_bar *vbar;
        unsigned int i;

        for (i = 0; i < PCI_BARS_MAX_NR; i++) {
                vbar = &sriov_data->vbars[i];
                if (vbar->type == PCI_BAR_UNKNOWN) {
                        continue;
                }
                if (vbar->base == 0) {
                        continue;
                }

                pci_resource_free(pci_device, vbar->type, vbar->base, vbar->size * vfs);
                pci_cfg_writed(pci_device, 0,
                               sriov_data->sriov_off + PCI_CAP_PCIE_SRIOV_VF_BAR + i * 4);
                if (pci_bar_type_is_mem64(vbar->type)) {
                        pci_cfg_writed(pci_device, 0,
                                sriov_data->sriov_off + PCI_CAP_PCIE_SRIOV_VF_BAR * (i + 1) * 4);
                }
                vbar->base = 0;
        }
}


static int
sriov_vbars_allocate(struct pci_device *pci_device, unsigned int vfs)
{
        struct pci_device_sriov_data *sriov_data = &pci_device->sriov_data;
        struct pci_bar *vbar;
        int i, err;
        u64 base;

        for (i = 0; i < PCI_BARS_MAX_NR; i++) {
                vbar = &sriov_data->vbars[i];
                if (vbar->type == PCI_BAR_UNKNOWN) {
                        continue;
                }

                if ((err = pci_resource_alloc(pci_device, vbar->type, vbar->size * vfs,
                                        vbar->size, &base))) {
                        print("pci: SR-IOV: cannot allocate VBAR %u type %d size %llu, cannot enable VFs\n",
                              i, vbar->type, vbar->size * vfs);
                        sriov_vbars_free(pci_device, vfs);
                        return err;
                }

                vbar->base = base;

                pci_cfg_writed(pci_device, (u32) base,
                               sriov_data->sriov_off + PCI_CAP_PCIE_SRIOV_VF_BAR + i * 4);
                if (pci_bar_type_is_mem64(vbar->type)) {
                        pci_cfg_writed(pci_device, (u32) (base >> 32),
                                       sriov_data->sriov_off + PCI_CAP_PCIE_SRIOV_VF_BAR + (i + 1) * 4);
                }

                print("pci: allocated vbar %d type %d size %llu %llx\n", i, vbar->type, vbar->size * vfs, vbar->base);
        }

        return 0;
}


void
pci_device_create_cfg_read_sriov_information(struct pci_device *pci_device)
{
        struct pci_capability *sriov_cap;
        struct pci_device_sriov_data *sriov_data;

        if (pci_device->is_vf) {
                return;
        }

        sriov_cap = pci_device_find_extended_capability(pci_device, PCI_CAP_PCIE_SRIOV_CAP);
        if (!sriov_cap) {
                return;
        }

        pci_device->is_pf = true;
        sriov_data = &pci_device->sriov_data;
        sriov_data->sriov_off = sriov_cap->offset;
        dlist_init(&sriov_data->vfs);

        vfs_disable(pci_device);
        sriov_data_read(pci_device);
        sriov_vbars_read(pci_device);

        /* Force 4KiB VBAR granularity */
        pci_cfg_writed(pci_device, 1, sriov_data->sriov_off + PCI_CAP_PCIE_SRIOV_SYSTEM_PAGE_SIZE);

        print("pci: SR-IOV Capable device Vendor:Device %hx:%04hx SBDF %x "
              "VF Device ID %04hx TotalVFS %u ARI Capable: %s\n",
              pci_device->vendor_id, pci_device->device_id, pci_device->address,
              sriov_data->device_id_vf, sriov_data->total_vfs,
              sriov_data->ari_capable ? "yes" : "no");
}


static int
pci_sriov_vfs_enable(struct pci_device *pci_device, unsigned int vfs)
{
        struct pci_device_sriov_data *sriov_data;
        struct pci_device *parent;
        unsigned int vf;
        int err;

        sriov_data = &pci_device->sriov_data;

        if ((err = sriov_vbars_allocate(pci_device, vfs))) {
                return err;
        }

        pci_memory_enable(pci_device);
        pci_bus_master_enable(pci_device);

        vfs_enable(pci_device, vfs);

        sriov_data->num_vfs = vfs;

        /*
         * The values of these registers change after the ARI forwarding mode is
         * enabled for VFs, so read them after enabling
         */
        sriov_data->first_vf = pci_cfg_readw(pci_device,
                                             sriov_data->sriov_off + PCI_CAP_PCIE_SRIOV_FIRSTVFS);
        sriov_data->stride_vf = pci_cfg_readw(pci_device,
                                              sriov_data->sriov_off + PCI_CAP_PCIE_SRIOV_VF_STRIDE);

        parent = pci_parent_get(pci_device);

        for (vf = 1; vf <= vfs; vf++) {
                pci_device_create(
                        pci_device->root_bridge, parent,
                        pci_device->address + (sriov_data->first_vf + (vf - 1) * sriov_data->stride_vf),
                        pci_device->master_function,
                        pci_device, vf);
        }

        return 0;
}


int
pci_sriov_vfs_disable(struct pci_device *pci_device)
{
        struct pci_device *vf;
        struct pci_device_sriov_data *sriov_data;
        int err;

        sriov_data = &pci_device->sriov_data;

        if (!sriov_data->num_vfs) {
                return 0;
        }

        for_each_dlist_entry_safe(&sriov_data->vfs, vf_) {
                vf = dlist_entry(vf_, struct pci_device, vf_node);
                err = pci_device_remove(vf);
                if (err) {
                        return err;
                }
        }

        vfs_disable(pci_device);

        sriov_data->num_vfs = 0;

        return 0;
}


/**
 * Enable an amount of Virtual Functions.
 * @param pci_device the PCI device which acts as a Physical Function.
 * @param vfs the amount of Virtual Functions to enabled. If there have been
 *            virtual functions enabled previously, the only valid value is 0
 *            (disable all Virtual Functions).
 * @return 0 on success, error code on failure.
 */
int
pci_sriov_vfs_set(struct pci_device *pci_device, unsigned int vfs)
{
        int ret;

        if (!pci_device->is_pf) {
                return -ERROR_INVALID_VALUE;
        }

        if (pci_device->sriov_data.num_vfs && vfs) {
                return -ERROR_INVALID_VALUE;
        }

        bus_lock(&pci_bus);

        if (vfs) {
                ret = pci_sriov_vfs_enable(pci_device, vfs);
        } else {
                ret = pci_sriov_vfs_disable(pci_device);
        }

        bus_unlock(&pci_bus);

        return ret;
}

