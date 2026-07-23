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
#include <lib/defs.h>
#include <lib/print.h>
#include <lib/string.h>


/*
 * TODO:
 * - Make sure to invalidate when changing protections or other flags
 *   of page table entries
 */


#define PAGE_ENT_PRESENT (1ULL << 0)
#define PAGE_ENT_WRITE (1ULL << 1)
#define PAGE_ENT_USER (1ULL << 2)
#define PAGE_ENT_PWT (1ULL << 3)
#define PAGE_ENT_PCD (1ULL << 4)
#define PAGE_ENT_PSE (1ULL << 7)
#define PAGE_ENT_PAT (1ULL << 7)
#define PAGE_ENT_GLOBAL (1ULL << 8)

#define PAGE_ENT_NX (1ULL << 63)

#define PAGE_ENT_LOW_MASK_SHIFT 12
#define PAGE_ENT_MASK (((1ULL << PAGE_ENT_LOW_MASK_SHIFT) - 1) | PAGE_ENT_NX)

/* Mask of flags which must be present at all levels in order to have effect */
#define PAGE_ENT_AND_MASK (PAGE_ENT_PRESENT | PAGE_ENT_WRITE | PAGE_ENT_USER) 

/*
 * Mask of flags which have effect if they are specified at any level
 * We put the caching bits here too: we have no reason to have anything other
 * than writeback for page directories
 */
#define PAGE_ENT_OR_MASK (PAGE_ENT_NX | PAGE_ENT_PWT | PAGE_ENT_PCD | PAGE_ENT_PAT)

/* See pat_setup() in init.c. */
#define PAGE_ENT_WC (PAGE_ENT_PAT | PAGE_ENT_PWT)
#define PAGE_ENT_UC (PAGE_ENT_PWT | PAGE_ENT_PCD)

#define PML4_IDX_SHIFT 39
#define PML3_IDX_SHIFT 30
#define PML2_IDX_SHIFT 21
#define PML1_IDX_SHIFT 12
#define PML_IDX_MASK 0x1ff

static const unsigned int pml_level_shift[5] = {
        [1] = PML1_IDX_SHIFT,
        [2] = PML2_IDX_SHIFT,
        [3] = PML3_IDX_SHIFT,
        [4] = PML4_IDX_SHIFT
};


static inline unsigned int
pml4_idx(vaddr_t vaddr)
{
        return (vaddr >> PML4_IDX_SHIFT) & PML_IDX_MASK;
}


static inline unsigned int
pml3_idx(vaddr_t vaddr)
{
        return (vaddr >> PML3_IDX_SHIFT) & PML_IDX_MASK;
}


static inline unsigned int
pml2_idx(vaddr_t vaddr)
{
        return (vaddr >> PML2_IDX_SHIFT) & PML_IDX_MASK;
}


static inline unsigned int
pml1_idx(vaddr_t vaddr)
{
        return (vaddr >> PML1_IDX_SHIFT) & PML_IDX_MASK;
}


#define PAGE_SIZE_4KB 0
#define PAGE_SIZE_2MB (1 << 0)
#define PAGE_SIZE_1GB (1 << 1)


static paddr_t
page_table_alloc(struct task *task)
{
        return pages_alloc_task_phys(task, PAGE_TABLE_SIZE_ORDER,
                                     PAGES_ALLOC_KERNEL_ZERO);
}


static inline u64 *
page_ent_to_table(u64 page_ent)
{
        return phys_map(page_ent & ~PAGE_ENT_MASK);
}


static inline vaddr_t
min_align_up(vaddr_t vaddr, vaddr_t vend, unsigned long long shift)
{
        vaddr_t ret;
        size_t size = 1ULL << shift;

        /* Handle overflow */
        if (align_up(vaddr + 1, size) < vaddr) {
                ret = vend;
        } else {
                ret = min(align_up(vaddr + 1, size), vend);
        }

        return ret;
}


#define PML_ITER_GO_DEEPER      0
#define PML_ITER_GO_NEXT_ADDR   1
#define PML_ITER_STOP           2


#define pmlx_cond_cb(cb, level)                         \
        cb_ret = cb(level, &table[idx], vaddr, priv);   \
        if (cb_ret < 0) {                               \
                goto fail;                              \
        } else if (cb_ret == PML_ITER_GO_NEXT_ADDR) {   \
                vaddr = vaddre;                         \
                continue;                               \
        } else if (cb_ret == PML_ITER_STOP) {           \
                break;                                  \
        }                                               \


#define pmlx_iter_template_impl(name, level, next, page_ent_pre_cb,             \
                             page_ent_post_cb)                                  \
int                                                                             \
pml##level##_##name(u64 *table, vaddr_t vstart, vaddr_t vend, void *priv)       \
{                                                                               \
        vaddr_t vaddr = vstart, vaddre;                                         \
        u64 ent;                                                                \
        unsigned int idx;                                                       \
        int cb_ret;                                                             \
        while (vaddr < vend) {                                                  \
                idx = pml##level##_idx(vaddr);                                  \
                vaddre = min_align_up(vaddr, vend, PML##level##_IDX_SHIFT);     \
                pmlx_cond_cb(page_ent_pre_cb, level);                           \
                ent = table[idx];                                               \
                if ((ent & PAGE_ENT_PRESENT)                                    \
                    && (level > 1 && !(ent & PAGE_ENT_PSE))) {                  \
                        if ((cb_ret = pml##next##_##name(                       \
                                page_ent_to_table(ent), vaddr, vaddre, priv))) {\
                                goto fail;                                      \
                        }                                                       \
                }                                                               \
                pmlx_cond_cb(page_ent_post_cb, level);                          \
                vaddr = vaddre;                                                 \
        }                                                                       \
        return 0;                                                               \
fail:                                                                           \
        return cb_ret;                                                          \
}

/*
 * Template for iterating over page table entries.
 * @name:  name which will be appended after pmlx_, giving the final function name
 * @page_ent_pre_cb: function to be called before iterating through
 *                   the lower levels of this page table entries.
 * @page_ent_post_cb: function to be called after iterating through
 *                   the lower levels of this page table entries.
 * 
 * page_ent_pre_cb and page_ent_post_cb must have the following signature:
 * 
 * int page_ent_pre_cb(unsigned int level, u64 *ent, vaddr_t vaddr, void *priv);
 * int page_ent_post_cb(unsigned int level, u64 *ent, vaddr_t vaddr, void *priv);
 * @level:      current level.
 * @ent:        pointer to the page table entry. This can be modified.
 * @vaddr:      the virtual address corresponding to this page table entry.
 * @priv:       private data passed from the final generated function.
 * If the return value is:
 *      - PML_ITER_GO_DEEPER:     continue iterating as normal.
 *      - PML_ITER_GO_NEXT_ADDR:  do not go deeper on this page table entry. Equivalent to a `continue`
 *                                in the loop below.
 *      - PML_ITER_STOP:          do not iterate any further. Equivalent to a `break` in the loop below.
 *      - < 0:   return with an error.
 * It is recommended that this function is static and inlined.
 *
 * The finally generated function will have the following signature:
 * int pml4_<name>(u64 *table, vaddr_t vstart, vaddr_t vend, void *priv)
 * @table:      pointer to the page table of this level.
 * @vstart:     beginning of range to be iterated
 * @vend:       end of range to be iterated
 * @priv:       private data to be passed to the callbacks
 * @ret:        0 if iteration has been successful or broken off, or < 0
 *              if any of the callbacks have returned with a value < 0.
 */
#define pmlx_iter_template(name, page_ent_pre_cb, page_ent_post_cb)                \
        pmlx_iter_template_impl(name, 1, 1, page_ent_pre_cb, page_ent_post_cb)     \
        pmlx_iter_template_impl(name, 2, 1, page_ent_pre_cb, page_ent_post_cb)     \
        pmlx_iter_template_impl(name, 3, 2, page_ent_pre_cb, page_ent_post_cb)     \
        pmlx_iter_template_impl(name, 4, 3, page_ent_pre_cb, page_ent_post_cb)


struct mem_map_data {
        paddr_t paddr;
        vaddr_t vend;
        u64 flags;
        struct task *task;
};


static inline int
mem_map_pre_cb(unsigned int level, u64 *ent, vaddr_t vaddr, struct mem_map_data *map)
{
        (void) vaddr;
        paddr_t paddr = map->paddr, page_table;

        /*
         * If we are at the last level, or we have the opportunity to use a
         * 2MB or a 1GB page to map the address, do so.
         */
        if (level == 1) {
                *ent = paddr | map->flags;
                map->paddr += PAGE_SIZE;
                return PML_ITER_GO_NEXT_ADDR;
        } else if (level == 2
                   && (vaddr % (1U << PML2_IDX_SHIFT) == 0)
                   && (paddr % (1U << PML2_IDX_SHIFT) == 0)
                   && (min_align_up(vaddr, map->vend, PML2_IDX_SHIFT) % (1U << PML2_IDX_SHIFT) == 0)) {
                *ent = paddr | map->flags | PAGE_ENT_PSE;
                map->paddr += 1U << PML2_IDX_SHIFT;
                return PML_ITER_GO_NEXT_ADDR;
        } else if (level == 3
                   && (vaddr % (1U << PML3_IDX_SHIFT) == 0)
                   && (paddr % (1U << PML3_IDX_SHIFT) == 0)
                   && (min_align_up(vaddr, map->vend, PML3_IDX_SHIFT) % (1U << PML3_IDX_SHIFT) == 0
                   && cpu_1gb_pages_available)) {
                *ent = paddr | map->flags | PAGE_ENT_PSE;
                map->paddr += 1U << PML3_IDX_SHIFT;
                return PML_ITER_GO_NEXT_ADDR;
        }

        page_table = *ent;

        /* Otherwise, allocate the page table, and iterate deeper. */
        if (!(page_table & PAGE_ENT_PRESENT)) {
                page_table = page_table_alloc(map->task);
                if (!page_table) {
                        return -ERROR_OUT_OF_MEMORY;
                }
        }

        *ent = page_table | (map->flags & ~PAGE_ENT_OR_MASK);

        return PML_ITER_GO_DEEPER;
}


static inline int
mem_map_post_cb(unsigned int level, u64 *ent, vaddr_t vaddr, struct mem_map_data *map)
{
        (void) level;
        (void) ent;
        (void) vaddr;
        (void) map;
        return 0;
}

pmlx_iter_template(mem_map, mem_map_pre_cb, mem_map_post_cb);


struct mem_unmap_data {
        vaddr_t vstart;
        vaddr_t vend;
        paddr_t pstart;
        unsigned int pte_flags;
        struct task *task;
        u64 page_tables;
};


static inline int
mem_unmap_pre_cb(unsigned int level, u64 *ent, vaddr_t vaddr, struct mem_unmap_data *unmap)
{
        (void) level;
        (void) ent;
        (void) vaddr;
        (void) unmap;

        return PML_ITER_GO_DEEPER;
}


static inline int
mem_unmap_post_cb(unsigned int level, u64 *ent, vaddr_t vaddr, struct mem_unmap_data *unmap)
{
        vaddr_t next_vaddr;
        vaddr_t page_range_min, page_range_max, page_range_unmap_overlap_start,
                page_range_unmap_overlap_end;
        struct mem_map_data map;
        int err = 0;

        if (level == 1) {
                *ent = 0;
                asm volatile("invlpg (%0)" :: "r"(vaddr) : "memory");
        } else {
                next_vaddr = min_align_up(vaddr, unmap->vend, pml_level_shift[level]);

                /*
                 * While iterating upper levels, two things may happen:
                 * 1. We might have to free the page table underlying the entry,
                 *    if it has been entirely walked through.
                 * 2. This page table entry has been marked with the PSE bit,
                 *    and the range or a subset of the range spanned by it overlaps
                 *    what has to be unmapped.
                 */

                if (!(*ent & PAGE_ENT_PSE)) {
                        /* Free next level page table if freeing its entire range */
                        if (next_vaddr % (1ULL << pml_level_shift[level]) == 0
                            && vaddr   % (1ULL << pml_level_shift[level]) == 0 
                            && next_vaddr <= unmap->vend
                            && unmap->vstart <= vaddr) {
                                pages_free_map(page_ent_to_table(*ent));
                                *ent = 0;
                                asm volatile("invlpg (%0)" :: "r"(vaddr) : "memory");
                        }
                } else {
                        /*
                         * Okay, this is about to be very fun.
                         */
                        page_range_min = align_down(vaddr, 1ULL << pml_level_shift[level]);
                        page_range_max = align_up(vaddr + 1, 1ULL << pml_level_shift[level]);

                        page_range_unmap_overlap_start = vaddr;
                        page_range_unmap_overlap_end = next_vaddr;

                        if (page_range_min == page_range_unmap_overlap_start
                            && page_range_max == page_range_unmap_overlap_end) {
                                /* We are lucky lucky */
                                *ent = 0;
                                asm volatile("invlpg (%0)" :: "r"(vaddr) : "memory");
                        } else {
                                map.flags = unmap->pte_flags;
                                map.task = unmap->task;

                                *ent = 0;
                                asm volatile("invlpg (%0)" :: "r"(vaddr) : "memory");

                                /*
                                 * Now, the whole range from @page_range_min
                                 * to @page_range_max is unmapped. Map whatever has
                                 * to be kept mapped.
                                 */

                                if (page_range_min == page_range_unmap_overlap_start) {
                                        /*
                                         * ========================================
                                         *        ^^ page table range
                                         * ==================
                                         *        ^^ area to be kept unmapped
                                         */
                                        map.paddr = unmap->pstart + (page_range_unmap_overlap_end
                                                                            - unmap->vstart);
                                        map.vend = page_range_max;
                                        err = pml4_mem_map(phys_map(unmap->page_tables),
                                                        page_range_unmap_overlap_end,
                                                        page_range_max, &map);
                                } else if (page_range_max == page_range_unmap_overlap_end) {
                                        /*
                                         * ========================================
                                         *        ^^ page table range
                                         *                =========================
                                         *                    ^^ area to be kept unmapped
                                         */
                                        map.paddr = unmap->pstart + (page_range_min
                                                                            - unmap->vstart);
                                        map.vend = page_range_unmap_overlap_start;
                                        err = pml4_mem_map(phys_map(unmap->page_tables),
                                                        page_range_min, page_range_unmap_overlap_start,
                                                        &map);
                                } else {
                                        /*
                                         * =========================================
                                         *        ^^ page table range
                                         *            ================
                                         *               ^^ area to be
                                         *                  kept unmapped
                                         */
                                        map.paddr = unmap->pstart + (page_range_min
                                                                            - unmap->vstart);
                                        map.vend = page_range_unmap_overlap_start;
                                        err = pml4_mem_map(phys_map(unmap->page_tables),
                                                        page_range_min, page_range_unmap_overlap_start,
                                                        &map);
                                        if (err) {
                                                return err;
                                        }

                                        map.paddr = unmap->pstart + (page_range_unmap_overlap_end
                                                                            - unmap->vstart);
                                        map.vend = page_range_max;
                                        err = pml4_mem_map(phys_map(unmap->page_tables),
                                                        page_range_unmap_overlap_end,
                                                        page_range_max, &map);
                                }
                        }

                        if (err) {
                                return err;
                        }
                }
        }

        return PML_ITER_GO_DEEPER;
}

pmlx_iter_template(mem_unmap, mem_unmap_pre_cb, mem_unmap_post_cb);


static u64
region_flags_to_pte_flags(unsigned int flags)
{
        u64 ret = PAGE_ENT_PRESENT;

        if (flags & AS_REGION_USER) {
                ret |= PAGE_ENT_USER;
        }

        if (flags & AS_REGION_WRITE) {
                ret |= PAGE_ENT_WRITE;
        }

        if (!(flags & AS_REGION_CODE)) {
                ret |= PAGE_ENT_NX;
        }

        if (flags & AS_REGION_WC) {
                ret |= PAGE_ENT_WC;
        } else if (flags & AS_REGION_UC) {
                ret |= PAGE_ENT_UC;
        }

        return ret;
}


int
arch_address_space_region_mem_map(struct task *task, struct address_space_region *region,
                              vaddr_t vstart, vaddr_t vend)
{
        struct mem_map_data map;

        map.flags = region_flags_to_pte_flags(region->flags);
        map.task = task;
        map.paddr = region->pstart + (vstart - region->vstart);
        map.vend = vend;

        return pml4_mem_map(phys_map(region->as->page_tables),
                        vstart, vend, &map);
}


int
arch_address_space_region_mem_unmap(struct task *task, struct address_space_region *region,
                                vaddr_t vstart, vaddr_t vend)
{
        (void) task;
        struct mem_unmap_data unmap;
        unmap.vstart = vstart;
        unmap.vend = vend;
        unmap.pte_flags = region_flags_to_pte_flags(region->flags);
        unmap.task = current_task();
        unmap.pstart = region->pstart + (region->vstart - vstart);
        unmap.page_tables = region->as->page_tables;

        return pml4_mem_unmap(phys_map(region->as->page_tables), vstart, vend, &unmap);
}


struct anon_map_data {
        struct task *task;
        paddr_t paddr;
        unsigned int flags;
};


static inline int
anon_map_pre_cb(unsigned int level, u64 *ent, vaddr_t vaddr, struct anon_map_data *anon)
{
        (void) vaddr;
        paddr_t page_table;

        /*
         * At the last level, write the physical address.
         * At the other levels, allocate the page tables.
         */
        if (level == 1) {
                *ent = anon->paddr | anon->flags;
                return PML_ITER_STOP;
        }

        page_table = *ent;
        if (page_table & PAGE_ENT_PRESENT) {
                return PML_ITER_GO_DEEPER;
        }

        page_table = page_table_alloc(anon->task);
        if (!page_table) {
                return -ERROR_OUT_OF_MEMORY;
        }

        *ent = page_table | (anon->flags & ~PAGE_ENT_OR_MASK);

        return PML_ITER_GO_DEEPER;
}


int
anon_map_post_cb(unsigned int level, u64 *ent, vaddr_t vaddr, struct anon_map_data *anon)
{
        (void) level;
        (void) ent;
        (void) vaddr;
        (void) anon;
        return PML_ITER_GO_DEEPER;
}


pmlx_iter_template(anon_map, anon_map_pre_cb, anon_map_post_cb);


int arch_address_space_region_anon_map_page(struct task *task, struct address_space_region *region,
                                            vaddr_t vaddr, struct page *page)
{
        struct anon_map_data anon;

        anon.task = task;
        anon.paddr = page_to_phys(page);
        anon.flags = region_flags_to_pte_flags(region->flags);

        return pml4_anon_map(phys_map(region->as->page_tables), vaddr, vaddr + PAGE_SIZE, &anon);
}


int
arch_address_space_init(struct task *task, struct address_space *as)
{
        as->page_tables = page_table_alloc(task);
        if (!as->page_tables) {
                return -ERROR_OUT_OF_MEMORY;
        }

        return 0;
}


void
arch_address_space_copy_kernel_page_tables(struct address_space *as)
{       
        unsigned int hhdm_idx_start  = (HHDM_BASE >> PML4_IDX_SHIFT) & PML_IDX_MASK,
                     hhdm_idx_end    = ((HHDM_END + 1) >> PML4_IDX_SHIFT) & PML_IDX_MASK,
                     io_idx_start    = (IO_MAPPINGS_BASE >> PML4_IDX_SHIFT) & PML_IDX_MASK,
                     io_idx_end      = ((IO_MAPPINGS_END + 1) >> PML4_IDX_SHIFT) & PML_IDX_MASK,
                     kvmem_idx_start = (KVMEM_BASE >> PML4_IDX_SHIFT) & PML_IDX_MASK,
                     kvmem_idx_end   = ((KVMEM_END + 1) >> PML4_IDX_SHIFT) & PML_IDX_MASK,
                     kernel_idx      = (KERNEL_IMAGE_BASE >> PML4_IDX_SHIFT) & PML_IDX_MASK,
                     idx;
        u64 *kernel_page_tables = phys_map(kernel_address_space.page_tables),
            *page_tables = phys_map(as->page_tables);

        for (idx = hhdm_idx_start; idx < hhdm_idx_end; idx++) {
                page_tables[idx] = kernel_page_tables[idx];
        }

        for (idx = io_idx_start; idx < io_idx_end; idx++) {
                page_tables[idx] = kernel_page_tables[idx];
        }

        for (idx = kvmem_idx_start; idx < kvmem_idx_end; idx++) {
                page_tables[idx] = kernel_page_tables[idx];
        }

        page_tables[kernel_idx] = kernel_page_tables[kernel_idx];
}


/*
 * Preallocate kernel page tables.
 */
void
arch_kernel_address_space_prepare(void)
{
        unsigned int hhdm_idx_start = (HHDM_BASE >> PML4_IDX_SHIFT) & PML_IDX_MASK,
                     hhdm_idx_end   = ((HHDM_END + 1) >> PML4_IDX_SHIFT) & PML_IDX_MASK,
                     io_idx_start   = (IO_MAPPINGS_BASE >> PML4_IDX_SHIFT) & PML_IDX_MASK,
                     io_idx_end     = ((IO_MAPPINGS_END + 1) >> PML4_IDX_SHIFT) & PML_IDX_MASK,
                     kvmem_idx_start = (KVMEM_BASE >> PML4_IDX_SHIFT) & PML_IDX_MASK,
                     kvmem_idx_end = ((KVMEM_END + 1) >> PML4_IDX_SHIFT) & PML_IDX_MASK,
                     kernel_idx     = (KERNEL_IMAGE_BASE >> PML4_IDX_SHIFT) & PML_IDX_MASK,
                     idx;

        u64 ent, *page_tables = phys_map(kernel_address_space.page_tables);

        for (idx = hhdm_idx_start; idx < hhdm_idx_end; idx++) {
                ent = pages_alloc_phys(0, PAGES_ALLOC_KERNEL_ZERO);
                if (!ent) {
                        panic("mm: could not preallocate HHDM page tables\n");
                }

                ent |= PAGE_ENT_PRESENT | PAGE_ENT_WRITE;
                page_tables[idx] = ent;
        }

        for (idx = io_idx_start; idx < io_idx_end; idx++) {
                ent = pages_alloc_phys(0, PAGES_ALLOC_KERNEL_ZERO);
                if (!ent) {
                        panic("mm: could not preallocate IO page tables\n");
                }

                ent |= PAGE_ENT_PRESENT | PAGE_ENT_WRITE;
                page_tables[idx] = ent;
        }

        for (idx = kvmem_idx_start; idx < kvmem_idx_end; idx++) {
                ent = pages_alloc_phys(0, PAGES_ALLOC_KERNEL_ZERO);
                if (!ent) {
                        panic("mm: could not preallocate kernel virtual memory page tables\n");
                }

                ent |= PAGE_ENT_PRESENT | PAGE_ENT_WRITE;
                page_tables[idx] = ent;
        }

        ent = pages_alloc_phys(0, PAGES_ALLOC_KERNEL_ZERO);
        if (!ent) {
                panic("mm: could not preallocate kernel text/data/rodata page tables\n");
        }

        ent |= PAGE_ENT_PRESENT | PAGE_ENT_WRITE;
        page_tables[kernel_idx] = ent;
}


bool
arch_physical_address_range_can_be_huge_page(paddr_t start)
{
        /*
         * Our only restriction is that there can be a maximum of
         * one huge page below the 4gb mark.
         */
        static bool huge_page_in_lower = false;

        if (start < 4ULL * 1024 * 1024 * 1024) {
                if (huge_page_in_lower) {
                        return false;
                }

                huge_page_in_lower = true;
        }

        return true;
}

bool
arch_huge_pages_available(void)
{
        return cpu_1gb_pages_available;
}

