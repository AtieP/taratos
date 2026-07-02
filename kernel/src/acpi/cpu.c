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
#include <cpu.h>
#include <panic.h>
#include <config.h>
#include <lib/print.h>


static void
cpu_setup_early_cpu_add(u32 apic_id, u32 acpi_uid, int flags)
{
        static unsigned int cpu_id = 0;
        bool hotpluggable = false;

        if (cpu_id >= CONFIG_CPUS_MAX) {
                panic("acpi: could not insert cpu with APIC ID %u, ID %u.\n"
                      "      Please, increment CONFIG_CPUS_MAX (%u).\n",
                      apic_id, cpu_id, CONFIG_CPUS_MAX);
        }

        cpu_id_hw_id_map[cpu_id] = apic_id;
        cpu_id_acpi_uid_map[cpu_id] = acpi_uid;

        cpuset_set(&cpus_present, cpu_id);

        /* There is an Online Capable bit, which no one sets... Assume non-enabled
         * CPUs to be hotpluggable, until we discover if this is true when we load
         * the AML namespace */
        if (flags & ACPI_PIC_ENABLED) {
                cpuset_set(&cpus_enabled, cpu_id);
        } else {
                hotpluggable = true;    /* We will discover later if the CPUS are plugged in. */
        }

        print("acpi: CPU detected%s, APIC ID %u, assigning ID %u\n",
                hotpluggable ? " (hotpluggable)" : "", apic_id, cpu_id);
        cpu_id++;
        cpus_count++;
}


static void
cpu_setup_early_cpu_add_lapic(void *ent, void *private_data)
{
        (void) private_data;
        struct acpi_madt_lapic *lapic = ent;
        cpu_setup_early_cpu_add(lapic->id, lapic->uid, lapic->flags);
}


static void
cpu_setup_early_cpu_add_x2apic(void *ent, void *private_data)
{
        (void) private_data;
        struct acpi_madt_x2apic *lapic = ent;
        cpu_setup_early_cpu_add(lapic->id, lapic->uid, lapic->flags);
}


static void
cpu_setup_early_cpu_node_set(u32 hw_cpu_id, u32 hw_node_id)
{
        struct cpu **cpu = cpu_get_by_hw_id(hw_cpu_id);
        struct node *node = node_get_by_hw_id(hw_node_id);

        if (!cpu || !node) {
                print("acpi: warning: invalid proximity for APIC ID %u, proximity "
                      "node %u\n", hw_cpu_id, hw_node_id);
                return;
        }

        cpu_data_alloc(cpu - cpus, node->id);
        print("acpi: CPU %u proximity %u\n", (*cpu)->id, node->id);
}


static void
cpu_setup_early_cpu_node_set_lapic(void *ent, void *private_data)
{
        (void) private_data;
        struct acpi_srat_processor_affinity *entry = ent;
        unsigned int node;

        if (!(entry->flags & ACPI_SRAT_PROCESSOR_ENABLED)) {
                return;
        }

        node = ((u32) entry->proximity_domain_high[2] << 24)
                | ((u32) entry->proximity_domain_high[1] << 16)
                | ((u32) entry->proximity_domain_high[0] << 8)
                | entry->proximity_domain_low;
        cpu_setup_early_cpu_node_set(entry->id, node);
}


static void
cpu_setup_early_cpu_node_set_x2apic(void *ent, void *private_data)
{
        (void) private_data;
        struct acpi_srat_x2apic_affinity *entry = ent;

        if (!(entry->flags & ACPI_SRAT_PROCESSOR_ENABLED)) {
                return;
        }

        cpu_setup_early_cpu_node_set(entry->id, entry->proximity_domain);
}


void
acpi_cpu_setup_early(void)
{
        struct acpi_madt *madt = acpi_table_get(ACPI_MADT_SIGNATURE);
        struct acpi_srat *srat = acpi_table_get(ACPI_SRAT_SIGNATURE);
        void *madt_entries = (void *) madt + sizeof(*madt),
             *srat_entries = (void *) srat + sizeof(*srat);
        size_t madt_entries_len, srat_entries_len;

        if (!madt) {
                panic("acpi: APIC (MADT) table not found\n");
        }

        madt_entries_len = madt->hdr.length - sizeof(*madt);
        acpi_table_entry_headers_iter(madt_entries, madt_entries_len,
                ACPI_MADT_ENTRY_TYPE_LAPIC, cpu_setup_early_cpu_add_lapic,
                nullptr);
        acpi_table_entry_headers_iter(madt_entries, madt_entries_len,
                ACPI_MADT_ENTRY_TYPE_LOCAL_X2APIC, cpu_setup_early_cpu_add_x2apic,
                nullptr);

        if (srat) {
                srat_entries_len = srat->hdr.length - sizeof(*srat);
                acpi_table_entry_headers_iter(srat_entries, srat_entries_len,
                        ACPI_SRAT_ENTRY_TYPE_PROCESSOR_AFFINITY,
                        cpu_setup_early_cpu_node_set_lapic, nullptr);
                acpi_table_entry_headers_iter(srat_entries, srat_entries_len,
                        ACPI_SRAT_ENTRY_TYPE_X2APIC_AFFINITY,
                        cpu_setup_early_cpu_node_set_x2apic, nullptr);
        }

        /* The MADT data marks CPUs as present, the SRAT iteration allocates their data */
        for_each_cpu_present(c) {
                if (!cpus[c]) {
                        print("acpi: no memory affinity for CPU %u, setting to "
                              "node 0\n", c);
                        cpu_data_alloc(c, 0);
                }
        }
}