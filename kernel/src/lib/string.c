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
#include <mm/mm.h>


void *
memcpy(void *restrict dest, const void *restrict src, size_t n)
{
        u8 *restrict dest_ = (u8 *restrict) dest;
        const u8 *restrict src_ = (const u8 *restrict) src;
        size_t i;

        for (i = 0; i < n; i++) {
                dest_[i] = src_[i];
        }

        return dest;
}


void *
memset(void *s, int c, size_t n)
{
        u8 *p = (u8 *) s;
        size_t i;

        for (i = 0; i < n; i++) {
                p[i] = c;
        }

        return s;
}


void *
memmove(void *dest, const void *src, size_t n)
{
        u8 *dest_ = (u8 *) dest;
        const u8 *src_ = (const u8 *) src;
        size_t i;

        /* No temporary arrays */
        if (src > dest) {
                for (i = 0; i < n; i++) {
                        dest_[i] = src_[i];
                }
        } else {
                for (i = n; i > 0; i--) {
                        dest_[i - 1] = src_[i - 1];
                }
        }

        return dest;
}


int
memcmp(const void *s1, const void *s2, size_t n)
{
        const u8 *s1_ = (const u8 *) s1;
        const u8 *s2_ = (const u8 *) s2;
        size_t i;

        for (i = 0; i < n; i++) {
                if (s1_[i] != s2_[i]) {
                        return s1_[i] - s2_[i];
                }
        }

        return 0;
}


char *
strdup(const char *s)
{
        size_t n = strlen(s);
        char *ret = malloc(n + 1, OBJECT_ALLOC_ZERO);
        if (ret) {
                memcpy(ret, s, n);
        }
        return ret;
}


