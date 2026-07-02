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


#include <vm/vm.h>
#include <vm/vcpu.h>
#include "vm.h"


static int
x86_vcpu_vobject_init(struct vobject *vobject)
{
        struct x86_vcpu *vcpu = (struct x86_vcpu *) vobject;

        return 0;
}


static struct vtype x86_vcpu_vtype = {
        .name = "x86-vcpu",
        .parent = "vcpu",
        .abstract = true,

        .vobject_size = sizeof(struct x86_vcpu),
        .vobject_init = x86_vcpu_vobject_init
};


int
x86_vcpu_vtype_register(void)
{
        return vtype_register(&x86_vcpu_vtype);
}
