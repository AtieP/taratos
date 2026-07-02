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


#include "vobject.h"
#include <mm/mm.h>
#include <lib/print.h>
#include <lib/string.h>


static struct dlist_node vtypes;


static struct vtype *
vtype_find(const char *name)
{
        struct vtype *vtype;

        for_each_dlist_entry(&vtypes, vtype_) {
                vtype = dlist_entry(vtype_, struct vtype, node);
                if (!strcmp(vtype->name, name)) {
                        return vtype;
                }
        }

        return nullptr;
}


static size_t
vtype_vinterface_get_size(struct vtype *vtype)
{
        for (; vtype; vtype = vtype->parent_ptr) {
                if (!vtype->vinterface_size) {
                        continue;
                }
                return vtype->vinterface_size;
        }

        return 0;
}


static size_t
vtype_vobject_get_size(struct vtype *vtype)
{
        for (; vtype; vtype = vtype->parent_ptr) {
                if (!vtype->vobject_size) {
                        continue;
                }
                return vtype->vobject_size;
        }

        return 0;
}


static int
vtype_interface_init(struct vtype *vtype)
{
        size_t size;
        struct vinterface *vinterface;

        size = vtype_vinterface_get_size(vtype);
        if (!size) {
                return 0;
        }

        vinterface = malloc(size, OBJECT_ALLOC_ZERO);
        if (!vinterface) {
                return -ERROR_OUT_OF_MEMORY;
        }

        vinterface->vtype = vtype;

        vtype->vinterface = vinterface;

        for (; vtype; vtype = vtype->parent_ptr) {
                if (vtype->vinterface_init) {
                        vtype->vinterface_init(vtype->vinterface);
                }
        }

        return 0;
}


int
vtype_register(struct vtype *vtype)
{
        int err;
        struct vtype *parent = nullptr;

        if (vtype->parent) {
                parent = vtype_find(vtype->parent);
                if (!parent) {
                        print("vobject: could not find parent vtype %s for vtype %s\n",
                        vtype->parent, vtype->name);
                        return -ERROR_INVALID_VALUE;
                }
        }

        vtype->parent_ptr = parent;

        err = vtype_interface_init(vtype);
        if (err) {
                print("vobject: could not initialize interfaces for vtype %s\n",
                      vtype->name);
                return err;
        }

        dlist_add_tail(&vtypes, &vtype->node);
        return 0;
}


struct vobject *
vobject_create(const char *vtype_name, struct vm *vm, struct vobject *parent)
{
        struct vtype *vtype;
        struct vobject *vobject;
        size_t vobject_size;

        vtype = vtype_find(vtype_name);
        if (!vtype) {
                print("vobject: could not create vobject (vtype %s not found)\n", vtype_name);
                return ERR_PTR(-ERROR_INVALID_VALUE);
        }

        if (vtype->abstract) {
                print("vobject: could not create vobject (vtype %s is abstract)\n", vtype_name);
                return ERR_PTR(-ERROR_INVALID_VALUE);
        }

        vobject_size = vtype_vobject_get_size(vtype);
        if (!vobject_size) {
                /* Todo: implement something like BUG() */
                print("vmobject: buggy vtype %s, vobject size is 0\n",
                      vtype->name);
                vobject_size = sizeof(struct vobject);
        }

        vobject = malloc(vobject_size, OBJECT_ALLOC_ZERO);
        if (!vobject) {
                print("vobject: could not create vobject with vtype %s (out of memory)\n", vtype_name);
                return ERR_PTR(-ERROR_OUT_OF_MEMORY);
        }

        vobject->vtype = vtype;
        vobject->vinterface = vtype->vinterface;
        vobject->parent = parent;
        vobject->vm = vm;
        dlist_init(&vobject->children);
        dlist_init(&vobject->properties);

        if (parent) {
                dlist_add_tail(&parent->children, &vobject->node);
        }

        return vobject;
}


static struct vproperty_type *
vproperty_type_find_and_check(struct vtype *vtype, const char *name, enum VPropertyType type)
{
        struct vproperty_type *vprop;
        const char *vtype_name = vtype->name;
        unsigned int i;

        for (; vtype; vtype = vtype->parent_ptr) {
                for (i = 0; i < vtype->properties_nr; i++) {
                        vprop = &vtype->properties[i];
                        if (!strcmp(vprop->name, name)) {
                                if (vprop->type != type) {
                                        print("vobject: given %s, expected %s for property %s "
                                        "for vtype %s\n", vproperty_type_to_string(type),
                                                vproperty_type_to_string(vprop->type), name, vtype->name);
                                        return nullptr;
                                }

                                return vprop;
                        }
                }
        }

        print("vobject: unknown property %s for vtype %s and ascendants\n", name, vtype_name);
        return nullptr;
}


static bool
vproperty_in_vobject(struct vobject *vobject, const char *name)
{
        struct vproperty *vprop;

        for_each_dlist_entry(&vobject->properties, vprop_) {
                vprop = dlist_entry(vprop_, struct vproperty, node);
                if (!strcmp(vprop->name, name)) {
                        return true;
                }
        }

        return false;
}


static struct vproperty *
vproperty_alloc(const char *name, enum VPropertyType type, struct vproperty_type *vprop_type)
{
        struct vproperty *vprop = malloc(sizeof(struct vproperty), OBJECT_ALLOC_ZERO);
        if (!vprop) {
                return nullptr;
        }

        vprop->name = strdup(name);
        if (!vprop->name) {
                free(vprop);
                return nullptr;
        }
        vprop->type = type;
        vprop->vprop_type = vprop_type;

        return vprop;
}


static void
vproperty_insert(struct vobject *vobject, struct vproperty *vprop)
{
        dlist_add_tail(&vobject->properties, &vprop->node);
}


static int
vtype_default_property_add_to_vobject(struct vproperty_type *vprop_type, struct vobject *vobject)
{
        struct vproperty *vprop;
        int err = 0;

        vprop = vproperty_alloc(vprop_type->name, vprop_type->type, vprop_type);
        if (!vprop) {
                return -ERROR_OUT_OF_MEMORY;
        }

        switch (vprop_type->type) {
                case VPROPERTY_STRING:
                        if (vprop_type->default_string_fn) {
                                err = vprop_type->default_string_fn(vobject, &vprop->string);
                        } else {
                                vprop->string = vprop_type->default_string;
                        }
                        break;
                case VPROPERTY_INT:
                        if (vprop_type->default_integer_fn) {
                                err = vprop_type->default_integer_fn(vobject, &vprop->integer);
                        } else {
                                vprop->integer = vprop_type->default_integer;
                        }
                        break;
                case VPROPERTY_UINT:
                        if (vprop_type->default_uinteger_fn) {
                                err = vprop_type->default_uinteger_fn(vobject, &vprop->uinteger);
                        } else {
                                vprop->uinteger = vprop_type->default_uinteger;
                        }
                        break;
                default:
                        __unreachable();
        }

        if (err) {
                return err;
        }

        vproperty_insert(vobject, vprop);

        return 0;
}


static bool
vproperty_depends_value_check(struct vproperty_type *vprop_type, struct vproperty *depends_on_vprop, bool print_message)
{
        struct vproperty_type *depends_on_vprop_type = depends_on_vprop->vprop_type;
        bool invalid = false;

        switch (depends_on_vprop_type->type) {
                case VPROPERTY_STRING:
                        if (strcmp(depends_on_vprop->string, vprop_type->depends_value_string)) {
                                if (print_message) {
                                        print("vobject: property %s depends on the property %s, "
                                                "expected value of latter is %s\n", 
                                                depends_on_vprop->name,
                                                vprop_type->depends_value_string);
                                }
                                invalid = true;
                        }
                        break;
                case VPROPERTY_INT:
                        if (depends_on_vprop->integer != vprop_type->depends_value_integer) {
                                if (print_message) {
                                        print("vobject: property %s depends on the property %s, "
                                                "expected value of latter is %lld\n",
                                                depends_on_vprop->name,
                                                vprop_type->depends_value_integer);
                                }
                                invalid = true;
                        }
                        break;
                case VPROPERTY_UINT:
                        if (depends_on_vprop->uinteger != vprop_type->depends_value_uinteger) {
                                if (print_message) {
                                        print("vobject: property %s depends on the property %s, "
                                                "expected value of latter is %llu\n",
                                                depends_on_vprop->name,
                                                vprop_type->depends_value_uinteger);
                                }
                                invalid = true;
                        }
                        break;
                default:
                        __unreachable();
        }

        return !invalid;
}


static int
vtype_required_properties_in_vobject(struct vtype *vtype, struct vobject *vobject)
{
        struct vproperty_type *vprop_type;
        struct vproperty *depends;
        unsigned int i;
        bool missing = false;

        for (i = 0; i < vtype->properties_nr; i++) {
                vprop_type = &vtype->properties[i];
                if (!(vprop_type->flags & VPROPERTY_REQUIRED)) {
                        continue;
                }

                if (!vproperty_in_vobject(vobject, vprop_type->name)) {
                        if (vprop_type->flags & VPROPERTY_DEPENDS) {
                                depends = vobject_property_get(vobject, vprop_type->depends);
                                if (!depends) {
                                        continue;
                                }
                                if (vprop_type->depends_value_check) {
                                        if (!vproperty_depends_value_check(vprop_type, depends, false)) {
                                                continue;
                                        }
                                }
                        }

                        if ((vprop_type->flags & VPROPERTY_DEFAULT) == VPROPERTY_DEFAULT) {
                                vtype_default_property_add_to_vobject(vprop_type, vobject);
                        } else {
                                print("vobject: required %s property %s of vtype %s is not in vobject "
                                "instance of vtype %s\n",
                                vproperty_type_to_string(vprop_type->type),
                                vprop_type->name, vtype->name, vobject->vtype->name);
                                missing = true;
                        }
                }
        }

        return missing ? -ERROR_INVALID_VALUE : 0;
}


static int
vobject_check_dependent_properties(struct vobject *vobject)
{
        struct vproperty *vprop, *depends_on_vprop;
        struct vproperty_type *vprop_type;
        bool invalid = false;

        for_each_dlist_entry(&vobject->properties, vprop_) {
                vprop = dlist_entry(vprop_, struct vproperty, node);
                vprop_type = vprop->vprop_type;

                if (vprop_type->flags & VPROPERTY_DEPENDS) {
                        if (!(depends_on_vprop = vobject_property_get(vobject, vprop_type->depends))) {
                                print("vobject: property %s depends on the property %s, "
                                      "but the latter is not defined\n");
                                invalid = true;
                                continue;
                        }

                        if (vprop_type->depends_value_check) {
                                invalid = !vproperty_depends_value_check(vprop_type, depends_on_vprop, true);
                        }
                }
        }

        return invalid ? -ERROR_INVALID_VALUE : 0;
}


static int
vobject_instantiate_handle_required_properties(struct vobject *vobject)
{
        struct vtype *vtype;
        int err;
        bool missing = false;

        /* We won't bail out on ERROR_INVALID_VALUE, so that all errors are printed */
        for (vtype = vobject->vtype; vtype; vtype = vtype->parent_ptr) {
                err = vtype_required_properties_in_vobject(vtype, vobject);
                if (err != 0 && err != -ERROR_INVALID_VALUE) {
                        return err;
                }

                if (err == -ERROR_INVALID_VALUE) {
                        missing = true;
                }
        }

        return missing ? -ERROR_INVALID_VALUE : 0;
}


static int
vobject_instantiate_process_properties(struct vobject *vobject)
{
        struct vproperty *vprop;
        struct vproperty_type *vprop_type;
        int err = 0;

        for_each_dlist_entry(&vobject->properties, vprop_) {
                vprop = dlist_entry(vprop_, struct vproperty, node);
                vprop_type = vprop->vprop_type;
                switch (vprop->type) {
                        case VPROPERTY_STRING:
                                if (vprop_type->process_string) {
                                        err = vprop_type->process_string(vobject, vprop->string);
                                }
                                break;
                        case VPROPERTY_INT:
                                if (vprop_type->process_integer) {
                                        err = vprop_type->process_integer(vobject, vprop->integer);
                                }
                                break;
                        case VPROPERTY_UINT:
                                if (vprop_type->process_uinteger) {
                                        err = vprop_type->process_uinteger(vobject, vprop->uinteger);
                                }
                                break;
                        default:
                                __unreachable();
                }

                if (err) {
                        break;
                }
        }

        return err;
}


static int
vobject_instantiate_call_vtypes_init(struct vobject *vobject)
{
        struct vtype *vtype;
        int err;

        for (vtype = vobject->vtype; vtype; vtype = vtype->parent_ptr) {
                if (vtype->vobject_init) {
                        err = vtype->vobject_init(vobject);
                        if (err) {
                                return err;
                        }
                }
        }

        return 0;
}


int
vobject_instantiate(struct vobject *vobject)
{
        int err = 0;

        err = vobject_check_dependent_properties(vobject);
        if (err != 0 && err != -ERROR_INVALID_VALUE) {
                return err;
        }

        err = vobject_instantiate_handle_required_properties(vobject);
        if (err) {
                return err;
        }

        err = vobject_instantiate_process_properties(vobject);
        if (err) {
                return err;
        }

        err = vobject_instantiate_call_vtypes_init(vobject);
        if (err) {
                return err;
        }

        return 0;
}


struct vproperty *
vobject_property_get(struct vobject *vobject, const char *name)
{
        struct vproperty *vprop;

        for_each_dlist_entry(&vobject->properties, vprop_) {
                vprop = dlist_entry(vprop_, struct vproperty, node);
                if (!strcmp(vprop->name, name)) {
                        return vprop;
                }
        }

        return nullptr;
}


int
vobject_property_set_string(struct vobject *vobject, const char *name, const char *string)
{
        struct vproperty_type *vprop_type;
        struct vproperty *vprop;

        vprop_type = vproperty_type_find_and_check(vobject->vtype, name, VPROPERTY_STRING);
        if (!vprop_type) {
                return -ERROR_INVALID_VALUE;
        }

        if (vprop_type->valid_string && !vprop_type->valid_string(string)) {
                print("vobject: invalid value %s for property %s of vtype %s\n",
                      string, name, vobject->vtype->name);
        }

        vprop = vproperty_alloc(name, VPROPERTY_STRING, vprop_type);
        if (!vprop) {
                return -ERROR_OUT_OF_MEMORY;
        }

        vprop->string = strdup(string);
        if (!vprop->string) {
                free(vprop);
                return -ERROR_OUT_OF_MEMORY;
        }
        vproperty_insert(vobject, vprop);

        return 0;
}


int
vobject_property_set_integer(struct vobject *vobject, const char *name, i64 integer)
{
        struct vproperty_type *vprop_type;
        struct vproperty *vprop;

        vprop_type = vproperty_type_find_and_check(vobject->vtype, name, VPROPERTY_INT);
        if (!vprop_type) {
                return -ERROR_INVALID_VALUE;
        }

        if (vprop_type->valid_integer && !vprop_type->valid_integer(integer)) {
                print("vobject: invalid value %lld for property %s of vtype %s\n",
                      integer, name, vobject->vtype->name);
        }

        vprop = vproperty_alloc(name, VPROPERTY_INT, vprop_type);
        if (!vprop) {
                return -ERROR_OUT_OF_MEMORY;
        }

        vprop->integer = integer;
        vproperty_insert(vobject, vprop);

        return 0;
}


int
vobject_property_set_uinteger(struct vobject *vobject, const char *name, u64 uinteger)
{
        struct vproperty_type *vprop_type;
        struct vproperty *vprop;

        vprop_type = vproperty_type_find_and_check(vobject->vtype, name, VPROPERTY_UINT);
        if (!vprop_type) {
                return -ERROR_INVALID_VALUE;
        }

        if (vprop_type->valid_uinteger && !vprop_type->valid_uinteger(uinteger)) {
                print("vobject: invalid value %llu for property %s of vtype %s\n",
                      uinteger, name, vobject->vtype->name);
        }

        vprop = vproperty_alloc(name, VPROPERTY_UINT, vprop_type);
        if (!vprop) {
                return -ERROR_OUT_OF_MEMORY;
        }

        vprop->uinteger = uinteger;
        vproperty_insert(vobject, vprop);

        return 0;
}


int
vm_vtypes_init(void)
{
        dlist_init(&vtypes);
        return 0;
}
