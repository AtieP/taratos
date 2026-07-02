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


#include <lib/bitmap.h>


typedef struct bitmap cpuset_t;
#define CPUSET_STATIC(name) BITMAP_STATIC(name, CONFIG_CPUS_MAX)
#define CPUSET_STATIC_STRUCT_MEMBER(name) BITMAP_STATIC_STRUCT_MEMBER(name, CONFIG_CPUS_MAX)
#define CPUSET_STATIC_STRUCT_MEMBER_INIT(var, name) BITMAP_STATIC_STRUCT_MEMBER_INIT(var, name)

#define cpuset_zero bitmap_zero
#define cpuset_fill bitmap_ones
#define cpuset_set bitmap_set
#define cpuset_clear bitmap_unset
#define cpuset_test bitmap_test
#define cpuset_and bitmap_and
#define cpuset_copy bitmap_copy

#define for_each_cpu(cpuset, cpu) for_each_bitmap_bit(cpuset, cpu)
#define for_each_cpu_present(cpu) for_each_bitmap_bit(&cpus_present, cpu)
#define for_each_cpu_enabled(cpu) for_each_bitmap_bit(&cpus_enabled, cpu)
#define for_each_cpu_online(cpu) for_each_bitmap_bit(&cpus_online, cpu)

