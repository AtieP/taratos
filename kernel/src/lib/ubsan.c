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


#include <lib/defs.h>
#include <lib/string.h>
#include <lib/print.h>
#include <panic.h>


/* TODO: remove this */
extern void backtrace(void);


struct source_location {
        const char *file;
        u32 line;
        u32 column;
};


const char *type_kind_strings[] = {
        "load",
        "store",
        "reference binding",
        "member access",
        "member call",
        "constructor call",
        "downcast pointer",
        "downcast reference",
        "upcast",
        "upcast to virtual base",
        "non-null assign",
        "dynamic operation"
};


struct type_descriptor {
        u16 kind;
        u16 info;
        char name[];
};


struct overflow_data {
        struct source_location location;
        struct type_descriptor *type;
};


struct type_mismatch_info {
        struct source_location location;
        struct type_descriptor *type;
        unsigned long alignment;
        unsigned char type_check_kind;
};


struct type_mismatch_info_v1 {
        struct source_location location;
        struct type_descriptor *type;
        unsigned char log_aligment;
        unsigned char type_check_kind;
};


struct out_of_bounds_info {
        struct source_location location;
        struct type_descriptor *array_type;
        struct type_descriptor *index_type;
};


struct shift_out_of_bounds_data {
        struct source_location location;
        struct type_descriptor *left_type;
        struct type_descriptor *right_type;
};


struct unreachable_data {
        struct source_location location;
};


struct invalid_value_data {
        struct source_location location;
        struct type_descriptor *type;
};


struct alignment_assumption_data {
        struct source_location location;
        struct source_location assumption_location;
        struct type_descriptor *type;
};


struct pointer_overflow_data {
        struct source_location location;
};


struct nonnull_return_data {
        struct source_location location;
};


struct nonnull_arg_data {
        struct source_location location;
        struct source_location attr_location;
        int arg_index;
};


struct vla_bound_data {
        struct source_location location;
        struct type_descriptor *type;
};


const char *invalid_builtin_data_kind[] = {
        "CTZ passed zero", "CLZ passed zero", "Assume passed False"
};

struct invalid_builtin_data {
        struct source_location location;
        unsigned char kind;
};


enum OverflowOp {
        OverflowAdd, OverflowSub, OverflowMul, OverflowDivRem, OverflowNeg
};


static void
ubsan_overflow(struct overflow_data *data, void *left, void *right, enum OverflowOp op)
{
        panic("overflow at %s %d:%d\n", data->location.file, data->location.line, data->location.column);
}


static void
ubsan_type_mismatch(struct type_mismatch_info *info, void *ptr)
{
        print("type mismatch at %s %d:%d, type is %s, ptr %p, kind %s\n", info->location.file, info->location.line, info->location.column,
                        info->type->name, ptr, type_kind_strings[info->type_check_kind]);
        if (info->alignment && (unsigned long) ptr % info->alignment != 0) {
                print("misaligned\n");
        } else {
                print("bad size\n");
        }
        panic("type mismatch ubsan ^^^^\n");
}


void
__ubsan_handle_add_overflow(struct overflow_data *data, void *left, void *right)
{
        ubsan_overflow(data, left, right, OverflowAdd);
}


void
__ubsan_handle_sub_overflow(struct overflow_data *data, void *left, void *right)
{
        ubsan_overflow(data, left, right, OverflowSub);
}


void
__ubsan_handle_mul_overflow(struct overflow_data *data, void *left, void *right)
{
        ubsan_overflow(data, left, right, OverflowMul);
}


void
__ubsan_handle_divrem_overflow(struct overflow_data *data, void *left, void *right)
{
        ubsan_overflow(data, left, right, OverflowDivRem);
}


void
__ubsan_handle_negate_overflow(struct overflow_data *data, void *val)
{
        ubsan_overflow(data, val, nullptr, OverflowNeg);
}


void
__ubsan_handle_type_mismatch(struct type_mismatch_info *info, void *ptr)
{
        ubsan_type_mismatch(info, ptr);
}


void
__ubsan_handle_type_mismatch_v1(struct type_mismatch_info_v1 *info_v1, void *ptr)
{
        struct type_mismatch_info info;
        memcpy(&info.location, &info_v1->location, sizeof(info.location));
        info.type = info_v1->type;
        info.alignment = 1ULL << info_v1->log_aligment;
        info.type_check_kind = info_v1->type_check_kind;
        ubsan_type_mismatch(&info, ptr);
}


void
__ubsan_handle_out_of_bounds(struct out_of_bounds_info *info, void *ptr)
{
        panic("out of bounds at %s %d:%d\n", info->location.file, info->location.line, info->location.column);
}


void
__ubsan_handle_shift_out_of_bounds(struct shift_out_of_bounds_data *data, void *left, void *right)
{
        panic("shift out of bounds at %s %d:%d\n", data->location.file, data->location.line, data->location.column);

}


void
__ubsan_handle_builtin_unreachable(struct unreachable_data *data)
{
        panic("unreachable at %s %d:%d\n", data->location.file, data->location.line, data->location.column);

}


void
__ubsan_handle_load_invalid_value(struct invalid_value_data *data, void *val)
{
        panic("load invalid value at %s %d:%d\n", data->location.file, data->location.line, data->location.column);

}


void
__ubsan_handle_alignment_assumption(struct alignment_assumption_data *data,
                                    unsigned long ptr, unsigned long align,
                                    unsigned long offset)
{
        panic("alignemnt assumption at %s %d:%d\n", data->location.file, data->location.line, data->location.column);

}


void
__ubsan_handle_pointer_overflow(struct pointer_overflow_data *data,
                                unsigned long base, unsigned long result)
{
        panic("pointer overflow at %s %d:%d\n", data->location.file, data->location.line, data->location.column);
}


void
__ubsan_handle_nonnull_arg(struct nonnull_arg_data *data)
{
        panic("nonnull arg at %s %d:%d\n", data->location.file, data->location.line, data->location.column);
}


void
__ubsan_handle_vla_bound_not_positive(struct vla_bound_data *data, unsigned long bound)
{
        panic("vla bound not positive at %s %d:%d\n", data->location.file, data->location.line, data->location.column);
}


void
__ubsan_handle_invalid_builtin(struct invalid_builtin_data *data)
{
        panic("invalid builtin data at %s %d:%d kind %s\n", data->location.file, data->location.line, data->location.column,
                invalid_builtin_data_kind[data->kind]);
}

