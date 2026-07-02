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


#define CPU_VENDOR_INTEL 1
#define CPU_VENDOR_AMD 2
#define CPU_VENDOR_OTHER 3


extern unsigned int cpu_vendor;
extern u32 cpuid_max_leaf;
extern u32 cpuid_max_ext_leaf;
extern u32 cpu_max_phys_addr_size;
extern u32 cpu_max_lin_addr_size;
extern u32 cpu_max_guest_phys_addr_size;
extern bool cpu_x2apic_available;
extern bool cpu_smap_available;
extern bool cpu_smep_available;
extern bool cpu_umip_available;
extern bool cpu_1gb_pages_available;

extern bool cpu_sse3_available;
extern bool cpu_ssse3_available;
extern bool cpu_sse4a_available;
extern bool cpu_sse4_1_available;
extern bool cpu_sse4_2_available;
extern bool cpu_avx_available;
extern bool cpu_avx2_available;
extern bool cpu_avx512f_available;

extern bool cpu_vmx_available;
extern bool cpu_svm_available;

extern bool cpu_xsave_available;
extern size_t cpu_xsave_size;

extern u64 xcr0_features;


void cpu_features_detect(void);
void cpu_topology_detect(void);

