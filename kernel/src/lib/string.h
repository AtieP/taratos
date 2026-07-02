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


#include <stddef.h>
#include <stdint.h>


void *memcpy(void *restrict dest, const void *restrict src, size_t n);
void *memset(void *s, int c, size_t n);
void *memmove(void *dest, const void *src, size_t n);
int memcmp(const void *s1, const void *s2, size_t n);
char *strdup(const char *s);


static inline size_t
strlen(const char *s)
{
        size_t ret = 0;
        while (*s++) {
                ret++;
        }
        return ret;
}


static inline int
strcmp(const char *s1, const char *s2)
{
        while (*s1 && (*s1 == *s2)) {
                s1++;
                s2++;
        }

        return *(const unsigned char *)s1 - *(const unsigned char *)s2;
}


static inline int
strncmp(const char *s1, const char *s2, size_t n)
{
        unsigned char c1, c2;

        while (n > 0) {
                c1 = *s1;
                c2 = *s2;
        
                if (c1 != c2 || !c1) {
                        return c1 - c2;
                }

                s1++;
                s2++;
                n--;
        }

        return 0;
}

