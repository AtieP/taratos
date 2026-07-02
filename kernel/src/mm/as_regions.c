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


#include <lib/defs.h>
#include <mm/mm.h>
#include <panic.h>
#include <arch.h>
#include <lib/print.h>
#include <task/task.h>


struct address_space kernel_address_space;


extern sym_t _kernel_text_start;
extern sym_t _kernel_text_end;
extern sym_t _kernel_rodata_start;
extern sym_t _kernel_rodata_end;
extern sym_t _kernel_data_start;
extern sym_t _kernel_data_end;


static inline int
region_cmp(struct bst_node *l, struct bst_node *r)
{
        struct address_space_region *rl = bst_entry(l, struct address_space_region, node),
                                    *rr = bst_entry(r, struct address_space_region, node);
        if (rl->vstart < rr->vstart) {
                return -1;
        } else if (rl->vstart == rr->vstart) {
                return 0;
        } else {
                return 1;
        }
}


static struct address_space_region *
region_alloc(struct address_space *as, unsigned int type, vaddr_t vstart, vaddr_t vend, unsigned int flags)
{
        struct address_space_region *region = malloc(sizeof(struct address_space_region),
                                                     OBJECT_ALLOC_ZERO);
        if (!region) {
                return ERR_PTR(-ERROR_OUT_OF_MEMORY);
        }

        region->type = type;
        region->flags = flags;
        region->vstart = vstart;
        region->vend = vend;
        region->as = as;

        return region;
}


static void
region_free(struct address_space_region *reg)
{
        free(reg);
}


/*
 * Returns an address space region whose virtual range is contained between
 * @vstart and @vend.
 */
static struct address_space_region *
region_find_overlapping(struct address_space *as, vaddr_t vstart, vaddr_t vend)
{
        struct address_space_region *reg;
        struct bst_node *node = as->regions;

        while (node) {
                reg = bst_entry(node, struct address_space_region, node);
                if (max(reg->vstart, vstart) < min(reg->vend, vend)) {
                        return reg;
                }

                if (vstart < reg->vstart) {
                        node = reg->node.left;
                } else {
                        node = reg->node.right;
                }
        }

        return nullptr;
}


struct address_space_region *
address_space_region_find(struct address_space *as, vaddr_t vaddr)
{
        struct address_space_region *reg;
        struct bst_node *node = as->regions;

        while (node) {
                reg = bst_entry(node, struct address_space_region, node);

                if (reg->vstart <= vaddr && vaddr < reg->vend) {
                        return reg;
                }

                if (vaddr < reg->vstart) {
                        node = reg->node.left;
                } else {
                        node = reg->node.right;
                }
        }

        return nullptr;
}


static int
region_unmap_mem(struct task *task, struct address_space_region *region, vaddr_t vstart, vaddr_t vend)
{
        return arch_address_space_region_mem_unmap(task, region, vstart, vend);
}


static int
region_unmap_anon(struct task *task, struct address_space_region *region, vaddr_t vstart, vaddr_t vend)
{
        return -ERROR_UNIMPLEMENTED;
}


static int
region_unmap_file(struct task *task, struct address_space_region *region, vaddr_t vstart, vaddr_t vend)
{
        return -ERROR_UNIMPLEMENTED;
}


/*
 * Unmaps the virtual address range @vstart-@vend that belongs to @region.
 * Frees region-specific structures and associated page tables.
 */
static int
region_unmap(struct task *task, struct address_space_region *region, vaddr_t vstart, vaddr_t vend)
{
        int ret;

        switch (region->type) {
                case AS_REGION_IO:
                case AS_REGION_MEM:
                        ret = region_unmap_mem(task, region, vstart, vend);
                        break;
                case AS_REGION_ANON:
                        ret = region_unmap_anon(task, region, vstart, vend);
                        break;
                case AS_REGION_FILE:
                        ret = region_unmap_file(task, region, vstart, vend);
                        break;
                default:
                        ret = -ERROR_INVALID_VALUE;
                        break;
        }

        return ret;
}


/*
 * Unmaps the subregions of @region so that it does not occupy the virtual addresses
 * between @vstart_overlap and @vend_overlap.
 */
static int
region_unmap_overlap(struct task *task, struct address_space_region *region, vaddr_t vstart_overlap, vaddr_t vend_overlap)
{
        int ret;

        /*
         *                      =========================
         *              region->vstart            region->vend
         *                      |                       |
         *                      =========================
         *              vstart_overlap            vend_overlap
         *
         */
        if (region->vstart == vstart_overlap && vend_overlap == region->vend) {
                /* In this case, remove directly the memory region */
                if ((ret = region_unmap(task, region, region->vstart, region->vend)) < 0) {
                        return ret;
                }

                bst_node_delete(&region->as->regions, &region->node);
                region_free(region);
        }

        /*
         *
         *      A pretty special case:
         *
         *                      =========================
         *              region->vstart          region->vend
         *                          =================
         *                    vstart_overlap   vend_overlap
         *
         *      Here, we will have to create two memory regions: one between
         *      region->vstart and vstart_overlap, and another one between
         *      vend_overlap and region->vend.
         *
         */
        else if (region->vstart < vstart_overlap && vend_overlap < region->vend) {
                struct address_space_region *region_right = region_alloc(region->as, region->type, vend_overlap, region->vend, region->flags);
                if (IS_ERR_PTR(region_right)) {
                        return PTR_ERR(region_right);
                }

                if (region_right->type == AS_REGION_MEM
                    || region_right->type == AS_REGION_IO)
                {
                        region_right->pstart = region->pend - (region->vend - vend_overlap);
                        region_right->pend = region->pend;
                } else {
                        free(region_right);
                        return -ERROR_UNIMPLEMENTED;
                }

                if ((ret = region_unmap(task, region, vstart_overlap, vend_overlap)) < 0) {
                        // XXX:
                        return ret;
                }

                region->vend = vstart_overlap;
                region->pend = region->pstart + (vstart_overlap - region->vstart);
                bst_node_insert(&region_right->as->regions, &region_right->node, region_cmp);
        }

        /*
         *                      =========================
         *              region->vstart          region->vend
         *                      |
         *                      ===================
         *              vstart_overlap       vend_overlap
         *
         */
        else if (region->vstart == vstart_overlap) {
                if ((ret = region_unmap(task, region, vstart_overlap, vend_overlap)) < 0) {
                        return ret;
                }

                bst_node_delete(&region->as->regions, &region->node);

                /* region->vstart (which is the key) has changed */
                region->vstart = vend_overlap;
                bst_node_insert(&region->as->regions, &region->node, region_cmp);
        }

        /*
         *                      =========================
         *              region->vstart          region->vend
         *                                              |
         *                            ===================
         *                      vstart_overlap    vend_overlap
         *
         */
        else if (region->vend == vend_overlap) {
                if ((ret = region_unmap(task, region, vstart_overlap, vend_overlap)) < 0) {
                        return ret;
                }

                /* Key has not changed at all, not needed to reinsert */
                region->vend = vstart_overlap;
        }

        return 0;
}


/*
 * Unmap the memory regions located between @vstart and @vend.
 */
static int
regions_unmap(struct task *task, struct address_space *as, vaddr_t vstart, vaddr_t vend)
{
        struct address_space_region *region;
        vaddr_t vstart_overlap, vend_overlap;
        int ret;

        while ((region = region_find_overlapping(as, vstart, vend))) {
                vstart_overlap = max(region->vstart, vstart);
                vend_overlap = min(region->vend, vend);

                if ((ret = region_unmap_overlap(task, region, vstart_overlap, vend_overlap)) < 0) {
                        return ret;
                }
        }

        return 0;
}


static int
region_map_new_mem(struct task *task, struct address_space_region *region)
{
        /*
         * Take advantage of huge pages from the beginning, and map it all
         * from the start.
         */
        return arch_address_space_region_mem_map(task, region, region->vstart, region->vend);
}


static int
region_map_new_anon(struct task *task, struct address_space_region *region)
{
        /* Not much we can do */
        (void) task;
        (void) region;
        return 0;
}


static int
region_map_new_file(struct task *task, struct address_space_region *region)
{
        return -ERROR_UNIMPLEMENTED;
}


static int
region_map_new(struct task *task, struct address_space_region *region)
{
        switch (region->type) {
                case AS_REGION_MEM:
                case AS_REGION_IO:
                        return region_map_new_mem(task, region);
                case AS_REGION_ANON:
                        return region_map_new_anon(task, region);
                case AS_REGION_FILE:
                        return region_map_new_file(task, region);
                default:
                        return -ERROR_INVALID_VALUE;
        }
}


static int
region_insert(struct task *task, struct address_space_region *region)
{
        int ret;

        regions_unmap(task, region->as, region->vstart, region->vend);
        bst_node_insert(&region->as->regions, &region->node, region_cmp);

        return region_map_new(task, region);
}


int
address_space_init(struct task *task, struct address_space *as)
{
        int err;

        mutex_init(&as->mutex);
        as->refcount = 1;
        as->regions = nullptr;

        err = arch_address_space_init(task, as);
        if (err) {
                return err;
        }

        if (as != &kernel_address_space) {
                address_space_copy_kernel_page_tables(as);
        }

        return 0;
}


struct address_space *
address_space_alloc(struct task *task)
{
        struct address_space *as;
        int err;

        as = malloc(sizeof(struct address_space), OBJECT_ALLOC_ZERO);
        if (!as) {
                return ERR_PTR(-ERROR_OUT_OF_MEMORY);
        }

        err = address_space_init(task, as);
        if (err) {
                free(as);
                return ERR_PTR(err);
        }

        return as;
}


int
address_space_copy_kernel_page_tables(struct address_space *as)
{
        arch_address_space_copy_kernel_page_tables(as);
        return 0;
}


int
address_space_map_mem(struct task *task, struct address_space *as, vaddr_t vstart, vaddr_t vend,
                      paddr_t pstart, paddr_t pend, unsigned int flags)
{
        struct address_space_region *region;
        int err;

        region = region_alloc(as, AS_REGION_MEM, vstart, vend, flags);
        if (IS_ERR_PTR(region)) {
                return PTR_ERR(region);
        }
        
        region->pstart = pstart;
        region->pend = pend;

        if ((err = region_insert(task, region))) {
                region_free(region);
                return err;
        }

        return 0;
}


int
address_space_map_io(struct task *task, struct address_space *as, vaddr_t vstart, vaddr_t vend,
                     paddr_t pstart, paddr_t pend, unsigned int flags)
{
        struct address_space_region *region;
        int err;

        region = region_alloc(as, AS_REGION_IO, vstart, vend, flags);
        if (IS_ERR_PTR(region)) {
                return PTR_ERR(region);
        }

        region->pstart = pstart;
        region->pend = pend;

        if ((err = region_insert(task, region))) {
                region_free(region);
                return err;
        }

        return 0;
}


int
address_space_map_anon_with_notifier(struct task *task, struct address_space *as,
                                     vaddr_t vstart, vaddr_t vend, unsigned int flags,
                                     struct address_space_region_notifier *notifier,
                                     void *notifier_private_data)
{
        struct address_space_region *region;
        int err;

        region = region_alloc(as, AS_REGION_ANON, vstart, vend, flags);
        if (IS_ERR_PTR(region)) {
                return PTR_ERR(region);
        }

        region->notifier = notifier;
        region->notifier_private_data = notifier_private_data;

        if ((err = region_insert(task, region))) {
                region_free(region);
                return err;
        }

        return 0;
}


int
address_space_map_anon(struct task *task, struct address_space *as, vaddr_t vstart, vaddr_t vend,
                       unsigned int flags)
{
        return address_space_map_anon_with_notifier(task, as, vstart, vend, flags, nullptr, nullptr);
}


int
address_space_unmap(struct task *task, struct address_space *as, vaddr_t vstart, vaddr_t vend)
{
        return regions_unmap(task, as, vstart, vend);
}


static const char *
address_space_region_type_to_str(unsigned int type)
{
        switch (type) {
                case AS_REGION_IO:
                        return "IO";
                case AS_REGION_MEM:
                        return "RAM";
                case AS_REGION_FILE:
                        return "File";
                case AS_REGION_ANON:
                        return "Anonymous memory";
                default:
                        return "Unknown";
        }
}


static void
address_space_print_region(struct address_space_region *region)
{
        if (region->node.left) {
                address_space_print_region(bst_entry(region->node.left, struct address_space_region, node));
        }

        print("mm: %llx - %llx, map type: %s\n",
              region->vstart, region->vend, address_space_region_type_to_str(region->type));

        if (region->node.right) {
                address_space_print_region(bst_entry(region->node.right, struct address_space_region, node));
        }
}

void
address_space_print_regions(struct address_space *as)
{
        print("mm: Printing address space regions:\n");
        if (as->regions) {
                address_space_print_region(bst_entry(as->regions, struct address_space_region, node));
        }
}


static int
kernel_address_space_map_memmap(void)
{
        size_t i;
        struct memmap_entry *entry;
        int ret = 0;

        for (i = 0; i < memmap_count; i++) {
                entry = &memmap_boot[i];

                if (entry->mapped) {
                        continue;
                }

                switch (entry->type) {
                        case MEMMAP_ENTRY_FREE:
                        case MEMMAP_ENTRY_RECLAIMABLE:
                        case MEMMAP_ENTRY_FREE_HUGEPAGE:
                                ret = address_space_map_mem(current_task(), &kernel_address_space,
                                        HHDM_BASE + entry->start, HHDM_BASE + entry->end,
                                        entry->start, entry->end,
                                        AS_REGION_READ | AS_REGION_WRITE);
                                break;
                        case MEMMAP_ENTRY_FRAMEBUFFER:
                                ret = address_space_map_io(current_task(), &kernel_address_space,
                                        HHDM_BASE + entry->start, HHDM_BASE + entry->end,
                                        entry->start, entry->end,
                                        AS_REGION_READ | AS_REGION_WRITE | AS_REGION_WC);
                        default:
                                break;
                }

                if (ret < 0) {
                        return ret;
                }

                entry->mapped = true;
        }

        return 0;
}


static int
kernel_address_space_map_kernel(paddr_t kernel_base)
{
        int ret;

        size_t kernel_text_offset   = (size_t) _kernel_text_start - KERNEL_IMAGE_BASE,
               kernel_text_size     = _kernel_text_end - _kernel_data_start,
               kernel_data_offset   = (size_t) _kernel_data_start - KERNEL_IMAGE_BASE,
               kernel_data_size     = _kernel_data_end - _kernel_data_start,
               kernel_rodata_offset = (size_t) _kernel_rodata_start - KERNEL_IMAGE_BASE,
               kernel_rodata_size   = _kernel_rodata_end - _kernel_rodata_start;

        ret = address_space_map_mem(current_task(), &kernel_address_space,
                        (vaddr_t) _kernel_text_start, (vaddr_t) _kernel_text_end,
                        (paddr_t) (kernel_base + kernel_text_offset),
                        (paddr_t) (kernel_base + kernel_text_size),
                        AS_REGION_READ | AS_REGION_CODE);
        if (ret < 0) {
                return ret;
        }

        ret = address_space_map_mem(current_task(), &kernel_address_space,
                        (vaddr_t) _kernel_data_start, (vaddr_t) _kernel_data_end,
                        (paddr_t) (kernel_base + kernel_data_offset),
                        (paddr_t) (kernel_base + kernel_data_size),
                        AS_REGION_READ | AS_REGION_WRITE);
        if (ret < 0) {
                return ret;
        }

        ret = address_space_map_mem(current_task(), &kernel_address_space,
                        (vaddr_t) _kernel_rodata_start, (vaddr_t) _kernel_rodata_end,
                        (paddr_t) (kernel_base + kernel_rodata_offset),
                        (paddr_t) (kernel_base + kernel_rodata_size),
                        AS_REGION_READ);
        if (ret < 0) {
                return ret;
        }

        return 0;
}


/*
 * Initializes the kernel address space. Maps the RAM regions as r/w, and
 * the kernel text and data as appropiate.
 */
void
kernel_address_space_init(paddr_t kernel_base)
{
        address_space_init(current_task(), &kernel_address_space);
        arch_kernel_address_space_prepare();

        if (kernel_address_space_map_memmap() < 0) {
                panic("mm: failed to map memory map entries");
        }

        if (kernel_address_space_map_kernel(kernel_base) < 0) {
                panic("mm: failed to map kernel code/data/rodata");
        }

        // XXX
        asm volatile("mov %0, %%cr3\n" :: "a"(kernel_address_space.page_tables) : "memory");

        return;
fail:
        panic("mm: failed to create kernel mappings");
}
