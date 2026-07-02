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


#include <drivers/device.h>
#include <drivers/driver.h>
#include <lib/string.h>


void
driver_init(struct driver *driver)
{
        memset(driver, 0, sizeof(*driver));
        spinlock_init(&driver->lock);
        dlist_init(&driver->devices);
}


void
driver_name_set(struct driver *driver, const char *name)
{
        driver->name = name;
}


void
driver_bus_set(struct driver *driver, struct bus *bus)
{
        driver->bus = bus;
}


void
driver_insert(struct driver *driver)
{
        bus_lock(driver->bus);
        dlist_add_tail(&driver->bus->drivers, &driver->bus_node);
        bus_unlock(driver->bus);
}

