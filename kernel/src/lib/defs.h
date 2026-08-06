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


#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <config.h>


typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef __uint128_t u128;

typedef int32_t i32;
typedef int64_t i64;
typedef __int128_t i128;

typedef u64 paddr_t;
typedef u64 vaddr_t;
typedef u64 pfn_t;


typedef char sym_t[];


#define nullptr NULL
#define __align(n) __attribute__ (( __aligned__ (n) ))


#define max(a, b) ({              \
        __typeof__(a) __a = (a);  \
        __typeof__(b) __b = (b);  \
        __a > __b ? __a : __b;    \
})

#define min(a, b) ({              \
        __typeof__(a) __a = (a);  \
        __typeof__(b) __b = (b);  \
        __a < __b ? __a : __b;    \
})

#define abs(a)  ({                      \
        __typeof__(a) __a = (a);        \
        return __a > 0 ? __a : __a;     \
})

#define align_up(n, a) ({               \
        __typeof__(n) __n = (n);        \
        __typeof__(a) __a = (a);        \
        (__n + __a - 1) & ~(__a - 1);   \
})

#define align_down(n, a) ({                     \
        __typeof__(n) __n = (n);                \
        __typeof__(a) __a = (a);                \
        (__n & ~(__a - 1));                     \
})

#define align_down_addr(n, a) ((void *) align_down((uintptr_t) (n), (a)))

#define __section(name) __attribute__ (( __section__ (name) ))
#define __packed __attribute__ (( __packed__ ))
#define __noreturn __attribute__ (( __noreturn__ ))
#define __used __attribute__ (( __used__ ))
#define __unused __attribute__ (( __unused__ ))

#define __init_data __section(".init.data")

#define static_assert(expr) _Static_assert(expr)
#define __unreachable() __builtin_unreachable()

#define ffs(x) __builtin_ffs(x)
#define ffsl(x) __builtin_ffsl(x)

#define clz(x) __builtin_clz(x)
#define clzl(x) __builtin_clzl(x)

#define ctz(x) __builtin_ctz(x)
#define ctzl(x) __builtin_ctzl(x)

#define log2(x) (63 - clz(x))
#define log2l(x) (63 - clzl(x))
#define clog2(x) (64 - clz(x))
#define clog2l(x) (64 - clzl(x))

#define ceil_div(a, b) ({                       \
        __typeof__(a) __a = (a);                \
        __typeof__(b) __b = (b);                \
        (__a + __b - 1) / __b;                  \
})

#define CPU_CACHELINE_SIZE (1 << CONFIG_CPU_CACHELINE_SHIFT)

#define __cacheline_aligned __align(CPU_CACHELINE_SIZE)
#define __node_aligned __align(1 << CONFIG_NODE_ALIGNMENT_SHIFT)

#define __cacheline_padding(name)               \
        struct {                                \
                char name[0];             \
        } __cacheline_aligned;


#define ERROR_INVALID_VALUE 2
#define ERROR_OUT_OF_MEMORY 3
#define ERROR_UNIMPLEMENTED 4
#define ERROR_UNSUPPORTED   5
#define ERROR_BUSY          6
#define ERROR_NO_SPACE      7


/* Todo: move this out from here */
#ifdef __x86_64__
/*
 * Use a non-canonical address for representing errors in pointers: bit 63 set, bit 62 unset.
 */
#define ARCH_ERR_PTR(value)     ((void *) ((1ULL << 63) | (-value)))
#define ARCH_IS_ERR_PTR(value)  (((u64) (value) & (1ULL << 63)) && !((u64) (value) & (1ULL << 62)))
#define ARCH_PTR_ERR(value)     (-((i32) ((u64) (value) & UINT32_MAX)))
#else
#error Unknown architecture
#endif


#define ERR_PTR(value)          ({                                      \
        __typeof__(value) __value = (value);                            \
        ARCH_ERR_PTR(__value);                                          \
})
#define IS_ERR_PTR(value)       ({                                      \
        __typeof__(value) __value = (value);                            \
        ARCH_IS_ERR_PTR(__value);                                       \
})
#define PTR_ERR(value)          ({                                      \
        __typeof__(value) __value = (value);                            \
        ARCH_PTR_ERR(__value);                                          \
})

#define array_size(array) (sizeof((array)) / sizeof((array)[0]))

#define container_of(var, type, member) \
        ((type *) ((void *) var - offsetof(type, member)))

