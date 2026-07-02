#include <task/task.h>
#include <mm/mm.h>
#include <acpi/acpi.h>
#include <lib/print.h>
#include <lib/semaphore.h>
#include <uacpi/resources.h>
#include <uacpi/utilities.h>
#include <uacpi/notify.h>


static void
print_slit(struct acpi_slit *slit)
{
        u64 i, j;

        print("acpi: ------ Printing SLIT Table ------\n");
        print("acpi:  Number of localities: %lu\n", slit->num_localities);

        for (i = 0; i < slit->num_localities; i++) {
                print("acpi:  ");
                for (j = 0; j < slit->num_localities; j++) {
                        print(" %02d ", slit->matrix[i * slit->num_localities + j]);
                }
                print("\n");
        }
}



static void
memory_setup_early_fake(void)
{
        node_init(0, 0);
        node_insert_range(0, memmap_floor_usable, memmap_ceiling_usable,
                          MEMORY_BLOCK_PRESENT);
}


static void
memory_setup_early_nodes_init(void *ent, void *private_data)
{
        (void) private_data;
        struct acpi_srat_memory_affinity *entry = ent;
        static unsigned int node_id = 0;

        if (!(entry->flags & ACPI_SRAT_MEMORY_ENABLED)) {
                return;
        }

        /*
         * We can have multiple SRAT entries, describing multiple
         * regions of a proximity domain
         */
        if (node_get_by_hw_id(entry->proximity_domain)) {
                return;
        }

        node_init(node_id, entry->proximity_domain);
        node_id++;
}


static void
memory_setup_early_nodes_insert_ranges(void *ent, void *private_data)
{
        (void) private_data;
        struct acpi_srat_memory_affinity *entry = ent;
        struct node *node;
        unsigned int flags = 0;

        if (!(entry->flags & ACPI_SRAT_MEMORY_ENABLED)) {
                return;
        }

        if (entry->flags & ACPI_SRAT_MEMORY_HOTPLUGGABLE) {
                flags |= MEMORY_BLOCK_HOTPLUGGABLE;
        }

        if (entry->flags & ACPI_SRAT_MEMORY_NON_VOLATILE) {
                flags |= MEMORY_BLOCK_NV;
        }

        /*
         * For now, we will only consider "normal" memory blocks
         * as present on the system, since the other types
         * require some extra setup, which is only possible after the
         * entire driver and ACPI subsystem is initialized.
         */
        if (!flags) {
                flags |= MEMORY_BLOCK_PRESENT;
        }

        node = node_get_by_hw_id(entry->proximity_domain);
        if (!node) {
                print("acpi: warning: invalid proximity id %u for memory "
                      "range [%p-%p]\n", entry->proximity_domain,
                      entry->address, entry->address + entry->length);
                return;
        }

        node_insert_range(node->id, entry->address, entry->address + entry->length,
                          flags);
}


static void
memory_setup_early_real(struct acpi_srat *srat, struct acpi_slit *slit)
{
        (void) slit;
        void *srat_entries = (void *) srat + sizeof(*srat);
        size_t srat_entries_len = srat->hdr.length - sizeof(*srat);

        /* TODO: distance information */
                       
        acpi_table_entry_headers_iter(
                srat_entries, srat_entries_len, ACPI_SRAT_ENTRY_TYPE_MEMORY_AFFINITY,
                memory_setup_early_nodes_init, nullptr
        );
        acpi_table_entry_headers_iter(
                srat_entries, srat_entries_len, ACPI_SRAT_ENTRY_TYPE_MEMORY_AFFINITY,
                memory_setup_early_nodes_insert_ranges, nullptr
        );
}


void
acpi_memory_setup_early(void)
{
        struct acpi_srat *srat = acpi_table_get(ACPI_SRAT_SIGNATURE);
        struct acpi_slit *slit = acpi_table_get(ACPI_SLIT_SIGNATURE);

        if (slit) {
                print_slit(slit);
        }

        if (!srat) {
                memory_setup_early_fake();
        } else {
                memory_setup_early_real(srat, slit);
        }
}


static bool
memory_device_sta_is_inserted(uacpi_u32 sta)
{
        u32 mask = ACPI_STA_RESULT_DEVICE_PRESENT | ACPI_STA_RESULT_DEVICE_ENABLED
                   | ACPI_STA_RESULT_DEVICE_FUNCTIONING;
        return (sta & mask) == mask;
}


static void
memory_device_resources_insert(const uacpi_char *path, int node_id, uacpi_resources *resources)
{
        uacpi_resource *res;
        uacpi_resource_address32 *a32;
        uacpi_resource_address64 *a64;

        /*
         * The ACPI spec says that memory devices should have Extended Address Space
         * Descriptors in the _CRS, however, QEMU only provides Qword or Dword.
         */

        res = resources->entries;

        while (res->type != UACPI_RESOURCE_TYPE_END_TAG) {
                switch (res->type) {
                        case UACPI_RESOURCE_TYPE_ADDRESS32:
                                a32 = &res->address32;
                                memory_hotplug_insert_request(node_id, a32->minimum, (paddr_t) a32->maximum + 1);
                                break;
                        case UACPI_RESOURCE_TYPE_ADDRESS64:
                                a64 = &res->address64;
                                memory_hotplug_insert_request(node_id, a64->minimum, a64->maximum + 1);
                                break;
                        case UACPI_RESOURCE_TYPE_ADDRESS64_EXTENDED:
                                print("acpi: Congratulations! Your ACPI memory device at "
                                      "%s is ACPI-compliant, but unfortunately, we only "
                                      "support Qword and Dword memory descriptors in _CRS.",
                                      path);
                                break;
                        default:
                                print("acpi: unknown resource type %x for memory device %s\n",
                                      res->type, path);
                                break;
                }

                res = UACPI_NEXT_RESOURCE(res);
        }
}


static int
memory_device_insert(uacpi_namespace_node *node)
{
        uacpi_u64 pxm;
        uacpi_u32 sta;
        uacpi_status status;
        uacpi_resources *resources;
        const uacpi_char *path = uacpi_namespace_node_generate_absolute_path(node);
        struct node *mem_node;

        if (uacpi_unlikely_error(status = uacpi_eval_sta(node, &sta))) {
                print("acpi: could not evaluate _STA of memory device %s: %s\n",
                      path, uacpi_status_to_string(status));
                goto error_sta;
        }

        if (!memory_device_sta_is_inserted(sta)) {
                print("acpi: insertion request for non-enabled memory device %s\n", path);
                goto error_sta;
        }

        if (uacpi_unlikely_error(status = uacpi_eval_simple_integer(node, "_PXM", &pxm))) {
                print("acpi: could not evaluate _PXM of memory device %s: %s\n",
                      path, uacpi_status_to_string(status));
                goto error_pxm;
        }

        mem_node = node_get_by_hw_id((u32) pxm);
        if (!mem_node) {
                print("acpi: could not match proximity %lu of memory device %s "
                      "to a boot registered node: maybe hotplug region was not in "
                      "the SRAT?\n", pxm, path);
                goto error_pxm;
        }

        if (uacpi_unlikely_error(status = uacpi_get_current_resources(node, &resources))) {
                print("acpi: could not evaluate _CRS of memory device %s: %s\n",
                      path, uacpi_status_to_string(status));
                goto error_crs;
        }

        memory_device_resources_insert(path, mem_node->id, resources);

        uacpi_free_resources(resources);
        uacpi_free_absolute_path(path);

        return 0;

error_crs:
error_pxm:
error_sta:
        uacpi_free_absolute_path(path);
        return -1;
}


static uacpi_status
memory_device_notify_insert(uacpi_namespace_node *node)
{
        int err;

        acpi_device_insert_in_progress(node);

        err = memory_device_insert(node);

        if (!err) {
                acpi_device_insert_successful(node);
        } else {
                acpi_device_insert_failure(node);
        }

        return UACPI_STATUS_OK;
}


static unsigned int
memory_device_resources_count(uacpi_resources *resources)
{
        uacpi_resource *res;
        unsigned int count = 0;

        res = resources->entries;
        while (res->type != UACPI_RESOURCE_TYPE_END_TAG) {
                switch (res->type) {
                        case UACPI_RESOURCE_TYPE_ADDRESS32:
                        case UACPI_RESOURCE_TYPE_ADDRESS64:
                                count++;
                                break;
                        default:
                                break;
                }
                res = UACPI_NEXT_RESOURCE(res);
        }

        return count;
}


static void
memory_device_resources_eject(uacpi_resources *resources, struct semaphore *hotunplug_semaphore,
                              bool *hotunplug_success, atomic_uint_t *hotunplug_count)
{
        uacpi_resource *res;
        uacpi_resource_address32 *a32;
        uacpi_resource_address64 *a64;

        /* Pass these resources to the memory manager for ejection */
        res = resources->entries;
        while (res->type != UACPI_RESOURCE_TYPE_END_TAG) {
                switch (res->type) {
                        case UACPI_RESOURCE_TYPE_ADDRESS32:
                                a32 = &res->address32;
                                memory_hotplug_remove_request(a32->minimum, (paddr_t) a32->maximum + 1,
                                                              hotunplug_semaphore, hotunplug_success, hotunplug_count);
                                break;
                        case UACPI_RESOURCE_TYPE_ADDRESS64:
                                a64 = &res->address64;
                                memory_hotplug_remove_request(a64->minimum, a64->maximum + 1,
                                                              hotunplug_semaphore, hotunplug_success, hotunplug_count);
                                break;
                        default:
                                break;
                }

                res = UACPI_NEXT_RESOURCE(res);
        }
}


static void
memory_device_eject(uacpi_namespace_node *node, bool os_initiated)
{
        const uacpi_char *path = uacpi_namespace_node_generate_absolute_path(node);
        uacpi_status status;
        uacpi_resources *resources;
        struct semaphore hotunplug_semaphore;
        bool hotunplug_success;
        atomic_uint_t hotunplug_count;

        if (os_initiated) {
                if (acpi_device_eject_in_progress(node, true)) {
                        print("acpi: Failure communicating ejection progress to "
                              "memory device %s\n", path);
                        goto error_eject_progress;
                }
        }

        if (uacpi_unlikely_error(status = uacpi_get_current_resources(node, &resources))) {
                print("acpi: Could not evaluate _CRS of ejecting memory device %s: %s\n",
                      path, uacpi_status_to_string(status));
                goto error_crs;
        }


        hotunplug_success = true;
        hotunplug_count   = (atomic_uint_t) memory_device_resources_count(resources);
        semaphore_init(&hotunplug_semaphore, 0);

        memory_device_resources_eject(resources, &hotunplug_semaphore, &hotunplug_success, &hotunplug_count);

        while (atomic_read(&hotunplug_count, memory_order_acquire)) {
                semaphore_down(&hotunplug_semaphore, false);
        }

        if (hotunplug_success) {
                acpi_device_eject_method(node, 0, true);
        } else {
                acpi_device_eject_failure(node, os_initiated);
        }

        uacpi_free_resources(resources);
        uacpi_free_absolute_path(path);

        return;

error_crs:
error_eject_progress:
        uacpi_free_absolute_path(path);
        acpi_device_eject_failure(node, os_initiated);
}


static uacpi_status
memory_device_notify_eject(uacpi_namespace_node *node)
{
        memory_device_eject(node, false);
        return UACPI_STATUS_OK;
}


static uacpi_status
memory_device_notify(uacpi_handle, uacpi_namespace_node *node, uacpi_u64 value)
{
        const uacpi_char *path;

        switch (value) {
                case 1:
                        return memory_device_notify_insert(node);
                case 3:
                        return memory_device_notify_eject(node);
                default:
                        path = uacpi_namespace_node_generate_absolute_path(node);
                        acpi_device_unrecognized_notify(node, value);
                        print("acpi: unknown notify value %x for memory device %s\n",
                              value, path);
                        return UACPI_STATUS_OK;
        }

}


static uacpi_iteration_decision
acpi_memory_device_setup(void *, uacpi_namespace_node *node, uacpi_u32)
{
        const uacpi_char *pnp_id_list[2] = {
                "PNP0C80", UACPI_NULL
        }, *path;
        uacpi_u32 sta;
        uacpi_status status;

        if (!uacpi_device_matches_pnp_id(node, pnp_id_list)) {
                return UACPI_ITERATION_DECISION_CONTINUE;
        }

        path = uacpi_namespace_node_generate_absolute_path(node);

        /*
         * Only going to consider hotpluggable memory devices. Those that are
         * not, their memory ranges should have been already described in the
         * memory map.
         */
        if (uacpi_unlikely_error(status = uacpi_namespace_node_find(node, "_EJ0", nullptr))) {
                if (status == UACPI_STATUS_NOT_FOUND) {
                        print("acpi: not considering non-hotplug memory device %s\n", path);
                } else {
                        print("acpi: error searching for _EJ0 for memory device %s: %s\n",
                              path, uacpi_status_to_string(status));
                }
                goto error_no_hotplug;
        }

        if (uacpi_unlikely_error(status = uacpi_eval_sta(node, &sta))) {
                print("acpi: error evaluating _STA for memory device %s: %s\n",
                      path, uacpi_status_to_string(status));
                goto error_eval_sta;
        }

        if (uacpi_unlikely_error(status = uacpi_install_notify_handler(node,
                                          memory_device_notify, nullptr))) {
                print("acpi: error attaching notify handler for memory device %s; %s\n",
                      path, uacpi_status_to_string(status));
                goto error_install_notify;
        }

        print("acpi: Memory device at %s, _STA: %x\n", path, sta);

        uacpi_free_absolute_path(path);

        if (memory_device_sta_is_inserted(sta)) {
                memory_device_notify_insert(node);
        }

        return UACPI_ITERATION_DECISION_CONTINUE;

error_eval_sta:
error_install_notify:
error_no_hotplug:
        uacpi_free_absolute_path(path);
        return UACPI_ITERATION_DECISION_CONTINUE;
}


void
acpi_memory_setup(void)
{
        uacpi_namespace_for_each_child(uacpi_namespace_root(),
                acpi_memory_device_setup, nullptr, UACPI_OBJECT_DEVICE_BIT, UACPI_MAX_DEPTH_ANY, nullptr);
}

