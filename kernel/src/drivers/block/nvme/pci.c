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


static int
nvme_pci_setup(struct pci_device *pci_device)
{
        /* Just to test the MSI API */

        struct nvme_pci_data *nvme_pci = malloc(sizeof(struct nvme_pci_data), OBJECT_ALLOC_ZERO);
        if (!nvme_pci) {
                return -ERROR_OUT_OF_MEMORY;
        }
        
        pci_device->private_data = nvme_pci;
        nvme_pci->pci_device = pci_device;

        nvme_pci_bars_read(nvme_pci);

        pci_memory_enable(pci_device);
        pci_bus_master_enable(pci_device);

        print("nvme: SBDF %x, %u MSIs, BAR %p\n",
                pci_device->address, pci_msi_vectors_capable(pci_device), nvme_pci->mmio);

        /* reset controller */
        writed(nvme_pci->mmio + 0x14, 0);
        extern void panic(const char *, ...);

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
        print("nvme: dstrd %u mpsmin %u mqes %u cqr %u\n", dstrd, mpsmin, mqes, cqr);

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

        // admin queue attributes
        writed(nvme_pci->mmio + 0x24, (acq_entries << 16) | (asq_entries));
        // admin submission/completion queue base address
        writeq(nvme_pci->mmio + 0x28, asq);
        writeq(nvme_pci->mmio + 0x30, acq);

        // enable
        writed(nvme_pci->mmio + 0x14, 1);

        // poll for ready
        while (!(readd(nvme_pci->mmio + 0x1c) & 1));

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

        volatile struct a_s_q_e *asq_map = phys_map(asq);
        volatile struct a_c_q_e *acq_map = phys_map(acq);

        u32 *a_tail = nvme_pci->mmio + 0x1000;
        u32 *a_head = nvme_pci->mmio + 0x1000 + (4 << dstrd);


        //unmask only msi 0
        print("nvme: Unmasking MSI\n");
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
        print("nvme: Sending command\n");
        writed(a_tail, 1);

        // wait for response
        while (acq_map[0].cmd_id != 0x69) {}

        print("nvme: Command received!\n");

        print("nvme: Allocated - Submission queues: %u, Completion queues: %u\n",
                (acq_map[0].dw0 & 0xffff) + 1, (acq_map[0].dw1 >> 16) + 1);

        print("nvme: Configured device SBDF %x Vendor:Device %04x:%04x\n",
              pci_device->address, pci_device->vendor_id, pci_device->device_id);
        return 0;
}


static int
nvme_pci_remove(struct pci_device *pci_device)
{
        struct nvme_pci_data *nvme_pci = pci_device->private_data;
        writed(nvme_pci->mmio + 0x14, 0); // disable pci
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

