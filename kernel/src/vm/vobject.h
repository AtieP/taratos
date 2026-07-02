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


#include <lib/lists.h>


enum VPropertyType {
        VPROPERTY_STRING, VPROPERTY_INT, VPROPERTY_UINT
};


/* @vproperty_type->flags */
#define VPROPERTY_REQUIRED (1 << 0)
#define VPROPERTY_DEFAULT ((1 << 1) | VPROPERTY_REQUIRED)
#define VPROPERTY_DEPENDS (1 << 2)


struct vobject;

/*
 * struct vproperty_type - a property that belongs to the type.
 *
 * @name: name of the property
 * @type: one of VPropertyType
 * @flags: bitwise OR of VPROPERTY_* defines
 * @default_string: if type is VPROPERTY_STRING and flags includes VPROPERTY_DEFAULT,
 *                  the default string for the property. Mutually exclusive with
 *                  @default_string_fn
 * @default_integer: if type is VPROPERTY_INT and flags includes VPROPERTY_DEFAULT,
 *                  the default integer for the property. Mutually exclusive with
 *                  @default_integer_fn
 * @default_uinteger: if type is VPROPERTY_UINT and flags includes VPROPERTY_DEFAULT,
 *                  the default unsigned integer for the property. Mutually exclusive with
 *                  @default_uinteger_fn
 * @valid_string: if non-null and type is VPROPERTY_STRING, check if the string is valid
 * @valid_integer: if non-null and type is VPROPERTY_INT, check if the integer is valid
 * @valid_uinteger: if non-null and type is VPROPERTY_UINT, check if the unsigned integer is valid
 * @default_string_fn: if type is VPROPERTY_STRING and flags includes VPROPERTY_DEFAULT,
 *                  gives the default string for the property. Mutually exclusive with
 *                  @default_string
 * @default_integer_fn: if type is VPROPERTY_INT and flags includes VPROPERTY_DEFAULT,
 *                  gives default integer for the property. Mutually exclusive with
 *                  @default_integer
 * @default_uinteger_fn: if type is VPROPERTY_UINT and flags includes VPROPERTY_DEFAULT,
 *                  gives default unsigned integer for the property. Mutually exclusive with
 *                  @default_uinteger
 * @process_string: if type is VPROPERTY_STRING, process the string for the vobject it is in
 * @process_integer: if type is VPROPERTY_INTEGER, process the integer for the vobject it is in
 * @process_uinteger: if type is VPROPERTY_UINTEGER, process the unsigned integer for the vobject is is in
 * @depends: if @flags includes VPROPERTY_DEPENDS, the name of the property this property depends on.
 * @depends_value_check: if true and @flags includes VPROPERTY_DEPENDS, see below
 * @depends_value_string: if @flags includes VPROPERTY_DEPENDS, type of depends is VPROPERTY_STRING and @depends_value_check is true,
 *                        the value the @depends property must have in order for this flag to depend.
 * @depends_value_integer: if @flags includes VPROPERTY_DEPENDS, type of depends is VPROPERTY_INT and @depends_value_check is true,
 *                        the value the @depends property must have in order for this flag to depend.
 * @depends_value_uinteger: if @flags includes VPROPERTY_DEPENDS, type of depends is VPROPERTY_UINT and @depends_value_check is true,
 *                        the value the @depends property must have in order for this flag to depend.
 */

struct vproperty_type {
        const char *name;
        enum VPropertyType type;
        unsigned int flags;
        union {
                const char *default_string;
                i64 default_integer;
                u64 default_uinteger;
        };
        union {
                bool (*valid_string)(const char *string);
                bool (*valid_integer)(i64 integer);
                bool (*valid_uinteger)(u64 integer);
        };
        union {
                int (*default_string_fn)(struct vobject *vobject, const char **string);
                int (*default_integer_fn)(struct vobject *vobject, i64 *integer);
                int (*default_uinteger_fn)(struct vobject *vobject, u64 *uinteger);
        };
        union {
                int (*process_string)(struct vobject *vobject, const char *string);
                int (*process_integer)(struct vobject *vobject, i64 integer);
                int (*process_uinteger)(struct vobject *vobject, u64 uinteger);
        };
        const char *depends;
        bool depends_value_check;
        union {
                const char *depends_value_string;
                i64 depends_value_integer;
                u64 depends_value_uinteger;
        };
};


/*
 * struct vproperty - a property present in a vobject.
 *
 * @name: name of the property - must be unique for the vtype hierarchy of a vobject
 * @type: type of the property
 * @vprop_type: pointer to the vproperty of its associated vtype
 * @string: if type is VPROPERTY_STRING, the string value
 * @integer: if type is VPROPERTY_INT, the integer value
 * @uinteger: if type is VPROPERTY_UINT, the unsigned integer value
 * @node: link for all the vproperties of a vobject
 */
struct vproperty {
        const char *name;
        enum VPropertyType type;
        struct vproperty_type *vprop_type;
        union {
                const char *string;
                i64 integer;
                u64 uinteger;
        };
        struct dlist_node node;
};


/*
 * struct vtype - represents a type, from which vobjects can be instantiated.
 *
 * @name: name of the vtype
 * @parent: name of the parent vtype
 * @vinterface_size: size of the interface structure for this vtype
 * @vinterface_init: initialization function for the interface structure for this vtype
 * @vobject_size: size of the vobject for this vtype
 * @vobject_init: initialization function for the object structure for this vtype
 * @abstract: if true, it is not possible to instantiate a vobject from this vtype directly
 * @vinterface: memoized vinterface for this vtype (private member)
 * @parent_ptr: pointer to parent vtype (private member)
 * @node: link for all the registered vtypes (private member)
 * @properties_nr: number of properties accepted by the vtype
 * @properties: array of properties
 */
struct vinterface;
struct vtype {
        const char *name;
        const char *parent;

        size_t vinterface_size;
        void (*vinterface_init)(struct vinterface *vinterface);

        size_t vobject_size;
        int (*vobject_init)(struct vobject *vobject);

        bool abstract;

        struct vinterface *vinterface;
        struct vtype *parent_ptr;
        struct dlist_node node;

        unsigned int properties_nr;
        struct vproperty_type properties[];
};


/*
 * struct vinterface - base structure for a vinterface. A vinterface is used
                       for implementing virtual functions.
 * 
 * @vtype: most derived vtype of this interface
 */
struct vinterface {
        struct vtype *vtype;
} __align(sizeof(void *));


/*
 * struct vobject - base structure for a vobject
 *
 * @vtype: most derived vtype for this object
 * @vinterface: vinterface for this object
 * @vm: the virtual machine this vobject belongs to
 * @parent: pointer to parent object
 * @children: list of children objects
 * @node: link to siblings
 * @properties: list of properties of object
 */
struct vm;
struct vobject {
        struct vtype *vtype;
        struct vinterface *vinterface;
        struct vobject *parent;
        struct vm *vm;

        struct dlist_node children;
        struct dlist_node node;
        struct dlist_node properties;
};


int vtype_register(struct vtype *vtype);
struct vobject *vobject_create(const char *vtype_name, struct vm *vm, struct vobject *parent);
int vobject_instantiate(struct vobject *vobject);

int vobject_property_set_string(struct vobject *vobject, const char *name, const char *string);
int vobject_property_set_integer(struct vobject *vobject, const char *name, i64 integer);
int vobject_property_set_uinteger(struct vobject *vobject, const char *name, u64 uinteger);
struct vproperty *vobject_property_get(struct vobject *vobject, const char *name);


static inline const char *
vproperty_type_to_string(enum VPropertyType type)
{
        switch (type) {
                case VPROPERTY_STRING:
                        return "string";
                case VPROPERTY_INT:
                        return "integer";
                case VPROPERTY_UINT:
                        return "unsigned integer";
                default:
                        return "unknown (?)";
        }
}


static inline void *
vobject_interface_get(void *vobject)
{
        return ((struct vobject *) vobject)->vinterface;
}


