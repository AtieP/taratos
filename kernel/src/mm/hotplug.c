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
#include <task/task.h>
#include <task/work.h>
#include <lib/print.h>
#include <panic.h>


static struct work_queue *memory_hotplug_wq;


enum MemoryHotplugRequestType {
        MEMORY_HOTPLUG, MEMORY_HOTUNPLUG
};


struct memory_hotplug_request {
        enum MemoryHotplugRequestType type;
        int node_id;
        paddr_t start;
        paddr_t end;

        struct semaphore        *hotunplug_semaphore;
        bool                    *hotunplug_success;
        atomic_uint_t           *hotunplug_count;

        struct work_queue_work work;
};


/*
 * Each hotplug memory request, from physical address @start to @end implies:
 * - A memory map entry created, specially for range @start to @end.
 * - A memory block created, for this range again.
 * For simplicity, contiguous ranges are not merged in unique memory ranges,
 */


static void
memory_hotplug_process(struct memory_hotplug_request *request)
{
        size_t i;
        struct memmap_entry *entry = nullptr;

        /* If any memory map entry is spanned in start-end, do not do anything. */
        for (i = 0; i < memmap_count; i++) {
                entry = &memmap_boot[i];
                if (entry->start < request->start) {
                        continue;
                }
                if (entry->end <= request->start) {
                        break;
                }
                if (max(entry->start, request->start) < min(entry->end, request->end)) {
                        print("mm: hotplug insertion for node %d [%p-%p] fail: "
                              "memory map entry [%p-%p] is contained in the range\n",
                                request->node_id, request->start, request->end,
                                        entry->start, entry->end);
                        return;
                }
        }

        /* Create memory map entry */
        if (!memmap_shift_right(i)) {
                print("mm: hotplug insertion for node %d [%p-%p] fail: no space left "
                      "in memory map");
                return;
        }

        entry->type = MEMMAP_ENTRY_FREE;
        entry->start = request->start;
        entry->end = request->end;
        entry->mapped = false;
        nodeset_zero(&entry->nodeset_inserted);
        nodeset_zero(&entry->nodeset_initialized);

        node_insert_range(request->node_id, request->start, request->end,
                          MEMORY_BLOCK_PRESENT | MEMORY_BLOCK_HOTPLUGGABLE);

        if (kernel_address_space_map_mem(
                HHDM_BASE + request->start, HHDM_BASE + request->end,
                request->start, request->end, AS_REGION_READ | AS_REGION_WRITE)) {
                        print("mm: could not map hotplug memory [%p-%p] into kernel hhdm\n",
                                request->start, request->end);
                        return;
        }
        
        node_init_memory_blocks(request->node_id);
}


static void
memory_hotunplug_request_signal_completion(struct memory_hotplug_request *request)
{
        atomic_dec_fetch(request->hotunplug_count, memory_order_release);
        semaphore_up(request->hotunplug_semaphore);
}


static void
memory_hotunplug_request_signal_success(struct memory_hotplug_request *request)
{
        memory_hotunplug_request_signal_completion(request);
}


static void
memory_hotunplug_request_signal_failure(struct memory_hotplug_request *request)
{
        volatile_write(*request->hotunplug_success, false);
        memory_hotunplug_request_signal_completion(request);
}


static void
memory_hotunplug_request_signal_failure_raw(struct semaphore *sem, atomic_uint_t *count,
                                            bool *success)
{
        volatile_write(*success, false);
        atomic_dec_fetch(count, memory_order_release);
        semaphore_up(sem);
}


static struct memory_block *
memory_block_for_hotunplug_request(struct memory_hotplug_request *request)
{
        struct node *node;
        struct memory_block *block;
        size_t i, j;


        for (i = 0; i < nodes_count; i++) {
                node = &nodes[i];
                for (j = 0; j < CONFIG_MEMORY_BLOCKS_PER_NODE_MAX; j++) {
                        block = &node->memory_blocks[j];
                        if (!block->valid) {
                                continue;
                        }
                        if (max(block->start, request->start) < min(block->end, request->end)) {
                                if (request->start != block->start || request->end != block->end) {
                                        panic("mm: hotunplug invariant failed: hotunplug region "
                                        "[%p-%p] overlaps unevenly with some memory "
                                        "block [%p-%p]\n",
                                        request->start, request->end,
                                        block->start, block->end);
                                }
                                return block;
                        }
                }
        }

        print("mm: no hotunplug block found for [%p-%p]: continuing\n",
              request->start, request->end);

        return nullptr;
}


static void
memory_hotunplug_process(struct memory_hotplug_request *request)
{
        struct memory_block *block;

        block = memory_block_for_hotunplug_request(request);
        if (!block) {
                /* No memory block has been created for this range, so it means
                 * that it cannot have been used by the kernel at all. */
                memory_hotunplug_request_signal_success(request);
                return;
        }

        /* Disallow further allocations */
        volatile_write(block->flags, block->flags & ~MEMORY_BLOCK_PRESENT);
        spinlock(&block->free_list_lock);

        /* We now have full control */
        /* TODO: move blocks */

        memory_hotunplug_request_signal_failure(request);
}


static void
memory_hotplug_process_request(void *ptr)
{
        struct memory_hotplug_request *request = ptr;

        switch (request->type) {
                case MEMORY_HOTPLUG:
                        memory_hotplug_process(request);
                        break;
                case MEMORY_HOTUNPLUG:
                        memory_hotunplug_process(request);
                        break;
        }
}


int
memory_hotplug_insert_request(int node_id, paddr_t start, paddr_t end)
{
        struct memory_hotplug_request *request;

        if (!memory_hotplug_wq) {
                print("mm: cannot process hotplug request for node %u [%p-%p] (no work queue)\n",
                      node_id, start, end);
                return -ERROR_INVALID_VALUE;
        }

        request = malloc(sizeof(struct memory_hotplug_request), OBJECT_ALLOC_ZERO);
        if (!request) {
                print("mm: cannot allocate hotplug request for node %u [%p-%p]\n",
                      node_id, start, end);
                return -ERROR_OUT_OF_MEMORY;
        }

        request->type = MEMORY_HOTPLUG;
        request->start = start;
        request->end = end;
        request->node_id = node_id;

        work_init(&request->work, memory_hotplug_process_request, request);
        work_queue_enqueue_work(memory_hotplug_wq, &request->work);

        return 0;
}


/*
 * Removes a block of memory from the system's allocators, on request
 * for hotunplug.
 * @start: start of the memory range
 * @end: end of the memory range
 * @hotunplug_semaphore: semaphore on which an up will be invoked once the
 *                       request is completed
 * @hotunplug_success:   boolean variable which will be set to false if
 *                       the request block could not be removed from the system.
 * @hotunplug_count:     atomic unsigned integer which will be decremented
 *                       once the request is completed, using release semantics.
 */
void
memory_hotplug_remove_request(paddr_t start, paddr_t end,
                              struct semaphore *hotunplug_semaphore,
                              bool *hotunplug_success,
                              atomic_uint_t *hotunplug_count)
{
        struct memory_hotplug_request *request;

        if (!memory_hotplug_wq) {
                print("mm: cannot process hotunplug request for [%p-%p] (no work queue)\n",
                      start, end);
                goto error_no_wq;
        }

        request = malloc(sizeof(struct memory_hotplug_request), OBJECT_ALLOC_ZERO);
        if (!request) {
                print("mm: cannot allocate hotunplug request for [%p-%p]\n",
                      start, end);
                goto error_no_mem;
        }

        request->type = MEMORY_HOTUNPLUG;
        request->start = start;
        request->end = end;
        request->hotunplug_semaphore = hotunplug_semaphore;
        request->hotunplug_success = hotunplug_success;
        request->hotunplug_count = hotunplug_count;

        work_init(&request->work, memory_hotplug_process_request, request);
        work_queue_enqueue_work(memory_hotplug_wq, &request->work);

        return;

error_no_mem:
error_no_wq:
        memory_hotunplug_request_signal_failure_raw(
                hotunplug_semaphore, hotunplug_count, hotunplug_success
        );
}


static void
memory_hotplug_request_destroy(struct work_queue *, struct work_queue_work *work)
{
        struct memory_hotplug_request *request = work->private_data;
        free(request);
}


int
memory_hotplug_init(void)
{
        struct work_queue_create wq;

        wq.name = "Memory Hotplug Work";
        wq.cpu_affinity = nullptr;
        wq.work_destroy = memory_hotplug_request_destroy;

        memory_hotplug_wq = work_queue_create(&wq);

        if (IS_ERR_PTR(memory_hotplug_wq)) {
                return PTR_ERR(memory_hotplug_wq);
        }

        return 0;
}
