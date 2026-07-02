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
#include <lib/lists.h>
#include <lib/spinlock.h>
#include <lib/print.h>



static spinlock_t huge_pages_lock = SPINLOCK_INIT;
static struct dlist_node huge_pages_list;
static size_t huge_pages_count;


/*
 * Inserts a huge page into the huge page freelist.
 * This function is meant to be called by the node range insertion function,
 * where the memory map entries are iterated to create memory blocks.
 */
void
huge_page_insert(int node_id, paddr_t paddr)
{
        bool irq_flags;
        struct huge_page *huge_page;

        print("mm: registering huge page [%p-%p] node id %d\n",
                paddr, paddr + HUGE_PAGE_SIZE, node_id);

        huge_page = phys_map(paddr);
        huge_page->node_id = node_id;

        spinlock_irq(&huge_pages_lock, &irq_flags);
        dlist_add_tail(&huge_pages_list, &huge_page->entry);
        spinunlock_irq(&huge_pages_lock, &irq_flags);
}


/*
 * Based on the memory map free entries, creates memory map entries
 * of size HUGE_PAGE_SIZE.
 */
void
huge_page_memmap_carveout(void)
{
        size_t i, size;
        struct memmap_entry *entry, *huge_entry;
        paddr_t start, end;

        /*
         * The head entry is the memory map entry from which we create
         * huge pages.
         * The tail entry is the remainder between the end of the huge
         * page, and the end of the origin entry.
         * 
         * ===================================================================
         * |    head    |    huge page 1    |    huge page 2    |    tail    |
         * ===================================================================
         */

        bool update_head_entry, create_tail_entry;
        paddr_t head_start, head_end;

        if (!arch_huge_pages_available()) {
                return;
        }

        for (i = 0; i < memmap_count; i++) {
                entry = &memmap_boot[i];

                if (entry->type != MEMMAP_ENTRY_FREE) {
                        continue;
                }

                head_start = entry->start;
                head_end   = entry->end;

                start = align_up(head_start, HUGE_PAGE_SIZE);
                end   = align_down(head_end, HUGE_PAGE_SIZE);

                if (start >= end) {
                        continue;
                }

                size = end - start;

                update_head_entry = true;

                /* Create a memory map entry for each huge page */
                while (size && huge_pages_count < CONFIG_HUGE_PAGES_MAX) {
                        if (update_head_entry) {
                                if (head_start != start) {
                                        /*
                                         * There is a small remainder left
                                         * in the head. We have to keep the
                                         * head entry.
                                         */

                                        if (!memmap_shift_right(i + 1)) {
                                                break;
                                        }

                                        entry->end = start;
                                } else {
                                        /*
                                         * Overwrite the head entry. Decrement
                                         * i, since it will be inmediatly
                                         * incremented.
                                         */
                                        i--;
                                }

                                update_head_entry = false;
                        } else {
                                /* Make place for the next entry. */
                                if (!memmap_shift_right(i + 1)) {
                                        break;
                                }
                        }

                        i++;
                        huge_entry = &memmap_boot[i];

                        huge_entry->start = start;
                        huge_entry->end = start + HUGE_PAGE_SIZE;
                        huge_entry->mapped = false;
                        nodeset_zero(&huge_entry->nodeset_initialized);
                        nodeset_zero(&huge_entry->nodeset_inserted);

                        if (arch_physical_address_range_can_be_huge_page(start)) {
                                huge_entry->type = MEMMAP_ENTRY_FREE_HUGEPAGE;
                                print("mm: huge page carved out [%p-%p]\n",
                                       huge_entry->start, huge_entry->end);
                        } else {
                                huge_entry->type = MEMMAP_ENTRY_FREE;
                        }

                        size  -= HUGE_PAGE_SIZE;
                        start += HUGE_PAGE_SIZE;
                }

                create_tail_entry = start != head_end;
                if (create_tail_entry) {
                        if (!memmap_shift_right(i + 1)) {
                                print("mm: could not shift memory map, memory "
                                      "[%p-%p] is lost\n", start, head_end);
                                break;
                        }

                        i++;
                        entry = &memmap_boot[i];

                        entry->start = start;
                        entry->end = head_end;
                        entry->type = MEMMAP_ENTRY_FREE;
                        entry->mapped = false;
                        nodeset_zero(&entry->nodeset_inserted);
                        nodeset_zero(&entry->nodeset_initialized);
                }
        }
}


void
huge_page_init(void)
{
        dlist_init(&huge_pages_list);
}

