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


#include <vm/vaccelerator.h>
#include <vm/vm.h>


static int
vaccelerator_vobject_init(struct vobject *vobject)
{
        struct vaccelerator *vaccelerator = (struct vaccelerator *) vobject;

        /* Only one accelerator per virtual machine */
        if (vobject->vm->accelerator) {
                return -ERROR_INVALID_VALUE;
        }

        vobject->vm->accelerator = vaccelerator;

        return 0;
}


static struct vtype vaccelerator_type = {
        .name = "vaccelerator",
        .abstract = true,

        .vinterface_size = sizeof(struct vaccelerator_interface),

        .vobject_size = sizeof(struct vaccelerator),
        .vobject_init = vaccelerator_vobject_init
};


int
vm_vaccelerator_vtype_register(void)
{
        return vtype_register(&vaccelerator_type);
}