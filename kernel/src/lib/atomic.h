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


#include <lib/defs.h>


typedef int atomic_int_t;
typedef unsigned int atomic_uint_t;
typedef long atomic_long_t;
typedef size_t atomic_size_t;
typedef bool atomic_bool_t;


#define memory_order_seq_cst __ATOMIC_SEQ_CST
#define memory_order_acquire __ATOMIC_ACQUIRE
#define memory_order_acq_rel __ATOMIC_ACQ_REL
#define memory_order_release __ATOMIC_RELEASE
#define memory_order_relaxed __ATOMIC_RELAXED


#define atomic_read(ptr, order) __atomic_load_n((ptr), (order))
#define atomic_write(ptr, val, order) __atomic_store_n((ptr), (val), (order))
#define atomic_exchange(ptr, val, order) __atomic_exchange_n((ptr), (val), (order))
#define atomic_compare_exchange_strong(ptr, expected, desired, success_order, failure_order) \
        __atomic_compare_exchange_n(ptr, expected, desired, false, success_order, failure_order)


#define atomic_fetch_inc(ptr, order) __atomic_fetch_add(ptr, 1, order)
#define atomic_fetch_dec(ptr, order) __atomic_fetch_sub(ptr, 1, order)
#define atomic_inc_fetch(ptr, order) __atomic_add_fetch(ptr, 1, order)
#define atomic_dec_fetch(ptr, order) __atomic_sub_fetch(ptr, 1, order)


#define atomic_fetch_and(ptr, bit, order) __atomic_fetch_and(ptr, bit, order)
#define atomic_fetch_or(ptr, bit, order) __atomic_fetch_or(ptr, bit, order)

#define volatile_read(var) ({                           \
        volatile __typeof__(var) *__ptr = &(var);       \
        *__ptr;                                         \
})

#define volatile_write(var, val) ({                     \
        volatile __typeof__(var) *__ptr = &(var);       \
        *__ptr = val;                                   \
})

