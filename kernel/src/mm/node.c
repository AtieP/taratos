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


#include <panic.h>
#include <mm/mm.h>
#include <lib/print.h>


struct node nodes[CONFIG_NODES_MAX];
size_t nodes_count;
nodeset_t nodeset_present;
nodeset_t nodeset_online;
nodeset_t nodeset_persistent;


/*
 * Registers a new node within the memory manager.
 */
void
node_init(int node_id, u32 node_hw_id)
{
        struct node *node = &nodes[node_id];
        if (node_id >= CONFIG_NODES_MAX) {
                panic("mm: could not initialize node %u.\n"
                      "    Please, increase CONFIG_NODES_MAX (%u).\n",
                      node_id, CONFIG_NODES_MAX);
        }

        node->id = node_id;
        node->hw_id = node_hw_id;

        if ((unsigned) node_id >= nodes_count) {
                nodes_count = node_id + 1;
        }

        nodeset_set(&nodeset_present, node_id);
}


/*
 * Registers a memory block of a node.
 */
static void
node_insert_memory_block(int node_id, paddr_t start, paddr_t end, unsigned int flags)
{
        size_t i, j;
        struct memory_block *block;
        struct node *node = &nodes[node_id];

        for (i = 0; i < CONFIG_MEMORY_BLOCKS_PER_NODE_MAX; i++) {
                block = &node->memory_blocks[i];
                if (!block->valid) {
                        print("mm: inserted node %d memory block [%p-%p]\n",
                                node_id, start, end);
                        block->valid = true;
                        block->start = start;
                        block->end = end;
                        block->flags = flags;
                        block->pages = nullptr;
                        block->pages_count = 0;
                        block->pages_array_size = 0;
                        for (j = 0; j < ORDERS + 1; j++) {
                                block->free_lists[j] = PAGE_LIST_END;
                        }
                        spinlock_init(&block->free_list_lock);
                        if (!(flags & MEMORY_BLOCK_HOTPLUGGABLE)) {
                                nodeset_set(&nodeset_persistent, node_id);
                        }
                        return;
                }
        }

        print("mm: could not insert memory block [%p-%p] on node %d "
              "(please, increase CONFIG_MEMORY_BLOCKS_PER_NODE_MAX)\n");
}


/*
 * Inserts the physical address range @start - @end claimed by the memory node
 * @node_id. Based on the memory map, appropiate memory blocks will be created
 * for the node.
 * This function is idempotent for the same values of @node_id, @start and @end.
 */
void
node_insert_range(int node_id, paddr_t start, paddr_t end, unsigned int flags)
{
        /*
         * I am not going to guard against the pathological case of having
         * multiple ranges of a node spanned inside a single memory map entry.
         * However, it is possible to have multiple node ranges spanned inside
         * the same memory map entry, and that is taken into account here.
         */

        size_t i;
        struct memmap_entry *entry;
        paddr_t block_start = 0, block_end = 0;
        size_t gap_size;
        bool gap = false;

        /*
         * Given the range @start - @end, create memory blocks,
         * with as much as contiguous memory possible.
         * If the gap between usable memory ranges is too big,
         * then consider creating a new memory block.
         */

        print("mm: registered node %d range [%p-%p] flags: %s %s %s\n", node_id, start, end,
                flags & MEMORY_BLOCK_PRESENT ? "Present" : "Non-present",
                flags & MEMORY_BLOCK_HOTPLUGGABLE ? "Hotpluggable" : "Non-hotpluggable",
                flags & MEMORY_BLOCK_NV ? "Non-volatile memory" : "");

        for (i = 0; i < memmap_count; i++) {
                entry = &memmap_boot[i];

                /* Make sure the memory map entry is in range */
                if (entry->end < start) {
                        continue;
                } else if (entry->start >= end) {
                        break;
                }

                /* Do not process memory map ranges recognized by us */
                if (nodeset_test(&entry->nodeset_inserted, node_id)) {
                        if (block_start != 0) {
                                gap = true;
                        }
                        continue;
                }

                nodeset_set(&entry->nodeset_inserted, node_id);

                /*
                 * If we stumble upon a reserved range, and we have already
                 * started accounting for a free range, take note of the gap.
                 * If we find a huge page entry, then we can finally insert
                 * it into the list of huge pages, since we now know what
                 * node it belongs to, after it has been carved out from
                 * the memory map.
                 */
                if (entry->type != MEMMAP_ENTRY_FREE && entry->type != MEMMAP_ENTRY_RECLAIMABLE) {
                        if (entry->type == MEMMAP_ENTRY_FREE_HUGEPAGE) {
                                huge_page_insert(node_id, entry->start);
                                entry->type = MEMMAP_ENTRY_RESERVED_HUGEPAGE;
                        }

                        if (block_start != 0) {
                                gap = true;
                        }

                        continue;
                }

                /*
                 * If there is a gap and it is too big, insert whatever memory
                 * is before that as free.
                 */
                if (gap) {
                        gap_size = entry->start - block_end;
                        if (gap_size >= CONFIG_MEMORY_BLOCK_RESERVED_GAP_MAX) {
                                node_insert_memory_block(node_id, block_start, block_end, flags);
                                block_start = 0;
                                gap = false;
                        }
                }

                if (!block_start) {
                        block_start = max(start, entry->start);
                }

                block_end = min(end, entry->end);
        }

        if (block_start) {
                node_insert_memory_block(node_id, block_start, block_end, flags);
        }
}


/*
 * Marks the pages of the memory regions of the memory block as free or reserved,
 * according to the memory map, and then initializes the allocator on the free
 * memory regions. Can be called multiple times, if new memory map entries are
 * added.
 */
static void
memory_block_init_regions(int node_id, struct memory_block *block)
{
        struct memmap_entry *memmap_entry;
        size_t i, pages_idx;
        pfn_t free_pfn_start, free_pfn_end, pfn, pages_array_pfn_start,
              pages_array_pfn_end, block_start_pfn, last_free_region_pfn;

        bool first_free_page_in_region, last_free_region_updated;
        struct page *first_free_region, *last_free_region;

        pages_array_pfn_start = phys_to_pfn(phys_rvmap(block->pages));
        pages_array_pfn_end = pages_array_pfn_start + block->pages_array_size / PAGE_SIZE; 
        block_start_pfn = phys_to_pfn(block->start);

        first_free_region = nullptr;
        last_free_region = nullptr;
        last_free_region_updated = false;

        /*
         * For each memory map entry that is:
         *  - within the bounds of the memory block
         *  - is free
         *  - has not been claimed in previous invocations of memory_init_block_regions,
         *    for this node.
         * generate a linked list of free pages, and afterwards in memory_block_init_allocator,
         * initialize the buddy allocator with this linked list.
         */
        for (i = 0; i < memmap_count; i++) {
                memmap_entry = &memmap_boot[i];

                if (memmap_entry->type != MEMMAP_ENTRY_FREE
                    || nodeset_test(&memmap_entry->nodeset_initialized, node_id)) {
                        continue;
                }

                if (memmap_entry->end < block->start) {
                        continue;
                }

                if (memmap_entry->start >= block->end) {
                        break;
                }

                /* Mark memory map entry as initialized for this memory node */
                nodeset_set(&memmap_entry->nodeset_initialized, node_id);

                free_pfn_start = max(memmap_entry->start, block->start) / PAGE_SIZE;
                free_pfn_end = min(memmap_entry->end, block->end) / PAGE_SIZE;
                
                print("mm: inserting node %d free memory [%p-%p]\n",
                        node_id, free_pfn_start * PAGE_SIZE, free_pfn_end * PAGE_SIZE);

                first_free_page_in_region = true;

                for (pfn = free_pfn_start; pfn < free_pfn_end; pfn++) {
                        /* Is the current pfn referencing the pages array? */
                        if (pages_array_pfn_start <= pfn && pfn < pages_array_pfn_end) {
                                /*
                                 * The next pfn, as long as it does not fall
                                 * inside this reserved range, will be a "head"
                                 * page, containing the amount of contiguous
                                 * free pages and a pointer to the next
                                 * "head" page
                                 */
                                first_free_page_in_region = true;

                                /*
                                 * If there is a previous "head" page, and
                                 * has not been updated, write the amount of
                                 * contiguous pages it has
                                 */
                                if (last_free_region && !last_free_region_updated) {
                                        last_free_region->pages_count =
                                                pages_array_pfn_start - last_free_region_pfn;
                                        last_free_region_updated = true;
                                }

                                continue;
                        }

                        /* Mark this page as available */
                        pages_idx = pfn - block_start_pfn;
                        block->pages[pages_idx].type = PAGE_FREE;

                        /* Is this a "head" page? */
                        if (first_free_page_in_region) {
                                /*
                                 * Mark if this is the first "head" page in this
                                 * memory block
                                 */
                                if (!first_free_region) {
                                        first_free_region = &block->pages[pages_idx];
                                }

                                /*
                                 * Point the previous "head" page to us
                                 */
                                if (last_free_region) {
                                        last_free_region->next_page = &block->pages[pages_idx];
                                }

                                /*
                                 * Now, we are the previous "head" page, and
                                 * we will be useful when this loop ends,
                                 * or we fall into the pages array hole.
                                 */
                                last_free_region = &block->pages[pages_idx];
                                last_free_region->pages_count = 0;
                                last_free_region->next_page = PAGE_LIST_END;
                                last_free_region_pfn = pfn;
                                last_free_region_updated = false;

                                first_free_page_in_region = false;
                        }
                }

                /* We have iterated until the end, update current "head" page */
                if (last_free_region && !last_free_region_updated) {
                        last_free_region->pages_count = pfn - last_free_region_pfn;
                        last_free_region_updated = true;
                }
        }

        memory_block_init_allocator(block, first_free_region);
}


/*
 * Allocates the pages descriptors array for a memory block. Returns false
 * if the block should be ignored.
 */
static bool
memory_block_allocate_pages_descriptors(int node_id, struct memory_block *block)
{
        size_t i, pages_count, pages_array_size;
        paddr_t pages_paddr;
        struct page *pages;

        pages_count = (block->end - block->start) / PAGE_SIZE;
        pages_array_size = align_up(pages_count * sizeof(struct page),
                                        PAGE_SIZE);

        if (!memmap_find_free_space(block->start, block->end,
                                    pages_array_size, &pages_paddr)) {
                /*
                 * If we were not able to allocate memory for storing the
                 * pages of a memory block entirely located below the
                 * 2 MB mark, just ignore it, like in the memory map.
                 */
                if (block->end < 2 * 1024 * 1024) {
                        block->pages = nullptr;
                        block->pages_count = 0;
                        block->pages_array_size = 0;
                        return false;
                }

                print("mm: could not allocate %lu bytes of page descriptors "
                        "array for node %u block [%#018lx-%#018lx]\n",
                        pages_array_size, node_id, block->start, block->end);
                return false;
        }

        pages = phys_map(pages_paddr);

        print("mm: allocated node %d memory block [%p-%p] page array at [%p-%p]\n",
                node_id, block->start, block->end,
                pages_paddr, pages_paddr + pages_array_size);

        block->pages = pages;
        block->pages_count = pages_count;
        block->pages_array_size = pages_array_size;

        for (i = 0; i < pages_count; i++) {
                pages[i].type = PAGE_RESERVED;
                pages[i].node = node_id;
                pages[i].memblock = block - nodes[node_id].memory_blocks;
                pages[i].next_page = PAGE_LIST_END;
                pages[i].prev_page = PAGE_LIST_END;
        }

        for (i = pfn_to_phys(pages_paddr - block->start); i < pages_array_size / PAGE_SIZE; i++) {
                pages[i].type = PAGE_IN_USE;
        }

        return true;
}


/*
 * Allocates the pages array for each memory block, in their respective memory block,
 * and initializes the free lists.  Can be called multiple times, if new memory map
 * entries are added. 
 */
void
node_init_memory_blocks(int node_id)
{
        struct node *node = &nodes[node_id];
        struct memory_block *block;
        size_t i;

        for (i = 0; i < CONFIG_MEMORY_BLOCKS_PER_NODE_MAX; i++) {
                block = &node->memory_blocks[i];

                if (!block->valid) {
                        continue;
                }

                if (!(volatile_read(block->flags) & MEMORY_BLOCK_PRESENT)) {
                        continue;
                }

                if (!block->pages) {
                        if (!memory_block_allocate_pages_descriptors(node_id, block)) {
                                continue;
                        }
                }

                memory_block_init_regions(node_id, block);
                volatile_write(block->flags, volatile_read(block->flags) | MEMORY_BLOCK_INITIALIZED);
                nodeset_set(&nodeset_online, node_id);
        }
}


void
nodes_init_memory_blocks(void)
{
        for_each_node_in_nodeset(&nodeset_present, node) {
                node_init_memory_blocks(node);
        }
}

