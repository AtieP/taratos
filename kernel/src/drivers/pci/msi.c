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
#include <irq.h>
#include <arch.h>
#include <lib/print.h>
#include <lib/lists.h>


#define MSI_IRQ_BASE  1024
#define MSI_IRQS      1024

#define MSIX_IRQ_BASE 4096
#define MSIX_IRQS     1024


static spinlock_t msi_groups_spinlock = SPINLOCK_INIT;
static struct dlist_node msi_groups;
static unsigned int msi_irq_base = MSI_IRQ_BASE;


struct msi_group {
        unsigned int enable_count;
        unsigned int irq_base;
        struct pci_device *pci_device;
        struct dlist_node node;
        struct irq_descriptor_group irq_group;
};


static int
pci_msi_controller_irq_enable(struct irq_descriptor *irq)
{
        struct msi_group *group = irq->irq_group->irq_controller_private_data;
        struct pci_device *pci_device = group->pci_device;
        struct pci_device_msi *msi_info = &pci_device->msi_info;
        u16 data;
        u32 mask;

        spinlock(&pci_device->lock);
        if (group->enable_count++ == 0) {
                data = pci_cfg_readw(pci_device, msi_info->msg_cntl);
                data |= PCI_MSI_CNTL_ENABLE;
                pci_cfg_writew(pci_device, data, msi_info->msg_cntl);
                pci_device->msi_enabled = true;

                /* Make sure the vector is not being masked */
                if (msi_info->per_vector_masking) {
                        mask = pci_cfg_readd(pci_device, msi_info->per_vector_masking);
                        mask &= ~(1U << irq->irq_group_idx);
                        pci_cfg_writed(pci_device, mask, msi_info->per_vector_masking);
                }
        }
        spinunlock(&pci_device->lock);

        return 0;
}


static int
pci_msi_controller_irq_disable(struct irq_descriptor *irq)
{
        struct msi_group *group = irq->irq_group->irq_controller_private_data;
        struct pci_device *pci_device = group->pci_device;
        struct pci_device_msi *msi_info = &pci_device->msi_info;
        u16 data;

        spinlock(&pci_device->lock);
        if (--group->enable_count == 0) {
                data = pci_cfg_readw(pci_device, msi_info->msg_cntl);
                data &= ~PCI_MSI_CNTL_ENABLE;
                pci_cfg_writew(pci_device, data, msi_info->msg_cntl);
                pci_device->msi_enabled = false;
        }
        spinunlock(&pci_device->lock);

        return 0;
}


static int
pci_msi_controller_irq_configure(struct irq_descriptor *irq)
{
        struct msi_group *group = irq->irq_group->irq_controller_private_data;
        struct pci_device *pci_device = group->pci_device;
        struct pci_device_msi *msi_info = &pci_device->msi_info;
        u16 cntl;

        spinlock(&pci_device->lock);

        /* Disable MSIs and extended messages */
        cntl = pci_cfg_readw(pci_device, msi_info->msg_cntl);
        cntl &= ~(PCI_MSI_CNTL_ENABLE | PCI_MSI_CNTL_EXTENDED_MSG_DATA_EN);
        pci_cfg_writew(pci_device, cntl, msi_info->msg_cntl);

        /* Configure destination CPU and vector */
        pci_cfg_writed(pci_device, arch_msi_address_low(irq->cpu->hw_id),
                       msi_info->msg_addr);
        pci_cfg_writew(pci_device, arch_msi_data(irq->vec), msi_info->msg_data);

        if (msi_info->bits64) {
                pci_cfg_writed(pci_device, arch_msi_address_high(irq->cpu->hw_id),
                       msi_info->msg_addr_hi);
        }

        spinunlock(&pci_device->lock);

        return 0;
}


int
pci_msi_controller_irq_group_get(struct irq_controller *, unsigned int irq,
                      struct irq_descriptor_group **irq_group, unsigned int *irq_group_idx)
{
        struct msi_group *msi_group;

        spinlock(&msi_groups_spinlock);

        for_each_dlist_entry(&msi_groups, msi_group_) {
                msi_group = dlist_entry(msi_group_, struct msi_group, node);

                if (msi_group->irq_base <= irq
                    && irq < msi_group->irq_base + msi_group->irq_group.vec_amount) {
                        *irq_group = &msi_group->irq_group;
                        *irq_group_idx = irq - msi_group->irq_base;
                        spinunlock(&msi_groups_spinlock);
                        return 0;
                }
        }

        spinunlock(&msi_groups_spinlock);
        return -ERROR_INVALID_VALUE;
}


void
pci_msi_controller_irq_group_destroy(struct irq_descriptor_group *irq_group)
{
        struct msi_group *msi_group = irq_group->irq_controller_private_data;
        dlist_del(&msi_group->node);
        free(msi_group);
}


static struct irq_controller_ops pci_msi_controller_ops = {
        .enable_irq = pci_msi_controller_irq_enable,
        .disable_irq = pci_msi_controller_irq_disable,
        .configure_irq = pci_msi_controller_irq_configure,
        .irq_group_get = pci_msi_controller_irq_group_get,
        .irq_group_destroy = pci_msi_controller_irq_group_destroy
};


struct irq_controller pci_msi_controller = {
        .ops = &pci_msi_controller_ops,
        .irq_base = MSI_IRQ_BASE,
        .nr_irqs = MSI_IRQS,
        .has_irqs = true
};


/**
 * Register a contiguous amount of MSI vectors of a PCI device in the IRQ subsystem.
 * Use {@link pci_msi_vectors_capable} to retrieve the maximum amount of vectors
 * available, and {@link pci_msi_vectors_request} to allow the device to use those.
 * Later, use {@link irq_register} to set up handlers.
 * @param pci_device the PCI device
 * @param vectors_requested the amount of vectors requested (not necessary to be
 *                          a power of 2)
 * @return A positive integer, functioning as an IRQ number base, which can be
 *         later used with the IRQ functions. Negative integer on failure.
 */
int
pci_msi_irqs_register(struct pci_device *pci_device, unsigned int vectors_requested)
{
        struct msi_group *msi_group;
        unsigned int irq_base;

        if (!pci_device->msi_supported || pci_device->msix_enabled) {
                return -ERROR_INVALID_VALUE;
        }

        if (pci_device->msi_group) {
                print("pci: todo: implement pci_msi_irqs_register when group is already made");
                return -ERROR_UNIMPLEMENTED;
        }

        msi_group = malloc(sizeof(struct msi_group), OBJECT_ALLOC_ZERO);
        if (!msi_group) {
                return -ERROR_OUT_OF_MEMORY;
        }

        msi_group->pci_device = pci_device;
        irq_descriptor_group_init(&msi_group->irq_group, vectors_requested, msi_group);

        spinlock(&msi_groups_spinlock);
        if (msi_irq_base + vectors_requested > MSI_IRQ_BASE + MSI_IRQS) {
                print("pci: out of MSI IRQ numbers!\n");
                free(msi_group);
                return -ERROR_OUT_OF_MEMORY;
        }
        dlist_add_tail(&msi_groups, &msi_group->node);
        irq_base = msi_irq_base;
        msi_group->irq_base = irq_base;
        msi_irq_base += vectors_requested;
        pci_device->msi_group = &msi_group->irq_group;
        spinunlock(&msi_groups_spinlock);

        return irq_base;
}


void
pci_msi_init(void)
{
        dlist_init(&msi_groups);
        irq_controller_register(&pci_msi_controller);
}


/**
 * Retrieve the amount of MSIs supported for a device.
 * @param pci_device the PCI device
 * @return 0 if MSIs are not supported, or the amount of MSIs
 */
int
pci_msi_vectors_capable(struct pci_device *pci_device)
{
        if (!pci_device->msi_supported) {
                return 0;
        }

        return pci_device->msi_info.vecs_available;
}


/**
 * Enable a given amount of MSI vectors.
 * @param pci_device the PCI device
 * @param vectors the amount of vectors. Must be a power of two, and less
 *                than or equal to {@link pci_msi_vectors_capable}
 * @return 0 on success, -ERROR_INVALID value if MSI is not applicable for device,
 *         or the amount is invalid
 */
int
pci_msi_vectors_request(struct pci_device *pci_device, unsigned int vectors)
{
        u16 data;

        if (!pci_device->msi_supported) {
                return -ERROR_INVALID_VALUE;
        }

        if (vectors > pci_device->msi_info.vecs_available) {
                return -ERROR_INVALID_VALUE;
        }

        if (vectors <= 1) {
                data = 0;
        } else if (vectors <= 2) {
                data = 1 << 4;
        } else if (vectors <= 4) {
                data = 2 << 4;
        } else if (vectors <= 8) {
                data = 3 << 4;
        } else if (vectors <= 16) {
                data = 4 << 4;
        } else if (vectors <= 32) {
                data = 5 << 4;
        } else {
                return -ERROR_INVALID_VALUE;
        }

        data |= pci_cfg_readw(pci_device, pci_device->msi_info.msg_cntl)
                & ~(PCI_MSI_CNTL_VECTORS_ENABLE_MASK << PCI_MSI_CNTL_VECTORS_ENABLE_SHIFT);
        pci_cfg_writew(pci_device, data, pci_device->msi_info.msg_cntl);

        return 0;
}


static int
pci_msix_enable(struct irq_descriptor *irq)
{
        return -ERROR_UNIMPLEMENTED;
}


static int
pci_msix_disable(struct irq_descriptor *irq)
{
        return -ERROR_UNIMPLEMENTED;
}


static int
pci_msix_configure(struct irq_descriptor *irq)
{
        return -ERROR_UNIMPLEMENTED;
}


static struct irq_controller_ops pci_msix_controller_ops = {
        .enable_irq = pci_msix_enable,
        .disable_irq = pci_msix_disable,
        .configure_irq = pci_msix_configure
};


struct irq_controller pci_msix_controller = {
        .ops = &pci_msix_controller_ops,
        .irq_base = MSIX_IRQ_BASE,
        .nr_irqs = MSIX_IRQS,
        .has_irqs = true
};


int
pci_msix_irq_register(struct pci_device *pci_device, unsigned int vector)
{
        if (!pci_device->msix_supported || pci_device->msi_enabled) {
                return -ERROR_INVALID_VALUE;
        }

        /* TODO */

        return -ERROR_UNIMPLEMENTED;
}


void
pci_msix_init(void)
{
        irq_controller_register(&pci_msix_controller);
}

