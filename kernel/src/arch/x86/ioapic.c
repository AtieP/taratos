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
#include <panic.h>
#include <irq.h>
#include <lib/print.h>
#include <mm/mm.h>
#include <panic.h>
#include <lib/spinlock.h>
#include "io.h"


#define IOREGSEL 0x00
#define IOWIN 0x10

#define IOAPICID 0x00
#define IOAPICVER 0x01
#define IOAPICARB 0x02
#define IOREDTBL 0x10

#define IOREDENTLO(irq) (IOREDTBL + (irq) * 2)
#define IOREDENTHI(irq) (IOREDTBL + (irq * 2) + 1)

#define IOREDENT_MASK (1 << 16)
#define IOREDENT_LEVEL (1 << 15)
#define IOREDENT_LOW (1 << 13)


struct ioapic {
        paddr_t pbase;
        void *base;
        unsigned int ioapic_id;
        spinlock_t lock;
};


static inline u32
ioapic_read(struct ioapic *ioapic, u32 reg)
{
        u32 ret;
        bool irq_flag;

        spinlock_irq(&ioapic->lock, &irq_flag);
        writed(ioapic->base + IOREGSEL, reg);
        ret = readd(ioapic->base + IOWIN);
        spinunlock_irq(&ioapic->lock, &irq_flag);

        return ret;
}


static inline void
ioapic_write(struct ioapic *ioapic, u32 reg, u32 data)
{
        bool irq_flag;

        spinlock_irq(&ioapic->lock, &irq_flag);
        writed(ioapic->base + IOREGSEL, reg);
        writed(ioapic->base + IOWIN, data);
        spinunlock_irq(&ioapic->lock, &irq_flag);
}


static inline void
ioapic_mask_irq(struct ioapic *ioapic, unsigned int irq)
{
        ioapic_write(ioapic,
                     IOREDENTLO(irq),
                     ioapic_read(ioapic, IOREDENTLO(irq)) | IOREDENT_MASK);
}


static inline void
ioapic_unmask_irq(struct ioapic *ioapic, unsigned int irq)
{
        ioapic_write(ioapic,
                     IOREDENTLO(irq),
                     ioapic_read(ioapic, IOREDENTLO(irq)) & ~IOREDENT_MASK);
}


static int
ioapic_init(struct irq_controller *ioapic)
{
        int ret;
        unsigned int i;
        struct ioapic *ioapic_data = ioapic->private_data;

        ret = kernel_address_space_map_io(
                (vaddr_t) ioapic_data->base,
                (vaddr_t) ioapic_data->base + PAGE_SIZE,
                (paddr_t) ioapic_data->pbase,
                (paddr_t) ioapic_data->pbase + PAGE_SIZE,
                AS_REGION_READ | AS_REGION_WRITE | AS_REGION_UC
        );

        if (ret < 0) {
                return ret;
        }

        ioapic->nr_irqs = ((ioapic_read(ioapic_data, IOAPICVER) >> 16) & 0xff) + 1;
        for (i = 0; i < ioapic->nr_irqs; i++) {
                ioapic_mask_irq(ioapic_data, i);
        }

        return 0;
}


static int
ioapic_configure_irq(struct irq_descriptor *irq_desc)
{
        struct ioapic *ioapic = irq_desc->controller->private_data;
        u32 apic_dst = irq_desc->cpu->hw_id;
        unsigned int irq;

        if (apic_dst > 0xff) {
                print("x86: IOAPIC: cannot send IRQ %d to CPU %d\n",
                      irq_desc->irq, irq_desc->cpu->id);
                return -ERROR_INVALID_VALUE;
        }

        irq = irq_desc->irq - irq_desc->controller->irq_base;

        ioapic_write(ioapic, IOREDENTLO(irq),
                ((irq_desc->vec + IRQ_VEC_START) & 0xff)
                | (irq_desc->flags & IRQ_POLARITY_LOW ? IOREDENT_LOW : 0)
                | (irq_desc->flags & IRQ_TRIGGER_LEVEL ? IOREDENT_LEVEL : 0)
                | IOREDENT_MASK);
        ioapic_write(ioapic, IOREDENTHI(irq), (apic_dst & 0xff) << 24);

        return 0;
}

static int
ioapic_enable_irq(struct irq_descriptor *irq)
{
        struct ioapic *ioapic = irq->controller->private_data;
        ioapic_unmask_irq(ioapic, irq->irq - irq->controller->irq_base);
        return 0;
}


static int
ioapic_disable_irq(struct irq_descriptor *irq)
{
        struct ioapic *ioapic = irq->controller->private_data;
        ioapic_mask_irq(ioapic, irq->irq - irq->controller->irq_base);
        return 0;
}


static struct irq_controller_ops ioapic_ops = {
        .init = ioapic_init,
        .configure_irq = ioapic_configure_irq,
        .enable_irq = ioapic_enable_irq,
        .disable_irq = ioapic_disable_irq
};


static void
ioapic_add(void *ent, void *private_data)
{
        (void) private_data;

        struct acpi_madt_ioapic *ioapic_ent = ent;
        struct irq_controller *ioapic = malloc(sizeof(struct irq_controller),
                                               OBJECT_ALLOC_ZERO);
        if (!ioapic) {
                goto fail;
        }

        struct ioapic *ioapic_data = malloc(sizeof(struct ioapic), OBJECT_ALLOC_ZERO);
        if (!ioapic_data) {
                goto fail;
        }

        ioapic->name = "ioapic";
        ioapic->irq_base = ioapic_ent->gsi_base;
        ioapic->ops = &ioapic_ops;
        ioapic->private_data = ioapic_data;
        ioapic->has_irqs = true;

        spinlock_init(&ioapic_data->lock);
        ioapic_data->pbase = ioapic_ent->address;
        ioapic_data->base = phys_map((u64) ioapic_ent->address);
        ioapic_data->ioapic_id = ioapic_ent->id;

        if (irq_controller_register(ioapic) < 0) {
                goto fail;
        }

        return;

fail:
        panic("x86: could not add IOAPIC @ %x GSI %u\n",
              ioapic_ent->address, ioapic_ent->gsi_base);
}


void
ioapics_init(void)
{
        acpi_madt_entries_iter(ACPI_MADT_ENTRY_TYPE_IOAPIC, ioapic_add, nullptr);
}

