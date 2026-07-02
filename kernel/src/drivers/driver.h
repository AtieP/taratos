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


#include <lib/spinlock.h>
#include <lib/lists.h>
#include <drivers/bus.h>


struct driver {
        spinlock_t lock;
        const char *name;

        struct bus *bus;

        struct dlist_node bus_node;
        struct dlist_node devices;

        void *bus_data;
};


void driver_init(struct driver *driver);
void driver_name_set(struct driver *driver, const char *name);
void driver_bus_set(struct driver *driver, struct bus *bus);
void driver_insert(struct driver *driver);

