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


#include <mm/mm.h>
#include <lib/print.h>
#include <lib/string.h>


/*
 * The memory map is the source of truth for present memory in the system.
 */
struct memmap_entry memmap_boot[CONFIG_MEMMAP_ENTRIES_MAX];
size_t memmap_count;
paddr_t memmap_floor_usable = UINT64_MAX;
paddr_t memmap_ceiling_usable = 0;


void
memmap_setup_limine(struct limine_memmap_response *limine_memmap)
{
        struct limine_memmap_entry *entry;
        size_t i, j;

        for (i = 0, j = 0; i < limine_memmap->entry_count; i++) {
                entry = limine_memmap->entries[i];

                /* Ignore memory map entries for any memory lower than 2MB */
                if (entry->base < 2 * 1024 * 1024) {
                        if (entry->base + entry->length < 2 * 1024 * 1024) {
                                continue;
                        }
                        memmap_boot[j].start = 2 * 1024 * 1024;
                } else {
                        memmap_boot[j].start = entry->base;
                }

                memmap_boot[j].end = entry->base + entry->length;

                switch (entry->type) {
                        case LIMINE_MEMMAP_USABLE:
                                memmap_boot[j].type = MEMMAP_ENTRY_FREE;
                                memmap_floor_usable = min(memmap_floor_usable,
                                                          memmap_boot[j].start);
                                memmap_ceiling_usable = memmap_boot[j].end;
                                break;
                        case LIMINE_MEMMAP_FRAMEBUFFER:
                                memmap_boot[j].type = MEMMAP_ENTRY_FRAMEBUFFER;
                                break;
                        case LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE:
                                memmap_boot[j].type = MEMMAP_ENTRY_RECLAIMABLE;
                                memmap_floor_usable = min(memmap_floor_usable,
                                                          memmap_boot[j].start);
                                memmap_ceiling_usable = memmap_boot[j].end;
                                break;
                        default:
                                memmap_boot[j].type = MEMMAP_ENTRY_RESERVED;
                                break;
                }

                nodeset_zero(&memmap_boot[j].nodeset_inserted);
                nodeset_zero(&memmap_boot[j].nodeset_initialized);
                j++;
                memmap_count = j;
        }
}


static const char *
memmap_entry_type_str(enum memmap_entry_type type)
{
        switch (type) {
                case MEMMAP_ENTRY_FREE:
                        return "Free";
                case MEMMAP_ENTRY_RECLAIMABLE:
                        return "Reclaimable";
                case MEMMAP_ENTRY_RESERVED:
                        return "Reserved";
                case MEMMAP_ENTRY_FRAMEBUFFER:
                        return "Framebuffer";
                case MEMMAP_ENTRY_FREE_HUGEPAGE:
                        return "Free (Huge page)";
                default:
                        return "Unknown";
        }
}


void
memmap_print(void)
{
        struct memmap_entry *entry;
        size_t i;

        for (i = 0; i < memmap_count; i++) {
                entry = &memmap_boot[i];
                print("memmap: [%#018lx-%#018lx]: %s\n",
                        entry->start, entry->end,
                        memmap_entry_type_str(entry->type));
        }
}


bool
memmap_find_free_space(paddr_t start, paddr_t end, size_t len, paddr_t *out)
{
        size_t i;
        struct memmap_entry *entry;
        paddr_t addr;

        for (i = 0; i < memmap_count; i++) {
                entry = &memmap_boot[i];

                if (entry->type != MEMMAP_ENTRY_FREE) {
                        continue;
                }

                if (entry->end < start) {
                        continue;
                }

                if (entry->start >= end) {
                        break;
                }

                addr = max(entry->start, start);
                if (addr + len <= min(entry->end, end)) {
                        *out = addr;
                        return true;
                }
        }

        return false;
}


void
memmap_reclaim(void)
{
        struct memmap_entry *entry;
        size_t i;

        print("memmap: marking reclaimable regions as free\n");

        for (i = 0; i < memmap_count; i++) {
                entry = &memmap_boot[i];
                if (entry->type == MEMMAP_ENTRY_RECLAIMABLE) {
                        entry->type = MEMMAP_ENTRY_FREE;
                }
        }
}


bool
memmap_shift_right(size_t i)
{
        size_t j;

        if (memmap_count + 1 > CONFIG_MEMMAP_ENTRIES_MAX) {
                print("mm: cannot shift right memory map (increase amount of "
                      "memory map entries)\n");
                return false;
        }

        /* We have to copy backwards. */
        for (j = memmap_count; j > i; j--) {
                memmap_boot[j] = memmap_boot[j - 1];
        }

        memmap_count++;

        return true;
}

