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


#include <lib/atomic.h>


typedef atomic_uint_t refcount_t;


static inline refcount_t
refcount_inc(refcount_t *refcount)
{
        return atomic_inc_fetch(refcount, memory_order_acquire);        
}


static inline refcount_t
refcount_dec(refcount_t *refcount)
{
        return atomic_dec_fetch(refcount, memory_order_release);
}


/* Use this as a very limited rwlock. */
static inline bool
refcount_inc_exclusive(refcount_t *refcount)
{
        refcount_t expected = 1;
        return atomic_compare_exchange_strong(refcount, &expected, 2,
                                              memory_order_acquire, memory_order_relaxed);
}

