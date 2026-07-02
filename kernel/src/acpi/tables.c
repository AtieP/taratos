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

#include <lib/defs.h>
#include <lib/print.h>
#include <lib/string.h>
#include <panic.h>

#include <mm/mm.h>

#include <uacpi/acpi.h>


static struct acpi_xsdt *xsdt;
static struct acpi_rsdt *rsdt;
static size_t xsdt_len;
static size_t rsdt_len;
void *acpi_rsdp;


#define acpi_table_iter_template_impl(table_struct, ret, default_ret, name, fn, ...) \
static ret                                                              \
acpi_table_ ## table_struct ## _ ## name ( __VA_ARGS__ )                \
{                                                                       \
        size_t i;                                                       \
        struct acpi_sdt_hdr *table;                                     \
                                                                        \
        for (i = 0; i < (table_struct->hdr.length                       \
                        - sizeof(*table_struct)                         \
                        ) / sizeof(table_struct->entries[0]); i++) {    \
                table = phys_map((u64) table_struct->entries[i]);       \
                fn                                                      \
        }                                                               \
                                                                        \
        return default_ret;                                             \
}

#define acpi_table_iter_template(ret, default_ret, name, fn, ...)                       \
        acpi_table_iter_template_impl(rsdt, ret, default_ret, name, fn, ##__VA_ARGS__)  \
        acpi_table_iter_template_impl(xsdt, ret, default_ret, name, fn, ##__VA_ARGS__)


acpi_table_iter_template(void *, nullptr, get, {
        if (!strncmp(table->signature, signature, 4)) {
                        return table;
                }
        },
        const char *signature)
acpi_table_iter_template(void,, map, {
        /*
         * We've got a chicken-and-egg problem: in order to map the table,
         * we need to get its length, which must be mapped at the same time.
         * Map just a single page, and then again with the full size.
         */
        if (kernel_address_space_map_mem(
                align_down((vaddr_t) table, PAGE_SIZE),
                align_up((vaddr_t) table + 1, PAGE_SIZE),
                align_down((paddr_t) phys_rvmap(table), PAGE_SIZE),
                align_up((vaddr_t) phys_rvmap(table) + 1, PAGE_SIZE),
                AS_REGION_READ
        ) < 0) {
                panic("acpi: could not map ACPI tables\n");
        }

        if (kernel_address_space_map_mem(
                align_down((vaddr_t) table, PAGE_SIZE),
                align_up((vaddr_t) table + table->length, PAGE_SIZE),
                align_down((paddr_t) phys_rvmap(table), PAGE_SIZE),
                align_up((vaddr_t) phys_rvmap(table) + table->length, PAGE_SIZE),
                AS_REGION_READ
        ) < 0) {
                panic("acpi: could not map ACPI table %.4s\n", table->signature);
        }
        },
        void)


void *
acpi_table_get(const char *signature)
{
        if (xsdt) {
                return acpi_table_xsdt_get(signature);
        } else {
                return acpi_table_rsdt_get(signature);
        }
}


static int
acpi_rsdt_check(void)
{
        if (strncmp(rsdt->hdr.signature, ACPI_RSDT_SIGNATURE, 4)) {
                return -ERROR_INVALID_VALUE;
        }

        return 0;
}


static int
acpi_xsdt_check(void)
{
        if (strncmp(xsdt->hdr.signature, ACPI_XSDT_SIGNATURE, 4)) {
                return -ERROR_INVALID_VALUE;
        }

        return 0;
}


void
acpi_rsdp_set(struct acpi_rsdp *rsdp)
{
        int check;

        acpi_rsdp = rsdp;

        if (strncmp(rsdp->signature, "RSD PTR ",
                    sizeof(rsdp->signature))) {
                panic("acpi: invalid RSDP signature\n");
        }

        print("acpi: OEM %.*s revision %d\n", sizeof(rsdp->oemid),
               rsdp->oemid, rsdp->revision);

        if (rsdp->revision < 2 || rsdp->length < 24 || !rsdp->xsdt_addr) {
                rsdt = phys_map((u64) rsdp->rsdt_addr);
                rsdt_len = rsdt->hdr.length;
                check = acpi_rsdt_check();
        } else {
                xsdt = phys_map(rsdp->xsdt_addr);
                xsdt_len = xsdt->hdr.length;
                check = acpi_xsdt_check();
        }
        
        if (check < 0) {
                panic("acpi: invalid signature for %s\n",
                      xsdt ? "XSDT" : "RSDT");
        }
}


void
acpi_table_entry_headers_iter(void *entries, size_t entries_len, unsigned int type,
                              void (*callback)(void *, void *), void *private_data)
{
        struct acpi_entry_hdr *entry;
        size_t i;

        for (i = 0; i < entries_len; i += entry->length) {
                entry = (void *) entries + i;

                if (entry->type != type) {
                        continue;
                }

                callback(entry, private_data);
        }
}


int
acpi_madt_entries_iter(unsigned int type, void (*callback)(void *, void *), void *private_data)
{
        struct acpi_madt *madt = acpi_table_get(ACPI_MADT_SIGNATURE);
        void *madt_entries;
        size_t madt_entries_len;
        if (!madt) {
                return -ERROR_INVALID_VALUE;
        }

        madt_entries = (void *) madt + sizeof(struct acpi_madt);
        madt_entries_len = madt->hdr.length - sizeof(struct acpi_madt);

        acpi_table_entry_headers_iter(madt_entries, madt_entries_len,
                                      type, callback, private_data);
        return 0;
}


struct irq_iso_data {
        bool overriden;
        unsigned int irq_source, irq_gsi;
};


static void
acpi_madt_irq_iso_cb(void *ent, void *private_data)
{
        struct acpi_madt_interrupt_source_override *iso = ent;
        struct irq_iso_data *data = private_data;

        if (data->overriden) {
                return;
        }

        if (iso->source == data->irq_source) {
                data->overriden = true;
                data->irq_gsi = iso->gsi;
        }
}



unsigned int
acpi_madt_irq_iso(unsigned int irq)
{
        struct irq_iso_data data;
        data.overriden = false;
        data.irq_source = irq;

        acpi_madt_entries_iter(ACPI_MADT_ENTRY_TYPE_INTERRUPT_SOURCE_OVERRIDE,
                               acpi_madt_irq_iso_cb, &data);

        if (data.overriden) {
                return data.irq_gsi;
        } else {
                return irq;
        }
}


void
acpi_tables_map(void)
{
        if (xsdt) {
                if (kernel_address_space_map_mem(
                        align_down((vaddr_t) xsdt, PAGE_SIZE),
                        align_up((vaddr_t) xsdt + xsdt_len, PAGE_SIZE),
                        align_down((paddr_t) phys_rvmap(xsdt), PAGE_SIZE),
                        align_up((vaddr_t) phys_rvmap(xsdt) + xsdt_len, PAGE_SIZE),
                        AS_REGION_READ) < 0) {
                        panic("acpi: could not map XSDT\n");
                }
                acpi_table_xsdt_map();
        } else {
                if (kernel_address_space_map_mem(
                        align_down((vaddr_t) rsdt, PAGE_SIZE),
                        align_up((vaddr_t) rsdt + rsdt_len, PAGE_SIZE),
                        align_down((paddr_t) phys_rvmap(rsdt), PAGE_SIZE),
                        align_up((vaddr_t) phys_rvmap(rsdt) + rsdt_len, PAGE_SIZE),
                        AS_REGION_READ) < 0) {
                        panic("acpi: could not map RSDT\n");
                }

                acpi_table_rsdt_map();
        }
}

