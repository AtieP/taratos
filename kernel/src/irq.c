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


#include <arch.h>
#include <cpu.h>
#include <irq.h>
#include <mm/mm.h>
#include <lib/print.h>
#include <lib/spinlock.h>
#include <lib/mutex.h>
#include <panic.h>


/*
 * Guards:
 * - iteration/modification of @irq_controllers
 * - iteration of @irq_descriptors
 * - iteration of @irq_cpus
 * 
 * Since it is not expected to call any of these functions from an IRQ handler,
 * a mutex is used.
 * 
 * 
 */
static struct mutex irq_lock;

static struct dlist_node irq_controllers;
static struct dlist_node irq_descriptors;
static struct irq_controller *irq_root_controller;
CPUSET_STATIC(irq_cpus);


static inline int
irq_controller_init(struct irq_controller *controller)
{
        int ret = 0;

        if (controller->ops->init) {
                ret = controller->ops->init(controller);
        }

        return ret;
}


static int
irq_configure_irq(struct irq_descriptor *irq)
{
        int ret = 0;
        struct irq_controller *controller = irq->controller;
        
        arch_cpu_irqs_disable();

        while (controller) {
                if (!ret && controller->ops->configure_irq) {
                        ret = controller->ops->configure_irq(irq);
                }
                if (!ret) {
                        controller = controller->parent;
                }
        }

        arch_cpu_irqs_enable();

        return ret;
}


static int
irq_controller_enable_irq(struct irq_descriptor *irq)
{
        int ret = 0;
        struct irq_controller *controller = irq->controller;
        
        arch_cpu_irqs_disable();

        while (controller) {
                if (!ret && controller->ops->enable_irq) {
                        ret = controller->ops->enable_irq(irq);
                }
                if (!ret) {
                        controller = controller->parent;
                }
        }

        arch_cpu_irqs_enable();

        return ret;
}


static int
irq_controller_disable_irq(struct irq_descriptor *irq)
{
        int ret = 0;
        struct irq_controller *controller = irq->controller;

        arch_cpu_irqs_disable();

        while (controller) {
                if (!ret && controller->ops->disable_irq) {
                        ret = controller->ops->disable_irq(irq);
                }
                if (!ret) {
                        controller = controller->parent;
                }
        }
        
        arch_cpu_irqs_enable();

        return ret;
}


static int
irq_controller_ack(struct irq_descriptor *irq)
{
        int ret = 0;
        struct irq_controller *controller = irq->controller;
        
        /*
         * IRQs are already disabled, we are supposed to call this
         * only from the IRQ handler
         */

        while (controller) {
                if (!ret && controller->ops->ack_irq) {
                        ret = controller->ops->ack_irq(irq);
                }
                if (!ret) {
                        controller = controller->parent;
                }
        }

        return ret;
}


static int
irq_controller_eoi(struct irq_descriptor *irq)
{
        int ret = 0;
        struct irq_controller *controller = irq->controller;

        /*
         * IRQs are already disabled, we are supposed to call this
         * only from the IRQ handler
         */

        while (controller) {
                if (!ret && controller->ops->eoi_irq) {
                        ret = controller->ops->eoi_irq(irq);
                }
                if (!ret) {
                        controller = controller->parent;
                }
        }

        return ret;
}


static int
irq_controller_irq_group_get(struct irq_controller *controller, unsigned int irq,
                             struct irq_descriptor_group **group, unsigned int *group_idx)
{
        int ret;
        *group = nullptr;

        if (!controller->ops->irq_group_get) {
                return 0;
        }

        arch_cpu_irqs_disable();
        ret = controller->ops->irq_group_get(controller, irq, group, group_idx);
        arch_cpu_irqs_enable();

        return ret;
}


int
irq_controller_register(struct irq_controller *controller)
{
        int ret;

        if (controller != irq_root_controller && !controller->parent) {
                controller->parent = irq_root_controller;
        }

        if ((ret = irq_controller_init(controller))) {
                return ret;
        }

        mutex_lock(&irq_lock, false);
        dlist_add_tail(&irq_controllers, &controller->node);
        mutex_unlock(&irq_lock);

        return 0;
}


static struct irq_controller *
irq_to_controller(unsigned int irq)
{
        struct irq_controller *controller;
        bool found = false;

        for_each_dlist_entry(&irq_controllers, cont) {
                controller = dlist_entry(cont, struct irq_controller, node);
                if (controller->has_irqs && controller->irq_base <= irq
                    && irq <= controller->irq_base + controller->nr_irqs) {
                        found = true;
                        break;
                }
        }

        return found ? controller : nullptr;
}


static struct irq_descriptor *
irq_to_descriptor(unsigned int irq)
{
        struct irq_descriptor *desc;
        bool found = false;

        for_each_dlist_entry(&irq_descriptors, desc_) {
                desc = dlist_entry(desc_, struct irq_descriptor, irqs_entry);
                if (desc->irq == irq) {
                        found = true;
                        break;
                }
        }

        return found ? desc : nullptr;
}


static void
irq_detach_from_cpu(struct irq_descriptor *irq)
{
        struct cpu_irq_data *cpu_irq = &irq->cpu->irqs;
        bool irq_flags;

        spinlock_irq(&cpu_irq->lock, &irq_flags);
        slist_del(&cpu_irq->irq_descs[irq->vec], &irq->vec_entry);
        spinunlock_irq(&cpu_irq->lock, &irq_flags);

        slist_init(&irq->vec_entry);
}


static void
irq_cpu_vec_alloc(const cpuset_t *affinity, unsigned int vec_amount, struct cpu **cpu,
                  unsigned int *vec_base)
{
        CPUSET_STATIC(allowed_cpus);
        cpuset_and(&allowed_cpus, affinity, &irq_cpus);

        struct cpu *best_cpu = nullptr;
        unsigned int best_cpu_vec_base = 0;

        struct cpu *next_cpu;
        struct cpu_irq_data *cpu_irq_data;

        unsigned int vec_base_seen, vec_contig_seen;
        unsigned int max_vecs = IRQ_VEC_END - IRQ_VEC_START, i;

        unsigned int vec_amount_optimistic;

        /*
         * Best-fit strategy: try to pick the CPU with the least amount of
         * allocated contiguous CPU vectors.
         * 
         * If we consider vector IRQ lists as binary strings, where each position
         * = 0 if no IRQ handler occupies the vector, and 1 if otherwise, and N
         * is the amount of vectors we are requesting, then we are looking for
         * the CPU with the longest substring of 0s of length N and with the
         * least amount of allocated IRQs. If no such substring is found, then
         * we relax the requirement to find a substring of length N - 1, N - 2, ...,
         * 1.
         * 
         * We don't to any locking, since we're mutually exclusive with respect
         * to any other updaters.
         */

        /*
         * First pass
         */
        for_each_cpu(&allowed_cpus, cpu_id) {
                next_cpu = cpus[cpu_id];
                cpu_irq_data = &next_cpu->irqs;

                vec_base_seen = 0;
                vec_contig_seen = 0;

                for (i = 0; i < max_vecs
                            && vec_contig_seen < vec_amount
                            && vec_base_seen + vec_amount <= max_vecs; i++) {
                        if (!cpu_irq_data->irq_descs[i]) {
                                vec_contig_seen++;
                        } else {
                                vec_contig_seen = 0;
                        }

                        if (vec_contig_seen == 1) {
                                vec_base_seen = i;
                        }
                }

                if (vec_contig_seen == vec_amount) {
                        if (!best_cpu || (best_cpu->irqs.nr_irqs > next_cpu->irqs.nr_irqs)) {
                                best_cpu = next_cpu;
                                best_cpu_vec_base = vec_base_seen;
                        }
                }
        }

        /* Do we have luck? */
        if (best_cpu) {
                goto ret;
        }

        /* Nope, try the other approach */
        vec_amount_optimistic = vec_amount;

try_again:
        vec_amount_optimistic--;
        for_each_cpu(&allowed_cpus, cpu_id) {
                next_cpu = cpus[cpu_id];
                cpu_irq_data = &next_cpu->irqs;

                vec_base_seen = 0;
                vec_contig_seen = 0;

                /*
                 * Try to find a smaller substring with the smallest weight,
                 * first looking from the start to the end, and then from the
                 * end to the start
                 */
                for (i = 0; i < max_vecs
                            && vec_contig_seen < vec_amount_optimistic
                            && vec_base_seen + vec_amount <= max_vecs; i++) {
                        if (!cpu_irq_data->irq_descs[i]) {
                                vec_contig_seen++;
                        }
                        if (vec_contig_seen == 1) {
                                vec_base_seen = i;
                        }
                }

                if (vec_contig_seen == vec_amount_optimistic
                    && vec_base_seen + vec_amount <= max_vecs) {
                        if (!best_cpu || (best_cpu->irqs.nr_irqs > next_cpu->irqs.nr_irqs)) {
                                best_cpu = next_cpu;
                                best_cpu_vec_base = vec_base_seen;
                        }
                }
        }

        if (!best_cpu && vec_amount_optimistic > 0) {
                goto try_again;
        }

        /* Whatever. */
        best_cpu = cpus[0];
        best_cpu_vec_base = 0;

ret:
        best_cpu->irqs.nr_irqs += vec_amount;
        *cpu = best_cpu;
        *vec_base = best_cpu_vec_base;
        return;
}


static void
irq_descriptor_in_group_pick_cpu(struct irq_descriptor *irq)
{
        struct irq_descriptor_group *group = irq->irq_group;

        if (!group->cpu) {
                irq_cpu_vec_alloc(&irq->cpu_affinity, group->vec_amount, &group->cpu, &group->vec_base);
        }

        irq->vec = group->vec_base + irq->irq_group_idx;
        irq->cpu = group->cpu;

        /* No need to lock the CPU: we are mutually exclusive with other updaters */
        slist_add_tail_atomic(&group->cpu->irqs.irq_descs[irq->vec], &irq->vec_entry);
}


static void
irq_descriptor_in_no_group_pick_cpu(struct irq_descriptor *irq)
{
        struct cpu *cpu;
        unsigned int vec;

        irq_cpu_vec_alloc(&irq->cpu_affinity, 1, &cpu, &vec);

        irq->vec = vec;
        irq->cpu = cpu;

        slist_add_tail_atomic(&cpu->irqs.irq_descs[vec], &irq->vec_entry);
}


/*
 * Select to which CPU the IRQ should be assigned, based on affinity, and
 * assign it to it.
 * If no processor is available, then assign it to the boot CPU.
 * The allocated vector is set in the @irq descriptor.
 */
static void
irq_descriptor_pick_cpu(struct irq_descriptor *irq)
{
        if (irq->irq_group) {
                irq_descriptor_in_group_pick_cpu(irq);
        } else {
                irq_descriptor_in_no_group_pick_cpu(irq);
        }
}


static struct irq_descriptor *
irq_descriptor_create(const char *name, unsigned int irq,
                      irq_handler_t handler, void *handler_private_data,
                      unsigned int flags, struct irq_controller *controller,
                      const cpuset_t *affinity, struct irq_descriptor_group *group,
                      int group_idx)
{
        int ret;
        struct irq_descriptor *desc;

        desc = malloc(sizeof(*desc), OBJECT_ALLOC_ZERO);
        if (!desc) {
                print("irq: could not allocate IRQ descriptor for new IRQ %u\n",
                      irq);
                ret = -ERROR_OUT_OF_MEMORY;
                goto fail;
        }

        desc->irq = irq;
        desc->name = name;
        desc->handler = handler;
        desc->handler_private_data = handler_private_data;
        desc->flags = flags;
        CPUSET_STATIC_STRUCT_MEMBER_INIT(desc, cpu_affinity);
        if (affinity) {
                cpuset_copy(&desc->cpu_affinity, affinity);
        } else {
                cpuset_fill(&desc->cpu_affinity);
        }
        desc->controller = controller;
        slist_init(&desc->vec_entry);
        dlist_add_tail(&irq_descriptors, &desc->irqs_entry);

        if (group) {
                desc->irq_group = group;
                desc->irq_group_idx = group_idx;
                dlist_add_tail(&group->irq_entries, &desc->irq_group_entry);
        }

        return desc;

fail:
        return ERR_PTR(ret);
}


static void
irq_descriptor_destroy(struct irq_descriptor *irq_desc)
{
        if (irq_desc->irq_group) {
                dlist_del(&irq_desc->irq_group_entry);
        }
        dlist_del(&irq_desc->irqs_entry);
        free(irq_desc);
}


int
irq_register(const char *name, unsigned int irq, irq_handler_t handler,
             void *handler_private_data, unsigned int flags, const cpuset_t *affinity)
{
        int ret;
        unsigned int group_idx;
        struct irq_controller *controller;
        struct irq_descriptor *descriptor;
        struct irq_descriptor_group *group;

        mutex_lock(&irq_lock, false);

        controller = irq_to_controller(irq);
        if (!controller) {
                print("irq: no controller found for IRQ %u\n", irq);
                ret = -ERROR_INVALID_VALUE;
                goto fail_controller;
        }

        descriptor = irq_to_descriptor(irq);
        if (descriptor) {
                print("irq: descriptor already created for IRQ %u\n", irq);
                ret = -ERROR_INVALID_VALUE;
                goto fail_descriptor;
        }

        ret = irq_controller_irq_group_get(controller, irq, &group, &group_idx);
        if (ret) {
                print("irq: could not get IRQ group for IRQ %u\n", irq);
                goto fail_irq_group;
        }

        descriptor = irq_descriptor_create(name, irq, handler, handler_private_data,
                                    flags, controller, affinity, group, group_idx);
        if (IS_ERR_PTR(descriptor)) {
                ret = PTR_ERR(descriptor);
                goto fail_descriptor_create;
        }

        irq_descriptor_pick_cpu(descriptor);

        ret = irq_configure_irq(descriptor);
        if (ret) {
                print("irq: could not configure IRQ %u\n", irq);
                goto fail_configure;
        }

        mutex_unlock(&irq_lock);
        return 0;

fail_configure:
        irq_descriptor_destroy(descriptor);
fail_descriptor_create:
fail_irq_group:
fail_descriptor:
fail_controller:
        mutex_unlock(&irq_lock);
        return ret;
}


int
irq_enable(unsigned int irq)
{
        int ret;
        struct irq_descriptor *irq_desc;

        mutex_lock(&irq_lock, false);
        irq_desc = irq_to_descriptor(irq);
        if (!irq_desc) {
                print("irq: unknown IRQ %u to be enabled\n", irq);
                ret = -ERROR_INVALID_VALUE;
                goto fail;
        }

        if ((ret = irq_controller_enable_irq(irq_desc))) {
                print("irq: controller could not enable IRQ %u\n", irq);
                ret = -ERROR_INVALID_VALUE;
                goto fail;
        }

        mutex_unlock(&irq_lock);
        return 0;

fail:
        mutex_unlock(&irq_lock);
        return ret;
}


int
irq_disable(unsigned int irq)
{       
        int ret;
        struct irq_descriptor *irq_desc;

        mutex_lock(&irq_lock, false);
        irq_desc = irq_to_descriptor(irq);
        if (!irq_desc) {
                print("irq: unknown IRQ %u to be disabled\n", irq);
                ret = -ERROR_INVALID_VALUE;
                goto fail;
        }

        if ((ret = irq_controller_disable_irq(irq_desc))) {
                print("irq: controller could not disable IRQ %u\n", irq);
                goto fail;
        }

        mutex_unlock(&irq_lock);
        return 0;

fail:
        mutex_unlock(&irq_lock);
        return ret;
}


int
irq_unregister(unsigned int irq)
{
        struct irq_descriptor *irq_desc;
        int ret;

        mutex_lock(&irq_lock, false);

        irq_desc = irq_to_descriptor(irq);
        if (!irq_desc) {
                print("irq: unknown IRQ %u to be unregistered\n", irq);
                ret = -ERROR_INVALID_VALUE;
                goto fail;
        }
        
        if ((ret = irq_controller_disable_irq(irq_desc))) {
                print("irq: controller could not disable IRQ %u\n", irq);
        }

        irq_detach_from_cpu(irq_desc);
        irq_descriptor_destroy(irq_desc);

        mutex_unlock(&irq_lock);

        return 0;

fail:
        mutex_unlock(&irq_lock);
        return ret;
}


void
irq_handle(unsigned int vec)
{
        struct cpu_irq_data *cpu_irq_data = cpu_get_irq_data();
        struct irq_descriptor *irq_desc;
        bool handled = false, edge;

        spinlock(&cpu_irq_data->lock);
        for_each_slist_entry(cpu_irq_data->irq_descs[vec], irq_desc_) {
                handled = true;
                irq_desc = slist_entry(irq_desc_, struct irq_descriptor, vec_entry);
                edge = (irq_desc->flags & IRQ_TRIGGER) == IRQ_TRIGGER_EDGE;

                if (edge) {
                        irq_controller_eoi(irq_desc);
                }

                irq_desc->handler(irq_desc->handler_private_data);

                if (!edge) {
                        irq_controller_ack(irq_desc);
                }
        }
        spinunlock(&cpu_irq_data->lock);

        if (!handled) {
                print("irq: unhandled IRQ vec %d on CPU %d\n", vec, cpu_get_id());
        }
}


void
irq_init(void)
{
        dlist_init(&irq_controllers);
        dlist_init(&irq_descriptors);
        cpuset_zero(&irq_cpus);
        mutex_init(&irq_lock);

        arch_irq_init();
}



void
irq_root_controller_set(struct irq_controller *root_controller)
{
        irq_root_controller = root_controller;
        if (irq_controller_init(irq_root_controller) < 0) {
                panic("irq: could not initialize IRQ root controller %s\n",
                      irq_root_controller->name);
        }
}


void
irq_cpu_init(void)
{
        mutex_lock(&irq_lock, false);
        cpuset_set(&irq_cpus, cpu_get_id());
        mutex_unlock(&irq_lock);
}


void
irq_cpu_deinit(void)
{
        // todo
}

