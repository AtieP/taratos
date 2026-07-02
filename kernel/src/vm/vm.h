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


#include <vm/vm_def.h>
#include <vm/vaccelerator.h>
#include <vm/vobject.h>


int vm_subsys_init(void);

struct vm *vm_create(void);
int vm_launch(struct vm *vm);
void vm_destroy(struct vm *vm);


/*
 * Arch-specific routines
 */
int arch_vm_subsys_init(void);

