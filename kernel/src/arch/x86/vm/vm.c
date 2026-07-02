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


#include <arch/x86/features.h>
#include <vm/vm.h>
#include "amd/amd.h"
#include "vm.h"


int
arch_vm_subsys_init(void)
{
        int err;

        if (cpu_svm_available || cpu_vmx_available) {
                err = x86_vcpu_vtype_register();
                if (err) {
                        return err;
                }
        }

        if (cpu_svm_available) {
                err = amd_svm_vaccelerator_register();
                if (err) {
                        return err;
                }

                err = amd_svm_vcpu_register();
                if (err) {
                        return err;
                }
        }

        return 0;
}

