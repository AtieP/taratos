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


#include <panic.h>
#include <lib/print.h>
#include <lib/string.h>
#include <cpu.h>

#include "x86.h"
#include "msr.h"
#include "features.h"
#include "vm/amd/amd.h"


/*
 * We assume all CPUs in the system are homogeneous, except for maybe the
 * core frequency for the TSC, where they will be determined during each
 * CPU's initialization.
 */


unsigned int cpu_vendor;
u32 cpuid_max_leaf;
u32 cpuid_max_ext_leaf;

u32 cpu_max_phys_addr_size;
u32 cpu_max_lin_addr_size;
u32 cpu_max_guest_phys_addr_size;

bool cpu_smep_available;
bool cpu_smap_available;
bool cpu_umip_available;

bool cpu_x2apic_available;
bool cpu_1gb_pages_available;
bool cpu_svm_available;
bool cpu_vmx_available;

bool cpu_sse3_available;
bool cpu_ssse3_available;
bool cpu_sse4a_available;
bool cpu_sse4_1_available;
bool cpu_sse4_2_available;
bool cpu_avx_available;
bool cpu_avx2_available;
bool cpu_avx512f_available;

bool cpu_xsave_available;
size_t cpu_xsave_size;

u64 xcr0_features __cacheline_aligned;


static void
detect_vendor_and_leafs(void)
{
        struct cpuid_regs regs = {
                .eax = 0
        };

        /* CPU vendor detection, and CPUID leafs */
        char vendor[12];
        cpuid(&regs);
        *((u32 *) vendor)         = regs.ebx;
        *((u32 *) vendor + 1)     = regs.edx;
        *((u32 *) vendor + 2)     = regs.ecx; 

        if (!strncmp(vendor, "GenuineIntel", 12)) {
                cpu_vendor = CPU_VENDOR_INTEL;
        } else if (!strncmp(vendor, "AuthenticAMD", 12)) {
                cpu_vendor = CPU_VENDOR_AMD;
        } else {
                cpu_vendor = CPU_VENDOR_OTHER;
        }
        cpuid_max_leaf = regs.eax;

        memset(&regs, 0, sizeof(regs));
        regs.eax = 0x80000000;
        cpuid(&regs);
        cpuid_max_ext_leaf = regs.eax;

        print("x86: detected CPU vendor %.12s, maximum leaf is %#x, maximum "
              "extended leaf is %#x\n", vendor, cpuid_max_leaf, cpuid_max_ext_leaf);
}


static void
detect_address_sizes(void)
{
        struct cpuid_regs regs = {
                .eax = 0x80000008
        };

        if (cpuid_max_ext_leaf < 0x80000008) {
                panic("x86: expected cpuid leaf 0x80000008\n");
        }

        cpuid(&regs);
        cpu_max_phys_addr_size = regs.eax & 0xff;
        cpu_max_lin_addr_size = (regs.eax >> 8) & 0xff;
        cpu_max_guest_phys_addr_size = (regs.eax >> 16) & 0xff;
        if (!cpu_max_guest_phys_addr_size) {
                cpu_max_guest_phys_addr_size = cpu_max_phys_addr_size;
        }

        print("x86: phys addr bits %u, linear addr bits %u, guest phys addr "
              "bits %u\n", cpu_max_phys_addr_size, cpu_max_lin_addr_size,
              cpu_max_guest_phys_addr_size);
}


static void
detect_processor_features(void)
{
        struct cpuid_regs regs = {
                .eax = 0x00000001
        };

        if (cpuid_max_leaf < 0x00000001) {
                panic("x86: expected cpuid leaf 0x00000001\n");
        }

        cpuid(&regs);

        if (regs.ecx & (1 << 21)) {
                cpu_x2apic_available = true;
                print("x86: X2APIC available\n");
        }

        if (!(regs.edx & (1 << 4))) {
                panic("x86: TSC is not available\n");
        }

        if (!(regs.edx & (1 << 25))) {
                panic("x86: SSE is not available\n");
        }

        if (!(regs.edx & (1 << 26))) {
                panic("x86: SSE2 is not available\n");
        }

        if (!(regs.ecx & (1 << 26))) {
                print("x86: XSAVE is not supported\n");
                return;
        } else {
                cpu_xsave_available = true;
        }

        if (regs.ecx & (1 << 0)) {
                cpu_sse3_available = true;
        }

        if (regs.ecx & (1 << 9)) {
                cpu_ssse3_available = true;
        }

        if (regs.ecx & (1 << 19)) {
                cpu_sse4_1_available = true;
        }

        if (regs.ecx & (1 << 20)) {
                cpu_sse4_2_available = true;
        }

        if (regs.ecx & (1 << 28)) {
                cpu_avx_available = true;
        }

        print("x86: standard leaf reports SSE SSE2 %s%s%s%s%s%s\n",
                cpu_xsave_available ? "XSAVE " : "",
                cpu_sse3_available ? "SSE3 " : "",
                cpu_ssse3_available ? "SSSE3 " : "",
                cpu_sse4_1_available ? "SSE4_1 " : "",
                cpu_sse4_2_available ? "SSE4_2 " : "",
                cpu_avx_available ? "AVX " : "");
}


static void
detect_structured_extended_feature_identifiers(void)
{
        struct cpuid_regs regs = {
                .eax = 0x00000007,
                .ecx = 0x00000000
        };

        if (cpuid_max_leaf < 0x00000007) {
                return;
        }

        cpuid(&regs);

        if (regs.ebx & (1 << 5)) {
                cpu_avx2_available = true;
        }

        if (regs.ebx & (1 << 7)) {
                cpu_smep_available = true;
        }

        if (regs.ebx & (1 << 16)) {
                cpu_avx512f_available = true;
        }

        if (regs.ebx & (1 << 20)) {
                cpu_smap_available = true;
        }

        if (regs.ecx & (1 << 2)) {
                cpu_umip_available = true;
        }

        print("x86: structured extended feature identifiers report %s%s%s%s%s\n",
                cpu_avx2_available ? "AVX2 " : "",
                cpu_smep_available ? "SMEP " : "",
                cpu_avx512f_available ? "AVX512F " : "",
                cpu_smap_available ? "SMAP " : "",
                cpu_umip_available ? "UMIP " : "");
}


static void
detect_processor_extended_features(void)
{
        struct cpuid_regs regs = {
                .eax = 0x80000001
        };

        if (cpuid_max_ext_leaf < 0x80000001) {
                panic("x86: expected cpuid leaf 0x80000001\n");
        }

        cpuid(&regs);

        if (regs.edx & (1 << 26)) {
                cpu_1gb_pages_available = true;
        }

        if (cpu_vendor == CPU_VENDOR_AMD && regs.ecx & (1 << 6)) {
                cpu_sse4a_available = true;
        }

        print("x86: extended leaf reports %s%s\n",
                cpu_1gb_pages_available ? "1GB pages " : "",
                cpu_sse4a_available ? "SSE4A " : "");
}


static void
detect_xsave_features(void)
{
        /* We only care about x87, SSE, AVX, and AVX512 */
        struct cpuid_regs regs = {
                .eax = 0x0d,
                .ecx = 0x00
        };

        if (!cpu_xsave_available) {
                return;
        }

        if (cpuid_max_leaf < 0x0d) {
                print("x86: XSAVE leaf is not supported\n");
                return;
        }

        cpuid(&regs);

        if (!(regs.eax & XSAVE_FEAT_X87)) {
                panic("x86: XSAVE does not save x87 state\n");
        }

        if (!(regs.eax & XSAVE_FEAT_SSE)) {
                panic("x86: XSAVE does not save SSE state\n");
        }

        if ((cpu_avx_available || cpu_avx2_available) && !(regs.eax & XSAVE_FEAT_AVX)) {
                panic("x86: XSAVE does not save AVX state\n");
        }

        if (cpu_avx512f_available && !(regs.eax && XSAVE_FEAT_AVX512_OPMASK)) {
                panic("x86: XSAVE does not save AVX512 Opmask state\n");
        }

        if (cpu_avx512f_available && !(regs.eax & XSAVE_FEAT_AVX512_ZMM_HI256)) {
                panic("x86: XSAVE does not save upper 256 bits of AVX512 ZMM state\n");
        }

        if (cpu_avx512f_available && !(regs.eax & XSAVE_FEAT_AVX512_HI16_ZMM)) {
                panic("x86: XSAVE does not save upper 16 ZMM registers state\n");
        }

        xcr0_features = XSAVE_FEAT_SSE | XSAVE_FEAT_X87;
        if (cpu_avx_available) {
                xcr0_features |= XSAVE_FEAT_AVX;
        }
        if (cpu_avx512f_available) {
                xcr0_features |= XSAVE_FEAT_AVX512_OPMASK | XSAVE_FEAT_AVX512_ZMM_HI256 | XSAVE_FEAT_AVX512_HI16_ZMM;
        }

        /*
         * To get the size required by the XSAVE area, we first have to indicate the
         * features we are interested in
         */

        sse_setup();

        xsave_setup();

        xcr0_features_set();

        /* Now, good to go */
        regs.eax = 0x0d;
        regs.ecx = 0;
        cpuid(&regs);

        cpu_xsave_size = regs.ebx;

}


void
cpu_features_detect(void)
{
        detect_vendor_and_leafs();
        detect_processor_features();
        detect_structured_extended_feature_identifiers();
        detect_processor_extended_features();
        detect_address_sizes();
        detect_xsave_features();

        amd_svm_detect();
}


static bool
cpuid_0x1b_level(u32 level, u32 *shift, u32 *id)
{
        struct cpuid_regs regs = { .eax = 0x0b, .ecx = level };
        u32 x2apic_id, mask, next_shift;
        bool last_level;

        cpuid(&regs);
        
        x2apic_id = regs.edx;
        last_level = (regs.ebx & 0xffff) == 0;
        next_shift = regs.eax & 0x1f;
        *id = 0;

        if (last_level) {
                next_shift = 32;
        }

        mask = (u32) (1ULL << (next_shift - *shift)) - 1;

        *id = (x2apic_id >> *shift) & mask;
        *shift = next_shift;

        return !last_level;
}


void
cpu_topology_detect(void)
{
        u32 package = 0, core = 0, thread = 0, shift = 0;

        if (cpuid_max_leaf < 0x0b) {
                panic("x86: CPU topology information not available\n");
        }

        if (!cpuid_0x1b_level(0, &shift, &thread)) {
                panic("x86: CPU topology information not available\n");
        }

        if (cpuid_0x1b_level(1, &shift, &core)) {
                cpuid_0x1b_level(2, &shift, &package);
        }

        print("x86: CPU %u (APIC ID %u) is on package %u, core %u, thread %u.\n",
              cpu_get_id(), cpu_get_hw_id(), package, core, thread);

        cpu_topology_setup(package, core, thread);
}