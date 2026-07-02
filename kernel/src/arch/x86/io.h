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


#define mem_io(letter, type, size, reg)                                         \
static inline type                                                              \
read##letter (const type *addr)                                                 \
{                                                                               \
        type ret;                                                               \
        asm volatile("mov" size " %1, %0" : "="reg(ret)                         \
                        : "m"(*(const volatile type *) addr) : "memory");       \
        return ret;                                                             \
}                                                                               \
static inline void                                                              \
write##letter (type *addr, type data)                                           \
{                                                                               \
        asm volatile("mov" size " %0, %1" :: reg(data),                         \
                          "m"(*(volatile type *) addr) : "memory");             \
}

#define port_io(letter, type)                                                   \
static inline type                                                              \
in##letter (u16 port)                                                           \
{                                                                               \
        type ret;                                                               \
        asm volatile("in %1, %0" : "=a"(ret)                                    \
                        : "d"(port) : "memory");                               \
        return ret;                                                             \
}                                                                               \
static inline void                                                              \
out##letter (u16 port, type data)                                               \
{                                                                               \
        asm volatile("out %0, %1" :: "a"(data),                                 \
                          "d"(port) : "memory");                               \
}


mem_io(b, u8, "b", "q");
mem_io(w, u16, "w", "r");
mem_io(d, u32, "l", "r");
mem_io(q, u64, "q", "r");

port_io(b, u8);
port_io(w, u16);
port_io(d, u32);


#undef mem_io
#undef port_io

