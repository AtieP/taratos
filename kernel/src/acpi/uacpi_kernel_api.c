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


#include <arch.h>
#include <mm/mm.h>
#include <drivers/pci/pci.h>
#include <lib/atomic.h>
#include <lib/print.h>
#include <time.h>
#include <lib/semaphore.h>
#include <panic.h>

#include <irq.h>
#include <acpi/acpi.h>
#include <uacpi/uacpi.h>


extern void *acpi_rsdp;


static uacpi_status
error_to_uacpi_status(int error)
{
        switch (error) {
                case 0:
                        return UACPI_STATUS_OK;
                case -ERROR_INVALID_VALUE:
                        return UACPI_STATUS_INVALID_ARGUMENT;
                case -ERROR_OUT_OF_MEMORY:
                        return UACPI_STATUS_OUT_OF_MEMORY;             
                case -ERROR_UNIMPLEMENTED:
                        return UACPI_STATUS_UNIMPLEMENTED;
                default:
                        return UACPI_STATUS_DENIED;
        }
}


uacpi_status
uacpi_kernel_get_rsdp(uacpi_phys_addr *out_rsdp_address)
{
        *out_rsdp_address = phys_rvmap(acpi_rsdp);
        return UACPI_STATUS_OK;
}


void *
uacpi_kernel_map(uacpi_phys_addr addr, uacpi_size len)
{
        paddr_t paddr     = align_down(addr, PAGE_SIZE),
                paddr_end = align_up(addr + len, PAGE_SIZE); 
        vaddr_t vaddr     = (vaddr_t) phys_map(paddr),
                vaddr_end = (vaddr_t) phys_map(paddr_end);

        /*
         * WB caching is assumed. Hope MTRRs/other architecture-specific
         * actually recognize the backing memory as UC, if it's the real case.
         */

        if (kernel_address_space_map_io(
                vaddr, vaddr_end, paddr, paddr_end,
                AS_REGION_READ | AS_REGION_WRITE
        ) < 0) {
                return nullptr;
        }

        return phys_map(addr);
}


void
uacpi_kernel_unmap(void *addr, uacpi_size len)
{
        /*
         * Does not seem to be used in the uacpi core as of 74ea1f.
         * Moreover, here we would have to be careful to not unmap HHDM
         * regions.
         * TODO: maybe implement a vmalloc equivalent?
         */
        (void) addr;
        (void) len;
        return;
}


void
uacpi_kernel_log(uacpi_log_level level, const uacpi_char *str)
{
        (void) level;
        print(str);
}


uacpi_status
uacpi_kernel_pci_device_open(uacpi_pci_address address, uacpi_handle *handle)
{
        /* TODO: this is ugly. */
        *handle = (void *) (uintptr_t) pci_sbdf(address.segment, address.bus, address.device, address.function);
        return UACPI_STATUS_OK;
}


void
uacpi_kernel_pci_device_close(uacpi_handle handle)
{
        (void) handle;
}


#define uacpi_kernel_pci_read(size, suffix)                                                     \
uacpi_status                                                                                    \
uacpi_kernel_pci_read##size(uacpi_handle device, uacpi_size offset, uacpi_u##size *value)       \
{                                                                                               \
        u32 sbdf = (u32) (uintptr_t) device;                                                    \
        *value = pci_cfg_read##suffix##_raw(sbdf, offset);                                      \
        return UACPI_STATUS_OK;                                                                 \
}


uacpi_kernel_pci_read(8, b)
uacpi_kernel_pci_read(16, w)
uacpi_kernel_pci_read(32, d)


#define uacpi_kernel_pci_write(size, suffix)                                                    \
uacpi_status                                                                                    \
uacpi_kernel_pci_write##size(uacpi_handle device, uacpi_size offset, uacpi_u##size value)       \
{                                                                                               \
        u32 sbdf = (u32) (uintptr_t) device;                                                    \
        pci_cfg_write##suffix##_raw(sbdf, value, offset);                                       \
        return UACPI_STATUS_OK;                                                                 \
}


uacpi_kernel_pci_write(8, b)
uacpi_kernel_pci_write(16, w)
uacpi_kernel_pci_write(32, d)


uacpi_status
uacpi_kernel_io_map(uacpi_io_addr base, uacpi_size len, uacpi_handle *out_handle)
{
      /* Nothing special to do (unless someday in the unforeseable future I port to another arch) */
      (void) base;
      (void) len;
      (void) out_handle;
      *out_handle = (void *) (uintptr_t) base;
      return UACPI_STATUS_OK;
}


void
uacpi_kernel_io_unmap(uacpi_handle handle)
{
        (void) handle;
}


#define uacpi_kernel_io_read(size, suffix)                                                      \
uacpi_status                                                                                    \
uacpi_kernel_io_read##size(uacpi_handle base, uacpi_size offset, uacpi_u##size *out_value)      \
{                                                                                               \
        *out_value = in##suffix((u16) (uintptr_t) base + offset);                               \
        return UACPI_STATUS_OK;                                                                 \
}


uacpi_kernel_io_read(8, b)
uacpi_kernel_io_read(16, w)
uacpi_kernel_io_read(32, d)


#define uacpi_kernel_io_write(size, suffix)                                                     \
uacpi_status                                                                                    \
uacpi_kernel_io_write##size(uacpi_handle base, uacpi_size offset, uacpi_u##size in_value)       \
{                                                                                               \
        out##suffix((u16) (uintptr_t) base + offset, in_value);                                 \
        return UACPI_STATUS_OK;                                                                 \
}


uacpi_kernel_io_write(8, b)
uacpi_kernel_io_write(16, w)
uacpi_kernel_io_write(32, d)


void *
uacpi_kernel_alloc(uacpi_size size)
{
        return malloc(size, 0);
}


void *
uacpi_kernel_alloc_zeroed(uacpi_size size)
{
        return malloc(size, OBJECT_ALLOC_ZERO);
}


void
uacpi_kernel_free(void *mem)
{
        free(mem);
}


uacpi_u64
uacpi_kernel_get_nanoseconds_since_boot(void)
{
        return volatile_read(ms_since_boot) * 1000000;
}


void
uacpi_kernel_stall(uacpi_u8 usec)
{
        arch_stall(usec);
}


void
uacpi_kernel_sleep(uacpi_u64 msec)
{
        timer_sleep(msec);
}


uacpi_handle
uacpi_kernel_create_mutex(void)
{
        struct mutex *mutex = malloc(sizeof(struct mutex), 0);
        if (!mutex) {
                return nullptr;
        }

        mutex_init(mutex);
        return mutex;
}


void
uacpi_kernel_free_mutex(uacpi_handle mutex)
{
        free(mutex);
}


uacpi_handle
uacpi_kernel_create_event(void)
{       
        struct semaphore *sem = malloc(sizeof(struct semaphore), OBJECT_ALLOC_ZERO);
        if (!sem) {
                return nullptr;
        }

        semaphore_init(sem, 0);
        return sem;
}


void
uacpi_kernel_free_event(uacpi_handle sem)
{
        free(sem);
}


uacpi_thread_id
uacpi_kernel_get_thread_id(void)
{
        return current_task();
}


uacpi_status
uacpi_kernel_acquire_mutex(uacpi_handle mutex, uacpi_u16 ms_timeout)
{
        bool acquired;

        if (ms_timeout == 0) {
                acquired = mutex_trylock(mutex);
        } else if (ms_timeout < 0xffff) {
                acquired = mutex_lock_timed(mutex, ms_timeout);
        } else {
                acquired = mutex_lock(mutex, false);
        }

        return acquired ? UACPI_STATUS_OK : UACPI_STATUS_TIMEOUT;
}


void
uacpi_kernel_release_mutex(uacpi_handle mutex)
{
        mutex_unlock(mutex);
}


uacpi_bool
uacpi_kernel_wait_for_event(uacpi_handle sem, uacpi_u16 ms_timeout)
{
        return semaphore_down_timed(sem, ms_timeout);
}


void
uacpi_kernel_signal_event(uacpi_handle sem)
{
        semaphore_up(sem);
}


void
uacpi_kernel_reset_event(uacpi_handle sem)
{
        semaphore_reset(sem);
}


uacpi_status
uacpi_kernel_handle_firmware_request(uacpi_firmware_request *req)
{
        if (req->type == UACPI_FIRMWARE_REQUEST_TYPE_BREAKPOINT) {
                print("uacpi: breakpoint!\n");
        } else {
                panic("uacpi: fatal\n");
        }

        return UACPI_STATUS_OK;
}


struct uacpi_irq_handler_data {
        uacpi_interrupt_handler handler;
        uacpi_handle ctx;
        unsigned int irq;
};


static void
uacpi_irq_handler(void *private_data)
{
        struct uacpi_irq_handler_data *irq_data = private_data;
        irq_data->handler(irq_data->ctx);
}



uacpi_status
uacpi_kernel_install_interrupt_handler(uacpi_u32 irq, uacpi_interrupt_handler handler,
                                       uacpi_handle ctx, uacpi_handle *out_irq_handler)
{
        int ret;
        unsigned int irq_nr = acpi_madt_irq_iso(irq);
        struct uacpi_irq_handler_data *irq_data;
        CPUSET_STATIC(irq_cpuset);
        cpuset_zero(&irq_cpuset);
        cpuset_set(&irq_cpuset, cpu_boot_id);

        irq_data = malloc(sizeof(struct uacpi_irq_handler_data), OBJECT_ALLOC_ZERO);
        if (!irq_data) {
                return UACPI_STATUS_OUT_OF_MEMORY;
        }

        irq_data->handler = handler;
        irq_data->ctx = ctx;
        irq_data->irq = irq_nr;

        /* Assumes it's an SCI */
        ret = irq_register("uacpi", irq_nr, uacpi_irq_handler, irq_data, IRQ_TRIGGER_LEVEL | IRQ_POLARITY_LOW,
                           &irq_cpuset);
        if (ret < 0) {
                free(irq_data);
                return error_to_uacpi_status(ret);
        }

        ret = irq_enable(irq_nr);
        if (ret < 0) {
                irq_unregister(irq_nr);
                return error_to_uacpi_status(ret);
        }

        *out_irq_handler = irq_data;

        return UACPI_STATUS_OK;
}


uacpi_status
uacpi_kernel_uninstall_interrupt_handler(uacpi_interrupt_handler handler, uacpi_handle irq_handle)
{
        (void) handler;
        int ret;
        struct uacpi_irq_handler_data *irq_data = irq_handle;

        ret = irq_disable(irq_data->irq);
        if (ret < 0) {
                return error_to_uacpi_status(ret);
        }

        irq_unregister(irq_data->irq);
        free(irq_data);

        return UACPI_STATUS_OK;
}


uacpi_handle
uacpi_kernel_create_spinlock(void)
{
        spinlock_t *spinlock = malloc(sizeof(spinlock_t), OBJECT_ALLOC_ZERO);
        if (!spinlock) {
                return nullptr;
        }
        spinlock_init(spinlock);
        return (uacpi_handle) spinlock;
}


void
uacpi_kernel_free_spinlock(uacpi_handle spinlock)
{
        free(spinlock);
}


uacpi_cpu_flags
uacpi_kernel_lock_spinlock(uacpi_handle spinlock)
{
        bool irq_flags;
        spinlock_irq(spinlock, &irq_flags);
        return irq_flags;
}


void
uacpi_kernel_unlock_spinlock(uacpi_handle spinlock, uacpi_cpu_flags cpu_flags)
{
        bool irq_flags = cpu_flags;
        spinunlock_irq(spinlock, &irq_flags);
}


uacpi_status
uacpi_kernel_schedule_work(uacpi_work_type work_type, uacpi_work_handler work_handler,
                           uacpi_handle ctx)
{
        print("enqueuing work\n");
        return error_to_uacpi_status(acpi_work_enqueue(work_type, work_handler, ctx));
}


uacpi_status
uacpi_kernel_wait_for_work_completion(void)
{
        acpi_work_barrier();
        return UACPI_STATUS_OK;
}


uacpi_interrupt_state
uacpi_kernel_disable_interrupts(void)
{
        uacpi_interrupt_state state = arch_cpu_irqs_enabled();
        
        arch_cpu_irqs_disable();

        return state;
}


void
uacpi_kernel_restore_interrupts(uacpi_interrupt_state state)
{
        if (state) {
                arch_cpu_irqs_enable();
        }
}

