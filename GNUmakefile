# Copyright (C) 2022-2026 Mintsuki and contributors.

# Permission to use, copy, modify, and/or distribute this software for any
# purpose with or without fee is hereby granted.

# THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH
# REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND
# FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT,
# INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM
# LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR
# OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
# PERFORMANCE OF THIS SOFTWARE.


# Nuke built-in rules.
.SUFFIXES:

# Default user QEMU flags. These are appended to the QEMU command calls.
# QEMUFLAGS := -m 2G -enable-kvm -M q35 -debugcon stdio
QEMUFLAGS :=	-m 4G,slots=1,maxmem=10G,slots=5 -M q35,hmat=on \
	-object memory-backend-ram,size=1G,id=m0	\
	-object memory-backend-ram,size=1G,id=m1	\
	-object memory-backend-ram,size=1G,id=m2	\
	-object memory-backend-ram,size=1G,id=m3	\
	-object memory-backend-ram,size=1G,id=m4	\
	-numa node,cpus=0-1,memdev=m0,nodeid=0		\
	-numa node,cpus=2-3,memdev=m1,nodeid=1		\
	-numa node,cpus=4-5,memdev=m2,nodeid=2		\
	-numa node,cpus=6-7,memdev=m3,nodeid=3		\
	-numa dist,src=0,dst=1,val=10			\
	-numa dist,src=0,dst=2,val=10			\
	-numa dist,src=0,dst=3,val=10			\
	-numa dist,src=1,dst=2,val=10			\
	-numa dist,src=1,dst=3,val=10			\
	-numa dist,src=2,dst=3,val=10			\
	-no-reboot -no-shutdown				\
	-smp cpus=6,sockets=4,cores=1,threads=2,maxcpus=8  \
	-debugcon stdio -trace '*pit*' \
	-device pxb-pcie,numa_node=1,bus=pcie.0,id=rc2,bus_nr=128	\
	-device pcie-root-port,bus=rc2,id=rp21,chassis=2,slot=1			\
	-device pcie-root-port,bus=rc2,id=rp22,chassis=2,slot=2			\
	-device virtio-net-pci,bus=rp21,id=sus  \
	-device pcie-root-port,bus=pcie.0,id=rp11,chassis=1,slot=1	\
	-device pcie-root-port,bus=pcie.0,id=rp12,chassis=1,slot=2	\
	-device pcie-root-port,bus=pcie.0,id=rp13,chassis=1,slot=3	\
	-device pcie-root-port,bus=pcie.0,id=rp15,chassis=1,slot=5	\
	-device pcie-root-port,bus=pcie.0,id=rp16,chassis=1,slot=6	\
	-device nvme,bus=rp11,serial=nvme11,msix-exclusive-bar=on,id=nvmerp11			\
	-device x3130-upstream,id=rp12-upstream,bus=rp12	\
	-device xio3130-downstream,id=rp12-downstream1,bus=rp12-upstream \
	-device ahci,bus=rp12-downstream1,id=ahci121 \
	-device pcie-pci-bridge,bus=rp13,id=pcie-pci-bridge-1	\
	-device intel-hda,bus=pcie-pci-bridge-1,id=hda1	\
	-device nvme,serial=no,bus=rp22,msix-exclusive-bar=on,id=nvmerp22	\
	-device pcie-root-port,bus=pcie.0,id=rp14,chassis=1,slot=4 \
	-device edu,id=edu,bus=rp14,id=edu \
	-device amd-iommu,dma-remap=on,dma-translation=on,device-iotlb=on \
	-trace '*iommu*' -trace '*ost*' -enable-kvm -cpu host,xsave=on


override IMAGE_NAME := taratos

# Toolchain for building the 'limine' executable for the host.
HOST_CC := cc
HOST_CFLAGS := -g -O2 -pipe
HOST_CPPFLAGS :=
HOST_LDFLAGS :=
HOST_LIBS :=

.PHONY: all
all: $(IMAGE_NAME).iso

.PHONY: all-hdd
all-hdd: $(IMAGE_NAME).hdd

.PHONY: run
run: $(IMAGE_NAME).iso
	qemu-system-x86_64 \
		-cdrom $(IMAGE_NAME).iso \
		-boot d \
		$(QEMUFLAGS)
# 		-M q35 \
# 		-cdrom /home/atie/Core-15.0.iso
# 		$(QEMFLAGS)


.PHONY: run-uefi
run-uefi: edk2-ovmf $(IMAGE_NAME).iso
	qemu-system-x86_64 \
		-M q35 \
		-drive if=pflash,unit=0,format=raw,file=edk2-ovmf/ovmf-code-x86_64.fd,readonly=on \
		-cdrom $(IMAGE_NAME).iso \
		-boot d \
		$(QEMUFLAGS)

.PHONY: run-hdd
run-hdd: $(IMAGE_NAME).hdd
	qemu-system-x86_64 \
		-M q35 \
		-hda $(IMAGE_NAME).hdd \
		$(QEMUFLAGS)

.PHONY: run-hdd-uefi
run-hdd-uefi: edk2-ovmf $(IMAGE_NAME).hdd
	qemu-system-x86_64 \
		-M q35 \
		-drive if=pflash,unit=0,format=raw,file=edk2-ovmf/ovmf-code-x86_64.fd,readonly=on \
		-hda $(IMAGE_NAME).hdd \
		$(QEMUFLAGS)

edk2-ovmf:
	curl -L https://github.com/osdev0/edk2-ovmf-nightly/releases/latest/download/edk2-ovmf.tar.gz | gunzip | tar -xf -

limine/limine:
	rm -rf limine
	git clone https://codeberg.org/Limine/Limine.git limine --branch=v10.x-binary --depth=1
	$(MAKE) -C limine \
		CC="$(HOST_CC)" \
		CFLAGS="$(HOST_CFLAGS)" \
		CPPFLAGS="$(HOST_CPPFLAGS)" \
		LDFLAGS="$(HOST_LDFLAGS)" \
		LIBS="$(HOST_LIBS)"

kernel/.deps-obtained:
	./kernel/get-deps

.PHONY: kernel
kernel: kernel/.deps-obtained
	$(MAKE) -C kernel

$(IMAGE_NAME).iso: limine/limine kernel
	rm -rf iso_root
	mkdir -p iso_root/boot
	cp -v kernel/bin/kernel iso_root/boot/
	mkdir -p iso_root/boot/limine
	cp -v limine.conf limine/limine-bios.sys limine/limine-bios-cd.bin limine/limine-uefi-cd.bin iso_root/boot/limine/
	mkdir -p iso_root/EFI/BOOT
	cp -v limine/BOOTX64.EFI iso_root/EFI/BOOT/
	cp -v limine/BOOTIA32.EFI iso_root/EFI/BOOT/
	xorriso -as mkisofs -R -r -J -b boot/limine/limine-bios-cd.bin \
		-no-emul-boot -boot-load-size 4 -boot-info-table -hfsplus \
		-apm-block-size 2048 --efi-boot boot/limine/limine-uefi-cd.bin \
		-efi-boot-part --efi-boot-image --protective-msdos-label \
		iso_root -o $(IMAGE_NAME).iso
	./limine/limine bios-install $(IMAGE_NAME).iso
	rm -rf iso_root

$(IMAGE_NAME).hdd: limine/limine kernel
	rm -f $(IMAGE_NAME).hdd
	dd if=/dev/zero bs=1M count=0 seek=64 of=$(IMAGE_NAME).hdd
	PATH=$$PATH:/usr/sbin:/sbin sgdisk $(IMAGE_NAME).hdd -n 1:2048 -t 1:ef00 -m 1
	./limine/limine bios-install $(IMAGE_NAME).hdd
	mformat -i $(IMAGE_NAME).hdd@@1M
	mmd -i $(IMAGE_NAME).hdd@@1M ::/EFI ::/EFI/BOOT ::/boot ::/boot/limine
	mcopy -i $(IMAGE_NAME).hdd@@1M kernel/bin/kernel ::/boot
	mcopy -i $(IMAGE_NAME).hdd@@1M limine.conf limine/limine-bios.sys ::/boot/limine
	mcopy -i $(IMAGE_NAME).hdd@@1M limine/BOOTX64.EFI ::/EFI/BOOT
	mcopy -i $(IMAGE_NAME).hdd@@1M limine/BOOTIA32.EFI ::/EFI/BOOT

.PHONY: clean
clean:
	$(MAKE) -C kernel clean
	rm -rf iso_root $(IMAGE_NAME).iso $(IMAGE_NAME).hdd

.PHONY: distclean
distclean: clean
	$(MAKE) -C kernel distclean
	rm -rf limine edk2-ovmf
