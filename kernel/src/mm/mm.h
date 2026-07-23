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


#include <arch.h>
#include <config.h>
#include <lib/defs.h>
#include <limine.h>
#include <lib/barrier.h>
#include <lib/lists.h>
#include <lib/spinlock.h>
#include <lib/bst.h>
#include <lib/refcount.h>


/*
 * Virtual memory address range available for user-space allocations.
 */
#define USER_BASE ARCH_USER_BASE
#define USER_END  ARCH_USER_END


/*
 * Virtual memory address range accessible for the kernel.
 */
#define KERNEL_BASE     ARCH_KERNEL_BASE
#define KERNEL_END      ARCH_KERNEL_END


/*
 * Virtual memory address range for Higher-Half direct mapping: used for accessing
 * system RAM.
 */
#define HHDM_BASE ARCH_HHDM_BASE
#define HHDM_END  ARCH_HHDM_END


/*
 * Virtual memory address range for mappings to devices.
 */
#define IO_MAPPINGS_BASE ARCH_IO_MAPPINGS_BASE
#define IO_MAPPINGS_END  ARCH_IO_MAPPINGS_END


/*
 * Virtual memory address range for kernel virtual memory.
 */
#define KVMEM_BASE      ARCH_KVMEM_BASE
#define KVMEM_END       ARCH_KVMEM_END


extern size_t nodes_count;

/* 
 * Right now, the nodeset is meant to be of an integral type. This might
 * need change in the implementation and use in the future, if it has to be
 * expanded to represent more nodes.
 */
#if CONFIG_NODES_MAX <= 64


typedef u64 nodeset_t;


static inline void
nodeset_init(nodeset_t *set)
{
        (void) set;
}


static inline void
nodeset_set(nodeset_t *set, int node)
{
        *set |= (1ULL << node);
}


static inline void
nodeset_clear(nodeset_t *set, int node)
{
        *set &= ~(1ULL << node);
}


static inline int
nodeset_test(const nodeset_t *set, int node)
{
        return *set & (1ULL << node);
}


static inline void
nodeset_all(nodeset_t *set)
{
        size_t node = nodes_count;
        *set = 0;
        while (node--) {
                *set |= (1ULL << node);
        }
}


static inline void
nodeset_zero(nodeset_t *set)
{
        *set = 0;
}


static inline void
nodeset_copy(nodeset_t *dst, const nodeset_t *src)
{
        *dst = *src;
}


#define for_each_node_in_nodeset(nodeset, node)                                 \
        nodeset_t __nodeset_val = *(nodeset);                                   \
        size_t __addend = ffs(__nodeset_val) - 1;                               \
        for (int node = __addend; __nodeset_val;                                \
             __nodeset_val >>= ffs(__nodeset_val),                              \
             __addend += ffs(__nodeset_val),                                    \
             node = ffs(__nodeset_val) - 1 + __addend)                          \

#else
#error CONFIG_NODES_MAX greater than 64 is unsupported.
#endif


enum memmap_entry_type {
        MEMMAP_ENTRY_RESERVED,
        MEMMAP_ENTRY_FREE,
        MEMMAP_ENTRY_RECLAIMABLE,
        MEMMAP_ENTRY_FRAMEBUFFER,
        MEMMAP_ENTRY_FREE_HUGEPAGE,
        MEMMAP_ENTRY_RESERVED_HUGEPAGE,
        MEMMAP_ENTRY_UNKNOWN    /* For addresses that are not part of any memory map entry */
};


struct memmap_entry {
        paddr_t start;          /* size = end - start */
        paddr_t end;
        enum memmap_entry_type type;
        bool mapped;            /* Already mapped in the higher half */
        nodeset_t nodeset_inserted;     /* Subrange claimed as part of a node's range */
        nodeset_t nodeset_initialized;  /* Subrange available for allocations */
};


extern struct memmap_entry memmap_boot[CONFIG_MEMMAP_ENTRIES_MAX];
extern size_t memmap_count;
extern paddr_t memmap_floor_usable;
extern paddr_t memmap_ceiling_usable;


void memmap_setup_limine(struct limine_memmap_response *limine_memmap);
void memmap_print(void);
bool memmap_find_free_space(paddr_t start, paddr_t end, size_t len, paddr_t *out);
void memmap_reclaim(void);
void memmap_entry_insert(struct memmap_entry *entry);
bool memmap_shift_right(size_t i);
void memmap_shift_left(size_t i);


#define phys_to_pfn(paddr) (((u64) (paddr)) >> PAGE_SHIFT)
#define pfn_to_phys(pfn) ((u64) (pfn) << PAGE_SHIFT)

#define phys_map(addr)  ((void *) (((paddr_t) (addr)) + HHDM_BASE))
#define phys_rvmap(addr) ((paddr_t) (addr) - HHDM_BASE)

#define pfn_map(pfn) phys_map(pfn_to_phys(pfn))
#define pfn_rvmap(pfn) phys_rvmap(pfn_to_phys(pfn))

#define PAGE_RESERVED 0
#define PAGE_FREE 1
#define PAGE_IN_USE 2

#define PAGE_SHIFT 12
#define PAGE_SIZE (1ULL  << PAGE_SHIFT)
#define PAGE_MASK ((1ULL << PAGE_SHIFT) - 1)

#define ORDERS 10

struct slab_info;
struct page {
        u64 type : 3;
#if CONFIG_NODES_MAX == 16
        u64 node : 4;
#else
#error Modify node bits in struct page accordingly to the configuration.
#endif
#if CONFIG_MEMORY_BLOCKS_PER_NODE_MAX == 2
        u64 memblock : 2;
#elif CONFIG_MEMORY_BLOCKS_PER_NODE_MAX == 16
        u64 memblock : 4;
#else
#error Modify memory block bits in struct page accordingly to the configuration.
#endif
        u64 order : 4;

        /*  */
        u64 malloc_size : 13;

#define PAGE_LIST_END nullptr
        /* 
         * @prev_page: used in the buddy allocator for linking free pages together
         *             with @next_page
         * @pages_count: used during initialization of the buddy allocator,
         *               indicates the amount of free pages spanned by the memory
         *               block starting at the pfn this page described, to be used
         *               in the buddy allocator
         * @object_cache: for pages used in the object cache allocators, pointer to
         *                the object cache where the
         * @slab_info: for pages used in the object cache allocators, pointer to
         *             the slab where the objects in this page belong to.
         * @free_page_directory_node: used when freeing page directories.
         */
        union {
                /* Used by the buddy allocator */
                struct {
                        union {
                                struct page *prev_page;
                                u64 pages_count;
                        };
                        struct page *next_page;
                };
                /* Used by the slab/object allocator */
                struct {
                        struct object_cache *object_cache;
                        struct slab_info *slab_info;
                };
                /* Used by page table freeing code */
                struct {
                        struct dlist_node free_page_directory_node;
                };
        };
} __align(sizeof(u64));


static_assert(sizeof(struct page) == sizeof(u64) * 3);


#define MEMORY_BLOCK_PRESENT            (1 << 0)        /* Memory block is physically present */
#define MEMORY_BLOCK_HOTPLUGGABLE       (1 << 1)        /* Memory block can be hotplugged/hotunplugged */
#define MEMORY_BLOCK_NV                 (1 << 2)        /* Memory block is non-volatile memory */
#define MEMORY_BLOCK_INITIALIZED        (1 << 3)        /* Memory block is ready for allocations */


#define FREE_LIST_ORDERS 10


struct memory_block {
        bool valid;
        paddr_t start;
        paddr_t end;
        unsigned int flags;

        struct page *pages;
        size_t pages_count;
        size_t pages_array_size;

        /*
         * The previous data is mostly read only.
         * This padding is to avoid false-sharing
         */
        __cacheline_padding(padding);

        spinlock_t free_list_lock;
        struct page *free_lists[ORDERS + 1];
} __node_aligned;


static inline bool
memory_block_allocable(struct memory_block *block)
{
        unsigned int flags = MEMORY_BLOCK_PRESENT | MEMORY_BLOCK_INITIALIZED;
        return (volatile_read(block->flags) & flags) == flags;
}


static inline bool
memory_block_allocable_no_hotplug(struct memory_block *block)
{
        unsigned int flags = MEMORY_BLOCK_PRESENT | MEMORY_BLOCK_INITIALIZED;
        return (volatile_read(block->flags) & (flags | MEMORY_BLOCK_HOTPLUGGABLE)) == flags;
}


static inline bool
memory_block_hotpluggable(struct memory_block *block)
{
        return volatile_read(block->flags) & MEMORY_BLOCK_HOTPLUGGABLE;
}


static inline bool
memory_block_addr_in_range(struct memory_block *block, paddr_t addr)
{
        return block->start <= addr && addr < block->end;
}


struct node {
        int id;
        u32 hw_id;

        struct memory_block memory_blocks[CONFIG_MEMORY_BLOCKS_PER_NODE_MAX];
} __node_aligned;


extern struct node nodes[CONFIG_NODES_MAX];


/* Use only for higher half directly mapped kernel addresses. */
static inline struct page *
virt_to_page(void *addr)
{
        size_t i, j;
        struct memory_block *block;
        paddr_t paddr = (vaddr_t) addr - HHDM_BASE;

        for (i = 0; i < nodes_count; i++) {
                for (j = 0; j < CONFIG_MEMORY_BLOCKS_PER_NODE_MAX; j++) {
                        block = &nodes[i].memory_blocks[j];
                        if (block->valid == true
                            && memory_block_allocable(block)
                            && memory_block_addr_in_range(block, paddr)) {
                                return &block->pages[(paddr - block->start) >> PAGE_SHIFT];
                        }
                }
        }

        return nullptr;
}


static inline struct node *
node_get_by_hw_id(u32 hw_id)
{
        size_t i;
        struct node *node;

        for (i = 0; i < nodes_count; i++) {
                node = &nodes[i];
                if (node->hw_id == hw_id) {
                        return node;
                }
        }

        return nullptr;
}


struct huge_page {
        struct dlist_node entry;
        int node_id;
};


void huge_page_init(void);
void huge_page_memmap_carveout(void);
void huge_page_insert(int node_id, paddr_t addr);


/* Existing memory nodes in the system */
extern nodeset_t nodeset_present;

/* Online memory nodes in the system (those who have at least a memory block) */
extern nodeset_t nodeset_online;

/* Unpluggable nodes */
extern nodeset_t nodeset_persistent;


enum NumaPolicyType {
        /*
         * Allocate only from the memory nodes closest to the CPU the task
         * is executing on.
         */
        NUMA_POLICY_DEFAULT,
        /*
         * Restrict memory allocation only from the specified memory nodes.
         */
        NUMA_POLICY_BIND,
        /*
         * Allocate memory from the specified memory nodes in a round-robin fashion.
         * (That is, allocate pages from first memory node, then from second, ...)
         */
        NUMA_POLICY_INTERLEAVE,
        /*
         * Preferably allocate memory from the specified memory nodes. If
         * they're all exhausted, start allocating memory from their nearest
         * nodes.
         */
        NUMA_POLICY_PREFERRED
};


struct numa_policy {
        enum NumaPolicyType policy;
        nodeset_t nodeset;

        int last_node;  /* For NUMA_POLICY_INTERLEAVE */
};


static inline paddr_t
page_to_phys(struct page *page)
{
        struct node *node = &nodes[page->node];
        struct memory_block *block = &node->memory_blocks[page->memblock];
        return ((page - block->pages) * PAGE_SIZE) + block->start;
}


#define page_map(page) phys_map(page_to_phys(page))


void node_init(int node_id, u32 node_hw_id);
void node_insert_range(int node_id, paddr_t start, size_t len, unsigned int flags);
void node_init_memory_blocks(int node_id);
void nodes_init_memory_blocks(void);


/* Allocate pages only from non-hotplug areas. */
#define PAGES_ALLOC_NO_HOTPLUG (1ULL << 0)

/* Zero-initialize the returned pages. */
#define PAGES_ALLOC_ZERO (1ULL << 1)

/* Do not use per-cpu freelists. */
#define PAGES_ALLOC_NO_PERCPU (1ULL << 2)

/* Do not wait (block) for pages. */
#define PAGES_ALLOC_NO_WAIT (1ULL << 3)

/*
 * Try as hard as possible not to fail to allocate the requested memory.
 * This flag is sparingly used in the kernel. The most notable case is when
 * allocating the CPU structures for CPUs whose memory node is not present
 * at boot. 
 */
#define PAGES_ALLOC_TRY_HARD (1ULL << 4)

#define PAGES_ALLOC_SHIFT 8
#define PAGES_ALLOC_MASK ((1ULL << PAGES_ALLOC_SHIFT) - 1)


/* Flags for allocating pages meant to be used in kernel-space */
#define PAGES_ALLOC_KERNEL (PAGES_ALLOC_NO_HOTPLUG)
#define PAGES_ALLOC_KERNEL_ZERO (PAGES_ALLOC_KERNEL | PAGES_ALLOC_ZERO)


void memory_block_init_allocator(struct memory_block *block, struct page *first_free_region);
void pages_free(struct page *pages);


/*
 * The rawest of page allocation functions.
 */
struct page *pages_alloc_node(int node_id, unsigned int order, unsigned int flags);

struct task;

/*
 * Allocates pages for use by @task. Implies taking into account its NUMA policy.
 * Used during the creation of the address space of @task, and is wrapped by
 * @pages_alloc (see next).
 */
struct page *pages_alloc_task(struct task *task, unsigned int order, unsigned int flags);

struct page *pages_alloc(unsigned int order, unsigned int flags);


/*
 * GCC does not allow using malloc attribute on inline functions and on
 * functions which do not return a pointer... Otherwise, I would have
 * marked all of the following functions with the malloc attribute.
 */


static inline void
pages_free_map(void *addr)
{
        struct page *page = virt_to_page(addr);
        pages_free(page);
}


static inline void *
pages_alloc_node_map(int node_id, unsigned int order, unsigned int flags)
{
        struct page *page = pages_alloc_node(node_id, order, flags);
        return page ? page_map(page) : nullptr;
}


static inline void *
pages_alloc_task_map(struct task *task, unsigned int order, unsigned int flags)
{
        struct page *page = pages_alloc_task(task, order, flags);
        return page ? page_map(page) : nullptr;
}


static inline void *
pages_alloc_map(unsigned int order, unsigned int flags)
{
        struct page *page = pages_alloc(order, flags);
        return page ? page_map(page) : nullptr;
}


static inline void
pages_free_phys(paddr_t paddr)
{
        struct page *page = virt_to_page(phys_map(paddr));
        pages_free(page);
}


static inline paddr_t
pages_alloc_node_phys(int node_id, unsigned int order, unsigned int flags)
{
        struct page *page = pages_alloc_node(node_id, order, flags);
        return page ? page_to_phys(page) : 0;
}


static inline paddr_t
pages_alloc_task_phys(struct task *task, unsigned int order, unsigned int flags)
{
        struct page *page = pages_alloc_task(task, order, flags);
        return page ? page_to_phys(page) : 0;
}


static inline paddr_t
pages_alloc_phys(unsigned int order, unsigned int flags)
{
        struct page *page = pages_alloc(order, flags);
        return page ? page_to_phys(page) : 0;
}


struct slab_object_info {
        struct slist_node node;
};


struct slab_info {
        struct dlist_node node;
        struct slist_node *objects;

        size_t objects_count;
        size_t objects_count_max;

        struct page *page;
        int node_id;
} __cacheline_aligned;


struct object_cache {
        const char *name;
        unsigned int flags;
        unsigned int page_alloc_flags;
        size_t object_size;
        size_t object_alignment;
        size_t object_real_size;
        unsigned int page_order;

        void (*object_constructor)(void *);
        void (*object_destructor)(void *);

        spinlock_t lock;
        struct dlist_node slabs;
};


void object_cache_init(
        struct object_cache *cache,
        const char *name, size_t object_size, size_t object_alignment,
        void (*object_constructor)(void *), void (*object_destructor)(void *),
        unsigned int flags);

void object_cache_free(struct object_cache *cache, void *object);

#define OBJECT_ALLOC_ZERO    (1ULL << PAGES_ALLOC_SHIFT)
#define OBJECT_ALLOC_NO_FAIL ((1ULL << 1) << PAGES_ALLOC_SHIFT)
#define OBJECT_ALLOC_NO_WAIT ((1ULL << 2) << PAGES_ALLOC_SHIFT)

__attribute__(( malloc, malloc(object_cache_free, 2)))
void *object_cache_alloc_nodeset(struct object_cache *cache, const nodeset_t *nodeset,
                                 unsigned int flags);

__attribute__(( malloc, malloc(object_cache_free, 2) ))
void *object_cache_alloc(struct object_cache *cache, unsigned int flags);

void free(void *ptr);

__attribute__(( malloc, malloc(free, 1) ))
void *malloc(size_t n, unsigned int flags);

void malloc_init(void);


#define AS_REGION_USER (1ULL << 0)
#define AS_REGION_READ (1ULL << 1)
#define AS_REGION_WRITE (1ULL << 2)
#define AS_REGION_CODE (1ULL << 3)
#define AS_REGION_LOCKED (1ULL << 4)
#define AS_REGION_UC (1ULL << 30)
#define AS_REGION_WC (1ULL << 31)

#define AS_REGION_IO 1
#define AS_REGION_MEM 2
#define AS_REGION_ANON 3
#define AS_REGION_FILE 4


/*
 * Represents a region in a virtual address space.
 */
struct address_space_region_notifier;
struct address_space_region {
        struct bst_node node;

        unsigned int type;
        unsigned int flags;

        vaddr_t vstart;
        vaddr_t vend;           /* vstart - vend = size */

        struct address_space *as;

        struct address_space_region_notifier *notifier;
        void *notifier_private_data;

        union {
                /* For IO and MEM regions */
                struct {
                        paddr_t pstart;
                        paddr_t pend;
                };
        };
};


#include <task/task.h>
#include <lib/mutex.h>


/*
 * Virtual address space.
 */
struct address_space {
        struct mutex mutex;
        refcount_t refcount;

        struct bst_node *regions;

        paddr_t page_tables;
};

extern struct address_space kernel_address_space;


static inline void
address_space_lock(struct address_space *as)
{
        mutex_lock(&as->mutex, false);
}


static inline void
address_space_unlock(struct address_space *as)
{
        mutex_unlock(&as->mutex);
}


struct address_space_region_notifier {
        int (*mapped_in_anon)(struct address_space_region *region, vaddr_t vaddr, struct page *page);
        int (*mapped_out)(struct address_space_region *region, vaddr_t vaddr);
};

int address_space_init(struct task *task, struct address_space *as);
struct address_space *address_space_alloc(struct task *task);
int address_space_teardown(struct address_space *as);
int address_space_copy_kernel_page_tables(struct address_space *as);
int address_space_map_mem(struct task *task, struct address_space *as, vaddr_t vstart, vaddr_t vend,
                          paddr_t pstart, paddr_t pend, unsigned int flags);
int address_space_map_io(struct task *task, struct address_space *as, vaddr_t vstart, vaddr_t vend,
                         paddr_t pstart, paddr_t pend, unsigned int flags);
int address_space_map_anon(struct task *task, struct address_space *as, vaddr_t vstart, vaddr_t vend,
                           unsigned int flags);
int address_space_map_anon_with_notifier(struct task *task, struct address_space *as,
                                         vaddr_t vstart, vaddr_t vend, unsigned int flags,
                                         struct address_space_region_notifier *notifier,
                                         void *notifier_private_data);
int address_space_unmap(struct task *task, struct address_space *as, vaddr_t vstart, vaddr_t vend);

struct address_space_region *address_space_region_find(struct address_space *as, vaddr_t vaddr);

struct address_space_fault {
        vaddr_t fault_addr;
        vaddr_t fault_pc;
        bool present : 1;
        bool read : 1;
        bool write : 1;
        bool user : 1;
        bool exec : 1;
};

void address_space_current_handle_fault(struct address_space_fault *fault);

void address_space_print_regions(struct address_space *as);


static inline void
address_space_get(struct address_space *as)
{
        refcount_inc(&as->refcount);
}


static inline void
address_space_put(struct address_space *as)
{
        if (refcount_dec(&as->refcount) == 0) {
                address_space_teardown(as);
        }
}

void kernel_address_space_init(paddr_t kernel_base);

#ifndef current_task
#define current_task() arch_cpu_get_current_task() 
#endif

static inline int
kernel_address_space_map_mem(vaddr_t vstart, vaddr_t vend, paddr_t pstart, paddr_t pend, unsigned int flags)
{
        return address_space_map_mem(current_task(), &kernel_address_space, vstart, vend, pstart, pend, flags);
}


static inline int
kernel_address_space_map_io(vaddr_t vstart, vaddr_t vend, paddr_t pstart, paddr_t pend, unsigned int flags)
{
        return address_space_map_io(current_task(), &kernel_address_space, vstart, vend, pstart, pend, flags);
}


static inline int
kernel_address_space_unmap(vaddr_t vstart, vaddr_t vend)
{
        return address_space_unmap(current_task(), &kernel_address_space, vstart, vend);
}


#define KERNEL_IRQ_STACK_SIZE_ORDER (3)
#define KERNEL_IRQ_STACK_SIZE ((1ULL << KERNEL_IRQ_STACK_SIZE_ORDER) * PAGE_SIZE)

#define KERNEL_STACK_SIZE_ORDER (3)
#define KERNEL_STACK_SIZE ((1ULL << KERNEL_STACK_SIZE_ORDER) * PAGE_SIZE)


struct semaphore;
int memory_hotplug_init(void);
int memory_hotplug_insert_request(int node_id, paddr_t start, paddr_t end);
void memory_hotplug_remove_request(paddr_t start, paddr_t end,
                                  struct semaphore *hotunplug_semaphore, bool *hotunplug_success,
                                  atomic_uint_t *hotunplug_count);

