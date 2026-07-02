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
#include <cpu.h>
#include <task/task.h>
#include <lib/print.h>
#include <lib/string.h>


/*
 * Unlink a page from its freelist.
 */
static void
free_list_page_unlink(struct page *page)
{
        struct node *node = &nodes[page->node];
        struct memory_block *block = &node->memory_blocks[page->memblock];
        struct page **freelist = &block->free_lists[page->order];

        if (page->prev_page != PAGE_LIST_END) {
                page->prev_page->next_page = page->next_page;
        } else {
                *freelist = page->next_page;
        }

        if (page->next_page != PAGE_LIST_END) {
                page->next_page->prev_page = page->prev_page;
        }

        page->prev_page = PAGE_LIST_END;
        page->next_page = PAGE_LIST_END;
}


/*
 * Link a page to the head of its freelist.
 */
static void
free_list_page_link(struct page *page)
{
        struct node *node = &nodes[page->node];
        struct memory_block *block = &node->memory_blocks[page->memblock];
        struct page **freelist = &block->free_lists[page->order];

        page->prev_page = nullptr;
        page->next_page = *freelist;
        if (*freelist) {
                (*freelist)->prev_page = page;
        }
        *freelist = page; 
}


/*
 * Remove and return page from the front of the freelist of an order.
 */
static struct page *
acquire_top_free_list_page(struct memory_block *block, unsigned int order)
{
        struct page *page = block->free_lists[order];
        if (page == PAGE_LIST_END) {
                return nullptr;
        }

        free_list_page_unlink(page);
        page->type = PAGE_IN_USE;
        return page;
}


/*
 * Insert page to the front of its order's freelist.
 */
static void
release_page(struct page *page)
{
        page->type = PAGE_FREE;
        free_list_page_link(page);
}


/*
 * The buddy allocation routine.
 */
struct page *
pages_alloc_node(int node_id, unsigned int order, unsigned int flags)
{
retry:
        struct node *node = &nodes[node_id];
        struct memory_block *block = nullptr;
        size_t i;
        unsigned int requested_order = order;
        struct page *page = nullptr, *half_page;
        bool irq_flags;

        for (i = 0; i < CONFIG_MEMORY_BLOCKS_PER_NODE_MAX && !page; i++) {
                block = &node->memory_blocks[i];

                if (!block->valid) {
                        continue;
                }

                if (!memory_block_allocable(block) ||
                    ((flags & PAGES_ALLOC_NO_HOTPLUG) && !memory_block_allocable_no_hotplug(block))) {
                        continue;
                }

                spinlock_irq(&block->free_list_lock, &irq_flags);

                /* Maybe we have just coincided with an ongoing hotunplug request */
                if (!memory_block_allocable(block)) {
                        spinunlock_irq(&block->free_list_lock, &irq_flags);
                        continue;
                }

                for (order = requested_order; order < ORDERS + 1; order++) {
                        if ((page = acquire_top_free_list_page(block, order))) {
                                break;
                        }
                }

                if (page) {
                        while (order-- != requested_order) {
                                half_page = page + (1ULL << order);
                                half_page->order = order;
                                release_page(half_page);
                        }
                        
                        page->order = requested_order;

                        if (flags & PAGES_ALLOC_ZERO) {
                                memset(page_map(page), 0, PAGE_SIZE * (1ULL << requested_order));
                        }
                }

                spinunlock_irq(&block->free_list_lock, &irq_flags);
        }


        /// TODO: change this
        if (!page && (flags & PAGES_ALLOC_TRY_HARD)) {
                node_id = 0;
                flags &= ~PAGES_ALLOC_TRY_HARD;
                order = requested_order;
                goto retry;
        }

        return page;
}


struct page *
pages_alloc_task(struct task *task, unsigned int order, unsigned int flags)
{
        // todo: take into account the numa policy
        struct page *ret;
        for (size_t i = 0; i < nodes_count; i++) {
                ret = pages_alloc_node(i, order, flags);
                if (ret) return ret;
        }
        return nullptr;
}


struct page *
pages_alloc(unsigned int order, unsigned int flags)
{
        return pages_alloc_task(current_task(), order, flags);
}


void
pages_free(struct page *pages)
{
        struct node *node = &nodes[pages->node];
        struct memory_block *block = &node->memory_blocks[pages->memblock];
        struct page *contig_pages;
        pfn_t pages_pfn, contig_pages_pfn, block_start_pfn, block_end_pfn;
        size_t contig_pages_idx;
        unsigned int order = pages->order;
        bool irq_flags;

        block_start_pfn = block->start >> PAGE_SHIFT;
        block_end_pfn = block->end >> PAGE_SHIFT;

        spinlock_irq(&block->free_list_lock, &irq_flags);

        /*
         * Try to merge with upper or lower blocks, aligned on an
         * upper order boundary
         */
        for (; order < ORDERS; order++) {
                /*
                 * This XOR will give us a block after us, or before us.
                 * It is guaranteed this way that the merger of both
                 * will be aligned to the next order.
                 */

                pages_pfn = (pages - block->pages) + block_start_pfn;
                contig_pages_pfn = pages_pfn ^ (1ULL << order);
                if (contig_pages_pfn < block_start_pfn
                    || contig_pages_pfn >= block_end_pfn) {
                        break;
                }

                contig_pages_idx = contig_pages_pfn - block_start_pfn;

                contig_pages = &block->pages[contig_pages_idx];
                if (contig_pages->type != PAGE_FREE || contig_pages->order != order) {
                        break;
                }

                free_list_page_unlink(contig_pages);
                pages = min(pages, contig_pages);
                pages->order = order + 1;
        }

        release_page(pages);

        spinunlock_irq(&block->free_list_lock, &irq_flags);
}


/*
 * Constructs the buddy allocator for the given memory block.
 */
void
memory_block_init_allocator(struct memory_block *block, struct page *first_free_region)
{
        struct page *free_region = first_free_region, *next_free_region,
                        *tmp_region, *page, *prev_page,
                        *prev_page_list[ORDERS + 1];
        pfn_t free_region_pfn, free_region_end_pfn, block_start_pfn,
                inserted_region_start_pfn, inserted_region_end_pfn,
                inserted_region_top_pfn;
        size_t pages_inserted, free_region_pages;
        int order;
        bool irq_flags;
        

        block_start_pfn = phys_to_pfn(block->start);

        spinlock_irq(&block->free_list_lock, &irq_flags);

        for (order = 0; order < ORDERS + 1; order++) {
                prev_page_list[order] = block->free_lists[order];
        }

        /*
         * Iterate over all regions, and add to the block->free_lists[]
         * the block divisions.
         */
        while (free_region) {
                free_region_pfn = phys_to_pfn(page_to_phys(free_region));
                next_free_region = free_region->next_page;

                /*
                 * This loop will be executed for every memory region.
                 * Only one iteration will succeed. That iteration might end up
                 * creating new memory regions.
                 */
                for (order = ORDERS; order >= 0; order--) {
                        /*
                         * We might have a 2^order pages aligned zone, but
                         * not right at the beginning.
                         */
                        inserted_region_start_pfn = align_up(free_region_pfn, 1ULL << order);

                        free_region_pages = free_region->pages_count;
                        free_region_end_pfn = free_region_pfn + free_region_pages;

                        /*
                         * Skip order, if starting pfn is past the end
                         */
                        if (inserted_region_start_pfn >= free_region_end_pfn) {
                                continue;
                        }

                        /*
                         * Skip order, if ending pfn is past the end
                         */
                        if (inserted_region_start_pfn + (1ULL << order)
                            > free_region_end_pfn) {
                                continue;
                        }

                        /*
                         * Here, it is guaranteed that inserted_region_start_pfn
                         * describes a free zone, of size some multiple of
                         * 1 << order pages, aligned on a 1 << order page.
                         */

                        /*
                         * If this will be the first block on the freelist, set
                         * it as head, otherwise, chain previous block of pages
                         * to this one.
                         */
                        page = &block->pages[inserted_region_start_pfn - block_start_pfn];
                        prev_page = prev_page_list[order];
                        if (!prev_page) {
                                block->free_lists[order] = page;
                        }

                        /*
                         * Mark contiguous 2^order page blocks as free
                         * in the free list of this order
                         */
                        pages_inserted = 0;
                        inserted_region_end_pfn = inserted_region_start_pfn;
                        while (inserted_region_end_pfn + (1ULL << order)
                               <= free_region_end_pfn) {
                                page = &block->pages[inserted_region_end_pfn - block_start_pfn];

                                if (prev_page) {
                                        prev_page->next_page = page;
                                }

                                page->order = order;
                                page->next_page = PAGE_LIST_END;
                                page->prev_page = prev_page;

                                prev_page = page;
                                inserted_region_end_pfn += 1ULL << order;
                                pages_inserted += 1ULL << order;
                        }

                        prev_page_list[order] = prev_page;

                        inserted_region_top_pfn = min(inserted_region_end_pfn,
                                                      free_region_end_pfn);

                        print("mm: buddy inserted [%p-%p] pages %zu, granularity %u\n",
                                inserted_region_start_pfn << 12,
                                inserted_region_top_pfn << 12,
                                pages_inserted, order);

                        if (free_region_pages == pages_inserted) {
                                break;
                        }

                        /*
                         * So, there are either residual pages at the beginning
                         * of the memory region, or at the end, or actually both.
                         */
                        if (inserted_region_top_pfn != free_region_end_pfn) {
                                tmp_region = &block->pages[inserted_region_top_pfn - block_start_pfn];
                                tmp_region->pages_count = free_region_end_pfn
                                                    - inserted_region_top_pfn;
                                tmp_region->next_page = next_free_region;

                                if (inserted_region_start_pfn != free_region_pfn) {
                                        free_region->next_page = tmp_region;
                                } else {
                                        next_free_region = tmp_region;
                                }
                        }

                        if (inserted_region_start_pfn != free_region_pfn) {
                                free_region->pages_count = inserted_region_start_pfn
                                                    - free_region_pfn;
                                next_free_region = free_region;
                        }

                        break;
                }

                free_region = next_free_region;
        }

        spinunlock_irq(&block->free_list_lock, &irq_flags);
}

