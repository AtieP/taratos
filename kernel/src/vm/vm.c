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
#include "vm.h"
#include "vm_internal.h"


struct vm *
vm_create(void)
{
        struct vm *vm = malloc(sizeof(struct vm), OBJECT_ALLOC_ZERO);
        if (!vm) {
                return ERR_PTR(-ERROR_OUT_OF_MEMORY);
        }

        mutex_init(&vm->mutex);
        dlist_init(&vm->vcpus);
        dlist_init(&vm->vdevices);

        return vm;
}


int
vm_subsys_init(void)
{
        int err;

        err = vm_vtypes_init();
        if (err) {
                return err;
        }

        err = vm_vaccelerator_vtype_register();
        if (err) {
                return err;
        }

        err = vm_vcpu_vtype_register();
        if (err) {
                return err;
        }

        err = arch_vm_subsys_init();
        if (err) {
                return err;
        }

        return 0;
}
