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


#include <drivers/pci/pci.h>
#include <lib/print.h>


struct nvme_pci_data {
        void *mmio;
        u16 io;
        struct pci_device *pci_device;
};


static struct pci_driver_ids nvme_pci_ids[] = {
        { .class = 0x01, .subclass = 0x08, .interface = 0x02 },
};


static void
nvme_pci_bars_read(struct nvme_pci_data *nvme_pci)
{
        nvme_pci->mmio = pci_bar_map(nvme_pci->pci_device, 0);
}


static void
nvme_irq_handler(void *)
{
        print("============\nHELLO FROM MSI HANDLER FOR NVME!\n============\n");
}


        struct a_s_q_e {
                u32 cdw0;
                u32 nsid;
                u32 cdw2;
                u32 cdw3;
                u64 mptr;
                union {
                        struct {
                                u64 prp1;
                                u64 prp2;
                        };
                        struct {
                                u64 sgl1;
                                u64 sgl2;
                        };
                };
                u32 cdw10;
                u32 cdw11;
                u32 cdw12;
                u32 cdw13;
                u32 cdw14;
                u32 cdw15;
        } __packed;

        static_assert(sizeof(struct a_s_q_e) == 64);

        struct a_c_q_e {
                u32 dw0;
                u32 dw1;
                u16 sq_head;
                u16 sq_id;
                u16 cmd_id;
                u16 status;
        } __packed;

        static_assert(sizeof(struct a_c_q_e) == 16);

static int
nvme_pci_setup(struct pci_device *pci_device)
{
        /* Just to test the MSI API */

        struct nvme_pci_data *nvme_pci = malloc(sizeof(struct nvme_pci_data), OBJECT_ALLOC_ZERO);
        if (!nvme_pci) {
                return -ERROR_OUT_OF_MEMORY;
        }
        struct device *device = pci_device->device;
        extern void panic(const char *, ...);

        // if (!device->iommu_group)  {
        //         print("nvme not behinf iommu\n");
        //         return 0;
        // }
        struct iommu_dma_domain *dom;

        pci_device->private_data = nvme_pci;
        nvme_pci->pci_device = pci_device;

        nvme_pci_bars_read(nvme_pci);
        pci_memory_enable(pci_device);

        if (IS_ERR_PTR(nvme_pci->mmio)) {
                print("nvme: mmio map error sbdf %x\n", pci_device->address);
                return PTR_ERR(nvme_pci->mmio);
        }

        pci_bus_master_enable(pci_device);

        print("nvme: SBDF %x, %u MSIs, BAR %p %s\n",
                pci_device->address, pci_msi_vectors_capable(pci_device), nvme_pci->mmio,
                pci_device->is_vf ? "VF" : "");

        /* reset controller */
        writed(nvme_pci->mmio + 0x14, 0);

        unsigned msi_vecs = pci_msi_vectors_capable(pci_device);
        if (msi_vecs > 0) {
                print("enabling msi 1\n");
                if (pci_msi_vectors_request(pci_device, 1)) {
                        panic("msi vecs request fail\n");
                }
                unsigned int irq_nr;
                if ((irq_nr = pci_msi_irqs_register(pci_device, 1)) < 0) {
                        panic("msi vecs register fail\n");
                }
                print("we have irq nr %u\n", irq_nr);
                if (irq_register("nvme", irq_nr, nvme_irq_handler, nullptr, IRQ_TRIGGER_EDGE, nullptr)) {
                        panic("irq register fail\n");
                }

                irq_enable(irq_nr);
        }

        // read capabilities
        u64 dstrd = (readq(nvme_pci->mmio + 0) >> 32) & 0x0f;
        u64 mpsmin = (readq(nvme_pci->mmio + 0) >> 48) & 0x0f;
        u64 mqes = ((readq(nvme_pci->mmio + 0)) & 0xffff) + 1;
        u64 cqr = ((readq(nvme_pci->mmio + 0) >> 1) & 0x01);
        // print("nvme: dstrd %u mpsmin %u mqes %u cqr %u\n", dstrd, mpsmin, mqes, cqr);

        // set up admin queue
        // submission size=64 bytes,completion size=16
        paddr_t asq = pages_alloc_phys(0, PAGES_ALLOC_KERNEL_ZERO);
        if (!asq) {
                panic("asq fail\n");
        }
        paddr_t acq = pages_alloc_phys(0, PAGES_ALLOC_KERNEL_ZERO);
        if (!acq) {
                panic("acq fail\n");
        }
        unsigned int asq_entries = (PAGE_SIZE / 64) + 1;
        unsigned int acq_entries = (PAGE_SIZE / 16) + 1;

        /***** NORMAL TEST */
#define asq_addr (asq)
#define acq_addr (acq)

        volatile struct a_s_q_e *asq_map = phys_map(asq);
        volatile struct a_c_q_e *acq_map = phys_map(acq);

        /*******************GCR3 TEST  */
        // volatile struct a_s_q_e *asq_map = (void *) 0x15000;
        // volatile struct a_c_q_e *acq_map = (void *) 0x16000;

        // if (kernel_address_space_map_mem(0x15000, 0x16000, asq, asq+0x1000,AS_REGION_READ|AS_REGION_WRITE|AS_REGION_USER))
        //         panic("map1\n");
        // if (kernel_address_space_map_mem(0x16000, 0x17000, acq, acq+0x1000,AS_REGION_READ|AS_REGION_WRITE|AS_REGION_USER))
        //         panic("map2\n");
        // #define asq_addr ((paddr_t)asq_map)
        // #define acq_addr ((paddr_t)acq_map)


        // if (IS_ERR_PTR(dom = iommu_dma_domain_create(IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED, IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED_NO_PASID_AS_PASID_0|IOMMU_DMA_DOMAIN_DOUBLE_TRANSLATED_PASSTHROUGH, device->iommu_group->iommu)))
        //         panic("dom cteate\n");

        // if (iommu_dma_domain_group_add(dom, device->iommu_group))
        //         panic("group add\n");

        /******** */

        // u64 cr3;
        // asm volatile("mov %%cr3, %0" : "=r"(cr3));

        // if (iommu_dma_domain_double_translated_pasid_page_directory_set(dom, 0, cr3&~0xfffULL))
        //         panic("pasid 0 set\n");

        // print("proceeding...\n");
        // asm volatile("stac\n");

        /*******************GCR3 TEST  */



        /************ MAP TEST */
        

//         if (IS_ERR_PTR(dom = iommu_dma_domain_create(IOMMU_DMA_DOMAIN_TRANSLATED, 0, device->iommu_group->iommu))) {
//                 panic("nvme: dom create\n");
//         }

//         if (iommu_dma_domain_group_add(dom, device->iommu_group)) {
//                 panic("nvme: group add\n");
//         }

// #define asq_addr 0x7cb0372ba83f1000
// #define acq_addr 0x469b93bac084d000


//         volatile struct a_s_q_e *asq_map = phys_map(asq);
//         volatile struct a_c_q_e *acq_map = phys_map(acq);

//         if (iommu_dma_domain_translated_map(dom, asq_addr, asq, true, true, false))
//                 panic("map 2 asq\n");

//         if (iommu_dma_domain_translated_map(dom, acq_addr, acq, true, true, false))
//                 panic("map asq\n");

//         print("nvme: mapping GPA %llx -> %llx (ASQ)\n", asq_addr, asq);
//         print("nvme: mapping GPA %llx -> %llx (ACQ)\n", acq_addr, acq);


        /************* MAP TEST */


        // admin queue attributes
        writed(nvme_pci->mmio + 0x24, (acq_entries << 16) | (asq_entries));

        // admin submission/completion queue base address
        writeq(nvme_pci->mmio + 0x28, asq_addr);
        writeq(nvme_pci->mmio + 0x30, acq_addr);

        // enable
        writed(nvme_pci->mmio + 0x14, 1);

        // poll for ready
        // print("nvme: Polling for ready!\n");
        while (!(readd(nvme_pci->mmio + 0x1c) & 1));


        u32 *a_tail = nvme_pci->mmio + 0x1000;
        u32 *a_head = nvme_pci->mmio + 0x1000 + (4 << dstrd);


        //unmask only msi 0
        // print("nvme: Unmasking MSI\n");
        writed(nvme_pci->mmio + 0x10, 1);

        // paddr_t feat_data = pages_alloc_phys(0, PAGES_ALLOC_KERNEL);
        // if (!feat_data) {
        //         panic("no feat data\n");
        // }

        // void *feat_data_ptr = phys_map(feat_data);

        // send get features command
        asq_map[0].cdw0 = (0b10) | (0b10<<2) | (0x69 << 16);
        asq_map[0].cdw10 = 0x07; // number of queues
        asq_map[0].cdw11 = 0;    // we want 1 submission and 1 completion queue
        asq_map[0].cdw14 = 0x00; // no uuid

        // update write pointer
        // print("nvme: Sending command\n");
        writed(a_tail, 1);

        // wait for response
        while (acq_map[0].cmd_id != 0x69) {}

        print("nvme: Controller initialized!\n");
        if (pci_device->is_pf) {
                print("nvme: Controller is a PF with VFs\n");

                /* Enable virtual functions */

                void *id_data = pages_alloc_map(0, PAGES_ALLOC_KERNEL_ZERO);
                if (!id_data) panic("id_data");

                /* Identify the current controller */
                asq_map[1].cdw0 = 0b10 | (0b01 << 2) | (0x68 << 16);
                asq_map[1].prp1 = phys_rvmap(id_data);
                asq_map[1].cdw10 = 0x01;                /* identify controller */
                writed(a_tail, 2);

                while (acq_map[1].cmd_id != 0x68);

                // print("controller id is %u\n", *(u16 *) (id_data + 78));

                /* Identify some features that can be useful with virt */
                asq_map[2].cdw0 = 0b10 | (0b01 << 2) | (0x67 << 16);
                asq_map[2].prp1 = phys_rvmap(id_data);
                asq_map[2].cdw10 = 0x14 | (0 << 16);    /* primary controller caps */
                writed(a_tail, 3);

                while (acq_map[2].cmd_id != 0x67);

                print(
                        "nvme: VQFRT: %u VQRFA: %u VQRFAP: %u VQPRT: %u VQFRSM: %u VQGRAN: %u\n"
                        "      VIFRT: %u VIRFA: %u VIRFAP: %u VIPRT: %u VIFRSM: %u VIGRAN: %u\n",
                        *((u32 *) (id_data + 32)), *((u32 *) (id_data + 36)), *((u16 *) (id_data + 40)), *((u16 *) (id_data + 42)), *((u16 *) (id_data + 44)), *((u16 *) (id_data + 46)),
                        *((u32 *) (id_data + 64)), *((u32 *) (id_data + 68)), *((u16 *) (id_data + 72)), *((u16 *) (id_data + 74)), *((u16 *) (id_data + 76)), *((u16 *) (id_data + 78))
                );

                /* Identify secondary controllers */
                asq_map[3].cdw0 = 0b10 | (0b01 << 2) | (0x66 << 16);
                asq_map[3].prp1 = phys_rvmap(id_data);
                asq_map[3].cdw10 = 0x15 | (0 << 16);
                writed(a_tail, 4);

                while (acq_map[3].cmd_id != 0x66);

                print("nvme: amount of VFs: %hhu (for pretty printing purpuses, limit ourselves to 10 max)\n", *(u8 *) id_data);
                unsigned int vfs = *(u8 *) id_data;

                vfs = min(10, vfs);

                for (unsigned int i = 0; i < vfs; i++) {
                        /* Assign some virtual resources (2) */
                        print("nvme: Secondary controller ID %hu\n", *(u16 *) (id_data + 32 + i * 32));
                        unsigned int id = *(u16 *) (id_data + 32 + i * 32);
                        asq_map[4 + i * 3].cdw0 = 0b00 | (0b111 << 2) | (0x65 << 16);
                        asq_map[4 + i * 3].cdw10 = (0 << 16) | (0 << 8) | 8 | (id << 16);        /* Assign VQ */
                        asq_map[4 + i * 3].cdw11 = 2;
                        writed(a_tail, 4 + i * 3 + 1);
                        while (acq_map[4 + i * 3].cmd_id != 0x65);
                        if ((acq_map[4 + i * 3].status >> 17) & 0xff)
                                panic("bad");

                        asq_map[4 + i * 3 + 1].cdw0 = 0b00 | (0b111 << 2) | (0x64 << 16);
                        asq_map[4 + i * 3 + 1].cdw10 = (0 << 16) | (1 << 8) | 8 | (id << 16);        /* Assign VI */
                        asq_map[4 + i * 3 + 1].cdw11 = 1;
                        writed(a_tail, 4 + i * 3 + 2);
                        while (acq_map[4 + i * 3 + 1].cmd_id != 0x64);
                        if ((acq_map[4 + i * 3 + 1].status >> 17) & 0xff)
                                panic("bad");

                        asq_map[4 + i * 3 + 2].cdw0 = 0b00 | (0b111 << 2) | (0x63 << 16);
                        asq_map[4 + i * 3 + 2].cdw10 = (0 << 16) | (0 << 8) | 9 | (id << 16);        /* Enable VF */
                        writed(a_tail, 4 + i * 3 + 3);
                        while (acq_map[4 + i * 3 + 2].cmd_id != 0x63);
                        if ((acq_map[4 + i * 3 + 2].status >> 17) & 0xff)
                                panic("bad");
                }


                // print("after assignment:\n");

                                /* Identify some features that can be useful with virt */
                asq_map[4 + vfs * 3].cdw0 = 0b10 | (0b01 << 2) | (0x67 << 16);
                asq_map[4 + vfs * 3].prp1 = phys_rvmap(id_data);
                asq_map[4 + vfs * 3].cdw10 = 0x14 | (0 << 16);    /* primary controller caps */
                writed(a_tail, 4 + vfs * 3 + 1);

                while (acq_map[4 + vfs * 3].cmd_id != 0x67);

                print("nvme: %s%s\n",
                        (*(u8 *) (id_data + 4) & 1) ? "VQ resources " : "",
                        (*(u8 *) (id_data + 4) & 2) ? "VI resources " : "");

                print(
                        "nvme: VQFRT: %u VQRFA: %u VQRFAP: %u VQPRT: %u VQFRSM: %u VQGRAN: %u\n"
                        "      VIFRT: %u VIRFA: %u VIRFAP: %u VIPRT: %u VIFRSM: %u VIGRAN: %u\n",
                        *((u32 *) (id_data + 32)), *((u32 *) (id_data + 36)), *((u16 *) (id_data + 40)), *((u16 *) (id_data + 42)), *((u16 *) (id_data + 44)), *((u16 *) (id_data + 46)),
                        *((u32 *) (id_data + 64)), *((u32 *) (id_data + 68)), *((u16 *) (id_data + 72)), *((u16 *) (id_data + 74)), *((u16 *) (id_data + 76)), *((u16 *) (id_data + 78))
                );

        }

        // wait for response

        // print("nvme: Command received!\n");

        // print("nvme: Allocated - Submission queues: %u, Completion queues: %u\n",
        //         (acq_map[0].dw0 & 0xffff) + 1, (acq_map[0].dw1 >> 16) + 1);

        // print("nvme: Configured device SBDF %x Vendor:Device %04x:%04x\n",
        //       pci_device->address, pci_device->vendor_id, pci_device->device_id);

        print("nvme: All good!\n");
        return 0;
}


static int
nvme_pci_remove(struct pci_device *pci_device)
{
        struct nvme_pci_data *nvme_pci = pci_device->private_data;
        writed(nvme_pci->mmio + 0x14, 0); // disable pci
        free(nvme_pci);
        print("nvme: Controller at SBDF %x deinitialized\n", pci_device->address);
        return 0;
}


static struct pci_driver_ops nvme_pci_driver_ops = {
        .setup = nvme_pci_setup,
        .remove = nvme_pci_remove
};


static struct pci_driver nvme_pci_driver = {
        .ids = nvme_pci_ids,
        .ids_count = sizeof(nvme_pci_ids) / sizeof(struct pci_driver_ids),
        .name = "NVME",
        .ops = &nvme_pci_driver_ops
};



void
nvme_init(void)
{
        pci_driver_register(&nvme_pci_driver);
}

