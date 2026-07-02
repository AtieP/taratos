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


void
object_cache_init(
        struct object_cache *cache,
        const char *name, size_t object_size, size_t object_alignment,
        void (*object_constructor)(void *), void (*object_destructor)(void *),
        unsigned int flags)
{
        int order = -1;
        size_t objects_in_slab;

        cache->name = name;
        cache->flags = flags;
        cache->page_alloc_flags = PAGES_ALLOC_KERNEL;        

        if (flags & OBJECT_ALLOC_ZERO) {
                cache->page_alloc_flags |= PAGES_ALLOC_ZERO;
        }

        cache->object_size = object_size;
        cache->object_alignment = object_alignment;
        cache->object_real_size = max(sizeof(struct slab_object_info),
                                      align_up(cache->object_size, cache->object_alignment));
        cache->object_constructor = object_constructor;
        cache->object_destructor = object_destructor;

        dlist_init(&cache->slabs);

        /*
         * TODO: maybe allocate descriptors somewhere else?
         * 
         * We want at least 3 objects in a slab, so that we get the following
         * object size - pages size correspondence:
         * 
         * 1024 byte object             =>          4096 * 1 byte slab (3 objects)
         * 2048 byte object             =>          4096 * 2 byte slab (3 objects)
         * 4096 byte object             =>          4096 * 4 byte slab (3 objects)  
         * 8192 byte object             =>          4096 * 8 byte slab (3 objects)
         * ... and so forth
         **/
        do {
                order++;
                objects_in_slab = (((1 << order) * PAGE_SIZE) - sizeof(struct slab_info))
                                  / cache->object_real_size;
        } while (objects_in_slab < 3);
        cache->page_order = order;
}


static struct slab_info *
object_cache_init_slab(struct object_cache *object_cache, struct page *slab_page)
{
        void *slab_base = page_map(slab_page);
        struct slab_info *slab_info = (slab_base + ((1 << object_cache->page_order) * PAGE_SIZE))
                                       - sizeof(struct slab_info);
        struct slab_object_info *obj_info;
        struct slist_node *obj_info_node;
        size_t object_size = object_cache->object_real_size, i;

        slab_info->objects_count = ((void *) slab_info - (void *) slab_base) / object_size;
        slab_info->objects_count_max = slab_info->objects_count;
        slab_info->page = slab_page;
        slab_info->node_id = slab_page->node;

        /* Construct linked list of objects */
        obj_info = (void *) slab_base;
        slist_init_head(&slab_info->objects);
        while ((void *) obj_info + object_size <= (void *) slab_info) {
                obj_info_node = &obj_info->node;
                slist_init(obj_info_node);
                slist_add_head(&slab_info->objects, obj_info_node);
                obj_info = (void *) obj_info + object_size;
        }

        /* Assign pointers to slab info and object cache in the pages */
        for (i = 0; i < 1ULL << object_cache->page_order; i++, slab_page++) {
                slab_page->slab_info = slab_info;
                slab_page->object_cache = object_cache;
                slab_page->malloc_size = clog2l(max(object_size - 1, 16ULL));
        }

        /* Add our slab to the linked list of the cache */
        dlist_init(&slab_info->node);
        dlist_add_head(&object_cache->slabs, &slab_info->node);

        return slab_info;
}


void *
object_cache_alloc(struct object_cache *cache, unsigned int flags)
{
        struct slab_info *slab_info;
        struct slab_object_info *object;
        struct page *slab_page;
        bool irq_flags;

        spinlock_irq(&cache->lock, &irq_flags);

try_alloc:
        for_each_dlist_entry(&cache->slabs, slab_info_) {
                slab_info = dlist_entry(slab_info_, struct slab_info, node);
                if (slab_info->objects_count == 0) {
                        continue;
                }

                object = slist_entry(slist_del_head(&slab_info->objects), struct slab_object_info, node);
                slab_info->objects_count--;

                if (cache->object_constructor) {
                        cache->object_constructor((void *) object);
                }

                if (flags & OBJECT_ALLOC_ZERO || (cache->flags & OBJECT_ALLOC_ZERO)) {
                        memset(object, 0, cache->object_real_size);
                }

                spinunlock_irq(&cache->lock, &irq_flags);
                return object;
        }

        slab_page = pages_alloc(cache->page_order, cache->page_alloc_flags);
        if (!slab_page) {
                /* XXXXXXXXXX: FIX THIS!!!!! */
                if (flags & OBJECT_ALLOC_NO_FAIL) {
                        extern void panic(const char *);
                        panic("mm: malloc no fail unimplemented\n");
                }
                spinunlock_irq(&cache->lock, &irq_flags);
                return nullptr;
        }

        object_cache_init_slab(cache, slab_page);
        goto try_alloc;
}


void
object_cache_free(struct object_cache *cache, void *object)
{
        struct page *object_page = virt_to_page(object);
        struct slab_info *slab_info;
        bool irq_flags;

        spinlock_irq(&cache->lock, &irq_flags);

        if (object_page->object_cache != cache) {
                print("mm: BUG: object_cache_free: %p does not belong to cache %s/%zu\n",
                      object, cache->name, cache->object_size);
                spinunlock_irq(&cache->lock, &irq_flags);
                return;
        }

        slab_info = object_page->slab_info;

        if (cache->object_destructor) {
                cache->object_destructor(object);
        }

        slist_add_head(&slab_info->objects, (struct slist_node *) object);
        slab_info->objects_count++;

        if (slab_info->objects_count >= slab_info->objects_count_max) {
                dlist_del(&slab_info->node);
                pages_free(slab_info->page);
        }
        
        spinunlock_irq(&cache->lock, &irq_flags);
}

/*
 * 16, 32, 64, 128, 256, 512, 1024, 2048, 4096: these are common sizes for
 * malloc'ed objects.
 */
#define MALLOC_ORDERS 9
static struct object_cache malloc_caches[MALLOC_ORDERS];


void
malloc_init(void)
{
        size_t i;
        for (i = 0; i < MALLOC_ORDERS; i++) {
                object_cache_init(&malloc_caches[i], "malloc", 1 << (4 + i),
                        1 << (4 + i), nullptr, nullptr, 0);
        }
}


void *
malloc(size_t n, unsigned int flags)
{
        size_t obj_size = clog2l(max(n - 1, 16ULL)),    /* 2^obj_size object size */
               cache = obj_size - 4;                    /* Which cache to select */
        struct page *page;
        void *ret = nullptr;

        if (cache >= MALLOC_ORDERS) {
                page = pages_alloc(obj_size - 12, flags & PAGES_ALLOC_MASK);
                if (page) {
                        page->malloc_size = obj_size;
                        ret = page_map(page);
                }
        } else {
                ret = object_cache_alloc(&malloc_caches[cache], flags);
        }

        return ret;
}


void
free(void *ptr)
{
        struct page *page;

        if (!ptr) {
                return;
        }


        page = virt_to_page(ptr);

        if (page->malloc_size >= MALLOC_ORDERS + 4) {
                pages_free(page);
                return;
        }

        object_cache_free(page->object_cache, ptr);
        return;
}
