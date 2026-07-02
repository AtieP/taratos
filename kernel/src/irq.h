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


#include <cpu.h>
#include <lib/lists.h>


struct irq_controller;
struct irq_descriptor;
struct irq_descriptor_group;


/*
 * The functions below are called with IRQs disabled.
 */
struct irq_controller_ops {
        int (*init)(struct irq_controller *);
        int (*configure_irq)(struct irq_descriptor *);
        int (*enable_irq)(struct irq_descriptor *);
        int (*disable_irq)(struct irq_descriptor *);
        int (*ack_irq)(struct irq_descriptor *);
        int (*eoi_irq)(struct irq_descriptor *);
        int (*irq_group_get)(struct irq_controller *,
                             unsigned int irq, struct irq_descriptor_group **irq_group,
                             unsigned int *irq_group_idx);
        void (*irq_group_destroy)(struct irq_descriptor_group *);
};


struct irq_controller {
        struct dlist_node node;

        /* Must be set up by caller */
        const char                      *name;
        struct irq_controller           *parent;
        unsigned int                    irq_base;
        struct irq_controller_ops       *ops;
        void                            *private_data;
        bool                            has_irqs; /* Maps interrupt numbers */
        unsigned int                    nr_irqs;  /* Can be set up during ops->init() */
};


int irq_controller_register(struct irq_controller *controller);

typedef void (*irq_handler_t)(void *);


/* @irq_descriptor flags */
#define IRQ_TRIGGER (1 << 0)
#define IRQ_TRIGGER_EDGE (0 << 0)
#define IRQ_TRIGGER_LEVEL (1 << 0)
#define IRQ_POLARITY (1 << 1)
#define IRQ_POLARITY_HIGH (0 << 1)
#define IRQ_POLARITY_LOW (1 << 1)

/* Execute handler on a workqueue */
#define IRQ_THREADED (1 << 2)


/*
 * IRQ groups are defined by the IRQ controllers, and they allow a set of
 * IRQs to be placed on contiguous vectors on a given CPU.
 */
struct irq_descriptor_group {
        refcount_t ref;

        unsigned int vec_base;
        unsigned int vec_amount;
        struct cpu *cpu;

        struct dlist_node irq_entries;

        void *irq_controller_private_data;
};


static inline void
irq_descriptor_group_init(struct irq_descriptor_group *group, unsigned int vec_amount, void *private_data)
{
        memset(group, 0, sizeof(*group));
        group->ref = 1;
        group->vec_amount = vec_amount;
        dlist_init(&group->irq_entries);
        group->irq_controller_private_data = private_data;
}


struct irq_descriptor {
        const char *name;

        struct irq_controller *controller;
        unsigned int irq;
        unsigned int vec;
        unsigned int flags;
        struct cpu   *cpu;
        CPUSET_STATIC_STRUCT_MEMBER(cpu_affinity);

        irq_handler_t handler;
        void          *handler_private_data;

        struct dlist_node irqs_entry;
        struct slist_node vec_entry;

        struct irq_descriptor_group *irq_group;
        unsigned int                irq_group_idx;
        struct dlist_node           irq_group_entry;
} __cacheline_aligned;


int irq_register(const char *name, unsigned int irq,
                 irq_handler_t handler, void *handler_private_data,
                 unsigned int flags, const cpuset_t *affinity);
int irq_enable(unsigned int irq);
int irq_disable(unsigned int irq);
int irq_unregister(unsigned int irq);

void irq_handle(unsigned int vec);

void irq_init(void);
void irq_root_controller_set(struct irq_controller *root_controller);

void irq_cpu_init(void);
void irq_cpu_deinit(void);

