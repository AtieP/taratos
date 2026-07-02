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


#include "amd.h"
#include <arch/x86/x86.h>
#include <arch/x86/features.h>
#include <lib/print.h>
#include <vm/vm.h>
#include <vm/vaccelerator.h>
#include <cpu.h>
#include <panic.h>


static bool avic_supported;
static bool x2avic_supported;
static bool vmcb_clean_supported;
static bool decode_assist;

#define MSR_AMD_VM_CR 0xc0010114
#define MSR_AMD_VM_CR_DPD (1U << 0)
#define MSR_AMD_VM_CR_R_INIT (1U << 1)
#define MSR_AMD_VM_CR_DIS_A20M (1U << 2)
#define MSR_AMD_VM_CR_LOCK (1U << 3)
#define MSR_AMD_VM_CR_SVMDIS (1U << 4)

#define MSR_AMD_VM_HSAVE_PA 0xc0010117

#define INTERCEPT_1_INTR        (1U << 0)
#define INTERCEPT_1_NMI         (1U << 1)
#define INTERCEPT_1_SMI         (1U << 2)
#define INTERCEPT_1_INIT        (1U << 3)
#define INTERCEPT_1_VINTR       (1U << 4)
#define INTERCEPT_1_CR0_O_MP_TS (1U << 5)
#define INTERCEPT_1_R_IDTR      (1U << 6)
#define INTERCEPT_1_R_GDTR      (1U << 7)
#define INTERCEPT_1_R_LDTR      (1U << 8)
#define INTERCEPT_1_R_TR        (1U << 9)
#define INTERCEPT_1_W_IDTR      (1U << 10)
#define INTERCEPT_1_W_GDTR      (1U << 11)
#define INTERCEPT_1_W_LDTR      (1U << 12)
#define INTERCEPT_1_W_TR        (1U << 13)
#define INTERCEPT_1_RDTSC       (1U << 14)
#define INTERCEPT_1_RDPMC       (1U << 15)
#define INTERCEPT_1_PUSHF       (1U << 16)
#define INTERCEPT_1_POPF        (1U << 17)
#define INTERCEPT_1_CPUID       (1U << 18)
#define INTERCEPT_1_RSM         (1U << 19)
#define INTERCEPT_1_IRET        (1U << 20)
#define INTERCEPT_1_INTN        (1U << 21)
#define INTERCEPT_1_INVD        (1U << 22)
#define INTERCEPT_1_PAUSE       (1U << 23)
#define INTERCEPT_1_HLT         (1U << 24)
#define INTERCEPT_1_INVLPG      (1U << 25)
#define INTERCEPT_1_INVLPGA     (1U << 26)
#define INTERCEPT_1_IOIO_PROT   (1U << 27)
#define INTERCEPT_1_MSR_PROT    (1U << 28)
#define INTERCEPT_1_TASK_SWITCH (1U << 29)
#define INTERCEPT_1_FERR_FREEZE (1U << 30)
#define INTERCEPT_1_SHUTDOWN    (1U << 31)

#define INTERCEPT_2_VMRUN       (1U << 0)
#define INTERCEPT_2_VMMCALL     (1U << 1)
#define INTERCEPT_2_VMLOAD      (1U << 2)
#define INTERCEPT_2_VMSAVE      (1U << 3)
#define INTERCEPT_2_STGI        (1U << 4)
#define INTERCEPT_2_CLGI        (1U << 5)
#define INTERCEPT_2_SKINIT      (1U << 6)
#define INTERCEPT_2_RDTSCP      (1U << 7)
#define INTERCEPT_2_ICEBP       (1U << 8)
#define INTERCEPT_2_WBINVD      (1U << 9)
#define INTERCEPT_2_MONITOR     (1U << 10)
#define INTERCEPT_2_MWAIT       (1U << 11)
#define INTERCEPT_2_MWAIT_ARMED (1U << 12)
#define INTERCEPT_2_XSETBV      (1U << 13)
#define INTERCEPT_2_RDPRU       (1U << 14)
#define INTERCEPT_2_EFER_AFTER  (1U << 15)

#define INTERCEPT_3_INVLPGB             (1U << 0)
#define INTERCEPT_3_ONLY_ILL_INVLPGB    (1U << 1)
#define INTERCEPT_3_INVPCID             (1U << 2)
#define INTERCEPT_3_MCOMMIT             (1U << 3)
#define INTERCEPT_3_TLBSYNC             (1U << 4)
#define INTERCEPT_3_BUS_LOCK            (1U << 5)
#define INTERCEPT_3_HLT_NO_PENDING_VIRQ (1U << 6)

#define TLB_CONTROL_NOTHING             0
#define TLB_CONTROL_FLUSH_ALL           1
#define TLB_CONTROL_THIS_TLB            2
#define TLB_CONTROL_THIS_TLB_NON_GLOBAL 3

#define RAP_ALLOW_LARGER_RAP            1
#define RAP_CLEAR_RAP                   2

/* Applicable in v_flags_1 */
#define V_IRQ                           (1U << 0)
#define VGIF                            (1U << 1)
#define V_NMI                           (1U << 2)
#define V_NMI_MASK                      (1U << 3)

/* Applicable in v_intr_prio_ign_tpr */
#define V_IGN_TPR                       (1U << 4)

/* Applicable in v_flags_2 */
#define V_INTR_MASKING                  (1U << 0)
#define AMD_VIRTUAL_GIF_ENABLED         (1U << 1)
#define V_NMI_ENABLE                    (1U << 2)
#define X2AVIC_ENABLE                   (1U << 6)
#define AVIC_ENABLE                     (1U << 7)

#define INTERRUPT_SHADOW                (1U << 0)
#define GUEST_INTERRUPT_SHADOW          (1U << 1)

#define PAGING_INFO_NP_ENABLE           (1U << 0)
#define PAGING_INFO_SEV_ENABLE          (1U << 1)
#define PAGING_INFO_SEV_ENC_ENABLE      (1U << 2)
#define PAGING_INFO_GMET                (1U << 3)
#define PAGING_INFO_SSS_CHECK_EN        (1U << 4)
#define PAGING_INFO_VIRTUAL_TRANSP_EXEC (1U << 5)
#define PAGING_INFO_RO_GUEST_PT         (1U << 6)
#define PAGING_INFO_INVLPGB_TLBSYNC     (1U << 7)

#define VIRT_ENABLES_LBR                (1U << 0)
#define VIRT_ENABLES_VMSAVE_VMLOAD      (1U << 1)
#define VIRT_ENABLES_IBS                (1U << 2)
#define VIRT_ENABLES_PMC                (1U << 3)

#define VMCB_CLEAN_INTERCEPTS           (1U << 0)
#define VMCB_CLEAN_IOPM                 (1U << 1)
#define VMCB_CLEAN_ASID                 (1U << 2)
#define VMCB_CLEAN_TPR                  (1U << 3)
#define VMCB_CLEAN_NP                   (1U << 4)
#define VMCB_CLEAN_CRX                  (1U << 5)
#define VMCB_CLEAN_DRX                  (1U << 6)
#define VMCB_CLEAN_DT                   (1U << 7)
#define VMCB_CLEAN_SEG                  (1U << 8)
#define VMCB_CLEAN_CR2                  (1U << 9)
#define VMCB_CLEAN_LBR                  (1U << 10)
#define VMCB_CLEAN_AVIC                 (1U << 11)
#define VMCB_CLEAN_CET                  (1U << 12)


struct vmcb;
struct amd_svm_vcpu {
        struct x86_vcpu parent;

        /* Little trick to be able to work with assembly code easier */
        struct {
                paddr_t vmcb_ptr;
                paddr_t host_vmcb_ptr;
                struct x86_vcpu_register_state *regs_ptr;
        } asm_ptrs;

        struct vmcb *vmcb;
        paddr_t vmcb_pa;

#define IOPM_ORDER  2   /* 16 KiB (we actually only need 12 KiB) */
        paddr_t iopm_pa;
        void *iopm;

#define MSRPM_ORDER 1   /* 8 KiB */
        paddr_t msrpm_pa;
        void *msrpm;
};


/*******************************************************************************
 * VMCB
 *******************************************************************************/

struct vmcb_control {
        u16 cr_read_intercept;
        u16 cr_write_intercept;
        u16 dr_read_intercept;
        u16 dr_write_intercept;
        u32 exception_intercept;
        u32 intercept_1;
        u16 intercept_2;
        u16 cr_write_intercept_after;
        u32 intercept_3;
        u32 reserved0[9];
        u16 pause_filter_threshold;
        u16 pause_filter_count;
        u64 iopm_base_pa;
        u64 msrpm_base_pa;
        u64 tsc_offset;
        u32 guest_asid;
        u8  tlb_control;
        u8  rap;
        u16 reserved1;
        u8  v_tpr;
        u8  v_flags_1;
        u8  v_intr_prio_ign_tpr;
        u8  v_flags_2;
        u8  v_intr_vector;
        u8  reserved2[3];
        u64 interrupt_shadow;
        u64 exitcode;
        u64 exitinfo1;
        u64 exitinfo2;
        u64 exitintinfo;
        u64 paging_info;
        u64 avic_apic_bar;
        u64 ghcb_pa;
        u64 event_inj;
        u64 n_cr3;
        u64 virt_enables;
        u32 vmcb_clean_bits;
        u32 reserved3;
        u64 nrip;
        u8  ip_fetched_bytes_nr;
        u8  ip_fetches_bytes[15];
        u64 avic_apic_backing_page;
        u64 reserved4;
        u64 avic_logical_table_ptr;
        u64 avic_physical_table;
        u64 reserved5;
        u64 vmsa_ptr;
        u64 vmgexit_rax;
        u8  vmgexit_cpl;
        u8  reserved6[7];
        u16 bus_lock_threshold_counter;
        u8  reserved7[18];
        u8  update_irr;
        u8  reserved8[3];
        u64 allowed_sev_features;
        u64 guest_sev_features;
        u64 reserved9;
        u8  requested_irr[32];
        u8  reserved10[624];
        u8  available[32];
} __packed;


static_assert(sizeof(struct vmcb_control) == 0x400);


struct vmcb_segment {
        u16 selector;
        u16 attrib;
        u32 limit;
        u64 base;
} __packed;


struct vmcb_state {
        struct vmcb_segment es, cs, ss, ds, fs, gs;
        struct vmcb_segment gdtr, ldtr, idtr, tr;
        u8  reserved0[43];
        u8  cpl;
        u32 reserved1;
        u64 efer;
        u64 reserved2;
        u64 perf_ctl0;
        u64 perf_ctr0;
        u64 perf_ctl1;
        u64 perf_ctr1;
        u64 perf_ctl2;
        u64 perf_ctr2;
        u64 perf_ctl3;
        u64 perf_ctr3;
        u64 perf_ctl4;
        u64 perf_ctr4;
        u64 perf_ctl5;
        u64 perf_ctr5;
        u64 reserved3;
        u64 cr4;
        u64 cr3;
        u64 cr0;
        u64 dr7;
        u64 dr6;
        u64 rflags;
        u64 rip;
        u8  reserved4[64];
        u64 instr_retired_ctr;
        u64 perf_ctr_global_sts;
        u64 perf_ctr_global_ctl;
        u64 rsp;
        u64 s_cet;
        u64 ssp;
        u64 isst_addr;
        u64 rax;
        u64 star;
        u64 lstar;
        u64 cstar;
        u64 sfmask;
        u64 kernelgsbase;
        u64 sysenter_cs;
        u64 sysenter_esp;
        u64 sysenter_eip;
        u64 cr2;
        u8  reserved5[32];
        u64 g_pat;
        u64 dbgctl;
        u64 br_from;
        u64 br_to;
        u64 lastexcpfrom;
        u64 lastexcpto;
        u64 dbgextnctl;
        u8  reserved6[64];
        u64 spec_ctrl;
        u8  reserved7[904];
        u64 lbr_stack_from_to[32];
        u64 lbr_select;
        u64 ibs_fetch_ctl;
        u64 ibs_fetch_linaddr;
        u64 ibs_op_ctl;
        u64 ibs_op_rip;
        u64 ibs_op_data;
        u64 ibs_op_data2;
        u64 ibs_op_data3;
        u64 ibs_dc_linaddr;
        u64 bp_ibstgt_rip;
        u64 ic_ib_extd_ctl;
};


struct vmcb {
        struct vmcb_control control;
        struct vmcb_state state;
} __packed;


static_assert(sizeof(struct vmcb) <= 0x1000);


static int
vmcb_control_init(struct amd_svm_vcpu *vcpu)
{
        struct vmcb_control *vmcb = &vcpu->vmcb->control;
        void *iopm, *msrpm;

        msrpm = pages_alloc_map(MSRPM_ORDER, PAGES_ALLOC_KERNEL_ZERO);
        if (!msrpm) {
                return -ERROR_OUT_OF_MEMORY;
        }

        iopm = pages_alloc_map(IOPM_ORDER, PAGES_ALLOC_KERNEL_ZERO);
        if (!iopm) {
                pages_free_map(msrpm);
                return -ERROR_OUT_OF_MEMORY;
        }

        vcpu->msrpm = msrpm;
        vcpu->iopm = iopm;

        vcpu->msrpm_pa = phys_rvmap(msrpm);
        vcpu->iopm_pa = phys_rvmap(iopm);

        /*
         * NPT is implied, we don't have to intercept CR2 nor CR3.
         * The TPR is virtualized, so CR8 can be excluded too
         */
        vmcb->cr_read_intercept  = 0xffff & ~((1 << 2) | (1 << 3) | (1 << 8));
        vmcb->cr_write_intercept = 0xffff & ~((1 << 2) | (1 << 3) | (1 << 8));

        vmcb->dr_read_intercept = 0xffff;
        vmcb->dr_write_intercept = 0xffff;

        vmcb->exception_intercept = 0xffffffff;
        vmcb->intercept_1 =
                INTERCEPT_1_INTR | INTERCEPT_1_NMI | INTERCEPT_1_INIT
                | INTERCEPT_1_VINTR | INTERCEPT_1_CR0_O_MP_TS | INTERCEPT_1_CPUID
                | INTERCEPT_1_RSM | INTERCEPT_1_HLT | INTERCEPT_1_IOIO_PROT
                | INTERCEPT_1_MSR_PROT | INTERCEPT_1_FERR_FREEZE | INTERCEPT_1_SHUTDOWN;

        vmcb->intercept_2 = INTERCEPT_2_VMRUN;

        vmcb->v_flags_2 = V_INTR_MASKING;
        
        vmcb->guest_asid = 1;   /* TODO: allocate this */

        vmcb->iopm_base_pa = vcpu->iopm_pa;
        vmcb->msrpm_base_pa = vcpu->msrpm_pa;

        vmcb->paging_info = PAGING_INFO_NP_ENABLE;

        /* Check NPT is working */

        // /* intercept all interactions with io ports and msrs */
        memset(msrpm, 0xff, 4096 << MSRPM_ORDER);
        memset(iopm, 0xff, 4096 << IOPM_ORDER);

        paddr_t pml4 = pages_alloc_phys(0, PAGES_ALLOC_KERNEL_ZERO);
        if (!pml4) panic("pml4_1\n");

        paddr_t pml3 = pages_alloc_phys(0, PAGES_ALLOC_KERNEL_ZERO);
        if (!pml3) panic("pml3_2");

        paddr_t pml2 = pages_alloc_phys(0, PAGES_ALLOC_KERNEL_ZERO);
        if (!pml2) panic("pml2_2");

        paddr_t pml1_1 = pages_alloc_phys(0, PAGES_ALLOC_KERNEL_ZERO);
        paddr_t pml1_2 = pages_alloc_phys(0, PAGES_ALLOC_KERNEL_ZERO);
        if (!pml1_1) panic("pml1_1\n");
        if (!pml1_2) panic("pml1_2");

        paddr_t code = pages_alloc_phys(0, PAGES_ALLOC_KERNEL_ZERO);
        if (!code) panic("code");

        print("svm: NPT %lx -> %lx -> %lx -> %lx -> %lx\n", pml4, pml3, pml2, pml1_1, code);
        print("svm: NPT %lx -> %lx -> %lx -> %lx -> %lx\n", pml4, pml3, pml2, pml1_2, code);

        u64 addr;

        /* high page of high BIOS area */
        addr = 0xfffffff0ULL + 16ULL - 4096ULL;
        ((u64 *) phys_map(pml4))[(addr >> 39) & 0x1ff] = pml3 | 1 | 2 | 4;
        ((u64 *) phys_map(pml3))[(addr >> 30) & 0x1ff] = pml2 | 1 | 2 | 4;
        ((u64 *) phys_map(pml2))[(addr >> 21) & 0x1ff] = pml1_1 | 1 | 2 | 4;
        ((u64 *) phys_map(pml1_1))[(addr >> 12) & 0x1ff] = code | 1 | 2 | 4;

        /* high page of low BIOS area */
        addr = 0xff000ULL;
        ((u64 *) phys_map(pml4))[(addr >> 39) & 0x1ff] = pml3 | 1 | 2 | 4;
        ((u64 *) phys_map(pml3))[(addr >> 30) & 0x1ff] = pml2 | 1 | 2 | 4;
        ((u64 *) phys_map(pml2))[(addr >> 21) & 0x1ff] = pml1_2 | 1 | 2 | 4;
        ((u64 *) phys_map(pml1_2))[(addr >> 12) & 0x1ff] = code | 1 | 2 | 4;

        extern char test_code[];
        memcpy(phys_map(code), test_code, PAGE_SIZE);

        vmcb->n_cr3 = pml4;

        return 0;
}


static void
vmcb_state_init_common(struct x86_vcpu_register_state *regs, struct vmcb_control *control, struct vmcb_state *state)
{
        regs->cr2 = 0; state->cr2 = 0;
        regs->cr3 = 0; state->cr3 = 0;
        regs->cr4 = 0; state->cr4 = 0;
        regs->cr8 = 0; control->v_tpr = 0;

        regs->efer = EFER_SVME; state->efer = EFER_SVME;
        regs->rip = 0xfff0; state->rip = 0xfff0;

        state->rflags = 0x02;

        state->cs.selector = 0xf000;
        state->cs.base = 0xffff0000;
        state->cs.limit = 0xffff;
        state->cs.attrib = 0b000010011010;

        state->ds.selector = 0x0000;
        state->ds.base = 0;
        state->ds.limit = 0xffff;
        state->ds.attrib = 0b000010010010;
        memcpy(&state->es, &state->ds, sizeof(state->ds));
        memcpy(&state->fs, &state->ds, sizeof(state->ds));
        memcpy(&state->gs, &state->ds, sizeof(state->ds));
        memcpy(&state->ss, &state->ds, sizeof(state->ds));

        state->gdtr.base = 0;
        state->gdtr.limit = 0xffff;

        state->idtr.base = 0;
        state->idtr.limit = 0xffff;

        state->ldtr.selector = 0;
        state->ldtr.base = 0;
        state->ldtr.limit = 0xffff;
        state->ldtr.attrib = 0b000010000010;

        state->tr.selector = 0;
        state->tr.base = 0;
        state->tr.limit = 0xffff;
        state->tr.attrib = 0b000010000011;

        state->rax = 0; regs->rax = 0;

        regs->rdx = 0x00a40f41; /* TODO: use actual stepping, model, family */
        regs->rbx = 0; regs->rcx = 0; regs->rbp = 0;
        regs->rsp = 0; state->rsp = 0;
        regs->rdi = 0; regs->rsi = 0; regs->r8 = 0; regs->r9 = 0; regs->r10 = 0;
        regs->r11 = 0; regs->r12 = 0; regs->r13 = 0; regs->r14 = 0; regs->r15 = 0;

        regs->dr0 = 0; regs->dr1 = 0; regs->dr2 = 0; regs->dr3 = 0;
        regs->dr6 = 0xffff0ff0; state->dr6 = 0xffff0ff0;
        regs->dr7 = 0; state->dr7 = 0;
}

static void
vmcb_state_init_after_reset(struct x86_vcpu_register_state *regs, struct vmcb_control *control, struct vmcb_state *state)
{
        vmcb_state_init_common(regs, control, state);

        regs->cr0 = CR0_CD | CR0_NW | CR0_ET;
        state->cr0 = CR0_ET;

        /* Todo: x87 state, SSE state, MTRR, Machine Check */
        regs->smbase = 0x30000;
        regs->xcr0 = 1;
        regs->pkru = 0;
}


static void
vmcb_state_init_after_init(struct x86_vcpu_register_state *regs, struct vmcb_control *control, struct vmcb_state *state)
{
        vmcb_state_init_common(regs, control, state);

        regs->cr0 = (regs->cr0 & (CR0_CD | CR0_NW)) | CR0_ET;
        state->cr0 = CR0_ET;
}


static int
vmcb_init(struct amd_svm_vcpu *vcpu)
{
        struct vmcb *vmcb = vcpu->vmcb;
        int err;

        err = vmcb_control_init(vcpu);
        if (err) {
                return err;
        }

        vmcb_state_init_after_reset(&vcpu->parent.regs, &vmcb->control, &vmcb->state);

        return 0;
}


/*******************************************************************************
 * AMD SVM Virtual Accelerator
 *******************************************************************************/


static struct vcpu *
svm_vaccelerator_vcpu_create(struct vm *vm)
{
        return (struct vcpu *) vobject_create("x86-vcpu-svm", vm, nullptr);
}


static void
svm_vaccelerator_interface_init(struct vinterface *vinterface)
{
        struct vaccelerator_interface *vaccelerator_interface = (struct vaccelerator_interface *) vinterface;

        vaccelerator_interface->vcpu_create = svm_vaccelerator_vcpu_create;
}


static struct vtype svm_vaccelerator = {
        .name = "svm",
        .parent = "vaccelerator",

        .vinterface_size = sizeof(struct vaccelerator_interface),
        .vinterface_init = svm_vaccelerator_interface_init
};


int
amd_svm_vaccelerator_register(void)
{
        return vtype_register(&svm_vaccelerator);
}


/*******************************************************************************
 * AMD SVM Virtual CPU
 *******************************************************************************/


extern void vcpu_svm_exec_asm(void *asm_ptrs);


static inline void
stgi(void)
{
        asm volatile("stgi" ::: "memory");
}


static inline void
clgi(void)
{
        asm volatile("clgi" ::: "memory");
}


static int
vcpu_svm_exec(struct vcpu *vcpu)
{
        struct amd_svm_vcpu *svm_vcpu = (struct amd_svm_vcpu  *) vcpu;
        struct x86_vcpu_register_state *x86_state = (struct x86_vcpu_register_state *) vcpu;
        struct cpu *cpu;
        struct vmcb *vmcb = svm_vcpu->vmcb;

        /*
         * The host RFLAGS.IF will control whether external interrupts will be processed.
         * However, during the setup for the VMRUN, we cannot be using cli and sti since
         * it is racy, so we clear GIF, which is set on VMRUN, and then cleared
         * when it returns.
         */

        print("Entering VM...\n");

loop:
        clgi();

        arch_cpu_irqs_disable();

        cpu = cpu_get();

        svm_vcpu->asm_ptrs.host_vmcb_ptr = cpu->arch_cpu_data.svm.host_vmcb_pa;

        vcpu_svm_exec_asm(&svm_vcpu->asm_ptrs);
        
        stgi();

        arch_cpu_irqs_enable();

        if (vmcb->control.exitcode) {
                /* e9 demo */
                if (vmcb->control.exitcode == 0x7b) { /* VMEXIT_IOIO */
                        if ((vmcb->control.exitinfo1 >> 16) == 0xe9
                                && (vmcb->control.exitinfo1 & (1 << 4))) {
                                /* out dx, al */
                                char str[] = { '\e', '[', '3', '2', 'm', (u8) vmcb->state.rax, '\e', '[', '0', 'm', 0 };
                                print(str);
                                vmcb->state.rip = vmcb->control.exitinfo2;
                                goto loop;
                        }
                } else if (vmcb->control.exitcode == 0x78) {
                        print("Guest has executed halt.\n");
                } else {
                        print("exit reason: %lx, %lx, %lx at guest rip %lx\n",
                                vmcb->control.exitcode, vmcb->control.exitinfo1, vmcb->control.exitinfo2,
                                vmcb->state.rip);
                }
        }

        return 0;
}


static void
vcpu_svm_vinterface_init(struct vinterface *vinterface)
{
        struct vcpu_interface *vcpu_interface = (struct vcpu_interface *) vinterface;

        vcpu_interface->exec = vcpu_svm_exec;
}


static int
vcpu_svm_vobject_init(struct vobject *vobject)
{
        struct amd_svm_vcpu *vcpu = (struct amd_svm_vcpu *) vobject;
        int err;

        vcpu->vmcb = pages_alloc_map(0, PAGES_ALLOC_KERNEL_ZERO);
        if (!vcpu->vmcb) {
                return -ERROR_OUT_OF_MEMORY;
        }

        err = vmcb_init(vcpu);
        if (err) {
                pages_free_map(vcpu->vmcb);
                return err;
        }

        vcpu->vmcb_pa = phys_rvmap(vcpu->vmcb);

        vcpu->asm_ptrs.vmcb_ptr = vcpu->vmcb_pa;
        vcpu->asm_ptrs.regs_ptr = &vcpu->parent.regs;

        return 0;
}


static struct vtype vcpu_svm = {
        .name = "x86-vcpu-svm",
        .parent = "x86-vcpu",

        .vinterface_size = sizeof(struct vcpu_interface),
        .vinterface_init = vcpu_svm_vinterface_init,

        .vobject_size = sizeof(struct amd_svm_vcpu),
        .vobject_init = vcpu_svm_vobject_init
};


int
amd_svm_vcpu_register(void)
{
        return vtype_register(&vcpu_svm);
}


/*******************************************************************************
 * AMD SVM Detection and initialization
 *******************************************************************************/


static void
detect_svm_features(void)
{
        struct cpuid_regs regs = { .eax = 0x8000000a };

        if (cpuid_max_ext_leaf < 0x8000000a) {
                print("x86: SVM leaf is not supported, refusing to use SVM\n");
                return;
        }

        cpuid(&regs);

        if (!(regs.edx & (1 << 0))) {
                print("x86: NPT not supported for SVM, refusing to use SVM\n");
                return;
        }

        if (regs.edx & (1 << 5)) {
                vmcb_clean_supported = true;
        }

        if (regs.edx & (1 << 7)) {
                decode_assist = true;
        }

        if (regs.edx & (1 << 13)) {
                avic_supported = true;
        }

        if (regs.edx & (1 << 18)) {
                x2avic_supported = true;
        }

        cpu_svm_available = true;

        print("x86: Using SVM features NPT %s%s%s%s\n",
                vmcb_clean_supported ? "VMCBClean " : "",
                decode_assist ? "DecodeAssists " : "",
                avic_supported ? "AVIC " : "",
                x2avic_supported ? "X2AVIC " : "");
}


void
amd_svm_detect(void)
{
        struct cpuid_regs cpuid_regs = { .eax = 0x80000001 };
        struct msr_regs msr_regs;

        if (cpu_vendor != CPU_VENDOR_AMD || cpuid_max_ext_leaf < 0x80000001) {
                return;
        }

        cpuid(&cpuid_regs);

        /* SVM bit */
        if (!(cpuid_regs.ecx & (1 << 2))) {
                return;
        }

        msr_regs.ecx = MSR_AMD_VM_CR;
        rdmsr(&msr_regs);

        if (msr_regs.eax & MSR_AMD_VM_CR_SVMDIS) {
                print("x86: SVM is supported, but disabled (check BIOS settings?)\n");
                return;
        }

        print("x86: SVM is supported\n");

        detect_svm_features();
}


static void
hsave_set(paddr_t hsave)
{
        struct msr_regs regs = {
                .ecx = MSR_AMD_VM_HSAVE_PA,
                .eax = (u32) hsave,
                .edx = (u32) (hsave >> 32)
        };

        wrmsr(&regs);
}


static void
vmsave(paddr_t vmcb)
{
        asm volatile("vmsave %0" :: "a"(vmcb) : "memory");
}


void
amd_svm_enable(void)
{
        /* TODO: do not panic. */
        struct msr_regs msr_regs;
        paddr_t hsave_pa;
        paddr_t host_vmcb_pa;
        struct cpu *cpu = cpu_get();

        msr_regs.ecx = MSR_EFER;
        rdmsr(&msr_regs);

        msr_regs.eax |= EFER_SVME;
        wrmsr(&msr_regs);

        hsave_pa = pages_alloc_task_phys(&cpu->idle_task, 0, PAGES_ALLOC_KERNEL_ZERO | PAGES_ALLOC_TRY_HARD);
        if (!hsave_pa) {
                panic("x86: could not allocate HSAVE SVM area for CPU %d\n", cpu->id);
        }

        host_vmcb_pa = pages_alloc_task_phys(&cpu->idle_task, 0, PAGES_ALLOC_KERNEL_ZERO | PAGES_ALLOC_TRY_HARD);
        if (!host_vmcb_pa) {
                panic("x86: could not allocate host VMCB SVM area for CPU %d\n", cpu->id);
        }

        cpu->arch_cpu_data.svm.hsave_pa = hsave_pa;
        cpu->arch_cpu_data.svm.host_vmcb_pa = host_vmcb_pa;
        cpu->arch_cpu_data.svm.host_vmcb = phys_map(host_vmcb_pa);

        hsave_set(hsave_pa);

        /*
         * By this point, we have already set the FS, GS, LDTR, KernelGsBase,
         * and the SYSCALL related registers for this CPU. Save them in our
         * host VMCB, so that we can later swap them atomically with the guest
         * ones.
         */
        vmsave(host_vmcb_pa);
}

