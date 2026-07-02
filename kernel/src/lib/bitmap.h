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
#include <lib/string.h>


struct bitmap {
        u8 *bits;
        size_t count;
};


/* Caller's responsibility to ensure that bits is aligned to 8! */
#define BITMAP_STATIC(name, bits_)                              \
        static u8 __static_bitmap_##name[bits_ / 8];            \
        struct bitmap name = {                                  \
                .bits = __static_bitmap_##name,                 \
                .count = bits_                                  \
        }

#define BITMAP_STATIC_STRUCT_MEMBER(name, bits_)                \
        u8 __static_bitmap_##name[bits_ / 8];                   \
        struct bitmap name;                                     \

#define BITMAP_STATIC_STRUCT_MEMBER_INIT(var, name)                     \
        (var)->name.bits = (var)->__static_bitmap_##name;               \
        (var)->name.count = sizeof((var)->__static_bitmap_##name) * 8


static inline void
bitmap_zero(struct bitmap *bitmap)
{
        memset(bitmap->bits, 0, bitmap->count / 8);
}


static inline void
bitmap_ones(struct bitmap *bitmap)
{
        memset(bitmap->bits, 0xff, bitmap->count / 8);
}


static inline void
bitmap_set(struct bitmap *bitmap, size_t bit)
{
        bitmap->bits[bit >> 3] |= (1 << (bit & 0x07));
}


static inline void
bitmap_unset(struct bitmap *bitmap, size_t bit)
{
        bitmap->bits[bit >> 3] &= ~(1 << (bit & 0x07));
}


static inline bool
bitmap_test(const struct bitmap *bitmap, size_t bit)
{
        return bitmap->bits[bit >> 3] & (1 << (bit & 0x07));
}


static inline void
bitmap_and(struct bitmap *dst, const struct bitmap *src1, const struct bitmap *src2)
{
        size_t i;
        for (i = 0; i < src1->count; i++) {
                if (bitmap_test(src1, i) && bitmap_test(src2, i)) {
                        bitmap_set(dst, i);
                } else {
                        bitmap_unset(dst, i);
                }
        }
}


#define BITMAP_NO_BIT (0xffffffffffffffff)
static inline size_t
bitmap_first_bit(struct bitmap *bitmap)
{
        size_t i;
        for (i = 0; i < bitmap->count; i++) {
                if (bitmap_test(bitmap, i)) {
                        return i;
                }
        }
        return BITMAP_NO_BIT;
}


static inline size_t
bitmap_next_bit(struct bitmap *bitmap, size_t start)
{
        size_t i;
        for (i = start + 1; i < bitmap->count; i++) {
                if (bitmap_test(bitmap, i)) {
                        return i;
                }
        }
        return BITMAP_NO_BIT;
}


#define for_each_bitmap_bit(bitmap, bit)                                \
        for (size_t bit = bitmap_first_bit(bitmap);                     \
             bit != BITMAP_NO_BIT; bit = bitmap_next_bit(bitmap, bit))


/* NOTE: both bitmaps must store the same amount of bits! */
static inline void
bitmap_copy(struct bitmap *dst, const struct bitmap *src)
{
        memcpy(dst->bits, src->bits, src->count / 8);
}

