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


#define CONFIG_CPUS_MAX 16

/* If you modify these below, you might need to modify struct page. */
#define CONFIG_NODES_MAX 16
#define CONFIG_MEMORY_BLOCKS_PER_NODE_MAX 16

#define CONFIG_MEMORY_BLOCK_RESERVED_GAP_MAX (16 * 1024 * 1024)

#define CONFIG_MEMMAP_ENTRIES_MAX 128
#define CONFIG_HUGE_PAGES_MAX 16

#define CONFIG_CPU_CACHELINE_SHIFT 6
#define CONFIG_NODE_ALIGNMENT_SHIFT 6

/* In HZ */
#define CONFIG_SYSTEM_TICK_FREQUENCY 1000

/* In ms */
#define CONFIG_RMS_DEFAULT_TICK_PERIOD 2

/* In ms */
#define CONFIG_POSIX_RT_DEFAULT_TICK_PERIOD 2
