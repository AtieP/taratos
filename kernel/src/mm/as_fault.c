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
#include <panic.h>
#include <lib/print.h>


static bool
fault_verify_permissions(struct address_space_region *region, struct address_space_fault *fault)
{
        bool valid = true;

        if (fault->read) {
                valid = valid && (region->flags & AS_REGION_READ);
        }

        if (fault->write) {
                valid = valid && (region->flags & AS_REGION_WRITE);
        }

        if (fault->exec) {
                valid = valid && (region->flags & AS_REGION_CODE);
        }

        return valid;
}


static bool
address_space_fault_anon(struct task *task, struct address_space_region *region,
                        struct address_space_fault *fault)
{
        struct page *page;
        int err;
        vaddr_t vaddr = align_down(fault->fault_addr, PAGE_SIZE);

        if (fault->present) {
                panic("mm: Faulting on a present page for an anonymous mapping\n");
        }

        page = pages_alloc(0, PAGES_ALLOC_ZERO);
        if (!page) {
                print("mm: Unimplemented OOM on anonymous mapping fault\n");
                return false;
        }

        err = arch_address_space_region_anon_map_page(task, region, vaddr, page);
        if (err) {
                print("mm: Unimplement arch OOM on anonymous mapping fault\n");
                return false;
        }

        if (region->notifier && region->notifier->mapped_in_anon) {
                region->notifier->mapped_in_anon(region, vaddr, page);
        }

        return true;
}


static void
address_space_unhandled_fault(struct address_space_fault *fault)
{
        struct task *task = current_task();

        if (task->task_type != TASK_USER) {
                panic("mm: kernel task has accessed invalid address %p at %p\n", fault->fault_addr, fault->fault_pc);
        }

        print("mm: unhandled fault, addr %p pc %p task %p\n", fault->fault_addr, fault->fault_pc, task->comm);
}


void
address_space_current_handle_fault(struct address_space_fault *fault)
{
        struct task *task = current_task();
        struct address_space *as = nullptr;
        struct address_space_region *as_region;
        bool user_range, kernel_range, result;

        user_range = USER_BASE <= fault->fault_addr && fault->fault_addr <= USER_END;
        kernel_range = KERNEL_BASE <= fault->fault_addr && fault->fault_addr <= KERNEL_END;

        /*
         * In user space, it is only allowed to access addresses
         * in the user range
         */
        if (fault->user && !user_range) {
                return address_space_unhandled_fault(fault);
        }

        /*
         * The kernel address space is common to all tasks in the system,
         * and accessing an address comprised in its range is equivalent to
         * using the address space struct created specially for it.
         * 
         * VCPU and user tasks have their own address space, while the kernel
         * tasks' address space point to the kernel address space.
         */
        if (user_range) {
                as = task->address_space;
        } else if (kernel_range) {
                as = &kernel_address_space;
        }

        if (!as) {
                return address_space_unhandled_fault(fault);
        }

        if (as == &kernel_address_space && user_range) {
                if (fault->fault_addr <= PAGE_SIZE) {
                        panic("mm: Kernel task is accessing a null pointer (%p) at (%p)\n",
                              fault->fault_addr, fault->fault_pc);
                } else {
                        panic("mm: Kernel task is attempting to access user memory (%p) at (%p)\n",
                              fault->fault_addr, fault->fault_pc);
                }
        }

        address_space_lock(as);

        as_region = address_space_region_find(as, fault->fault_addr);
        if (!as_region) {
                address_space_unlock(as);
                return address_space_unhandled_fault(fault);
        }

        if (!fault_verify_permissions(as_region, fault)) {
                address_space_unlock(as);
                return address_space_unhandled_fault(fault);
        }

        switch (as_region->type) {
                case AS_REGION_MEM:
                case AS_REGION_IO:
                        panic("mm: Cannot fault on memory/IO address space region\n");
                        break;
                case AS_REGION_ANON:
                        result = address_space_fault_anon(task, as_region, fault);
                        break;
                case AS_REGION_FILE:
                        panic("mm: not implemented fault on file mapping\n");
                default:
                        panic("mm: unknown region type on fault\n");
        }

        address_space_unlock(as);

        if (!result) {
                return address_space_unhandled_fault(fault);
        }
}

