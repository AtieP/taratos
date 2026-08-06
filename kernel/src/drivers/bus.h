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


#include <lib/lists.h>
#include <lib/mutex.h>


struct device;
struct driver;
struct bus_ops {
        /**
         * Determine whether the device is compatible with the driver.
         */
        bool (*device_driver_match)(struct device *, struct driver *);

        /**
         * After the device is bound to a driver, initialize the device.
         * @return 0 on success, error code on failure
         */
        int (*device_setup)(struct device *);

        int (*device_remove)(struct device *);
};


#include <drivers/device.h>
#include <drivers/driver.h>


struct bus {
        /**
         * Mutex protecting the state of the bus, and its device hierarchy.
         * The mutex should be held in the following situations:
         * - when it is necessary to traverse the device hierarchy
         * - when setting up and removing devices
         * - when inserting and removing drivers
         */
        struct mutex lock;

        const char *name;
        struct bus_ops *bus_ops;

        struct dlist_node devices;
        struct dlist_node drivers;
};


void bus_init(struct bus *bus, const char *name, struct bus_ops *bus_ops);
void bus_device_drivers_match(struct bus *bus);


static inline void
bus_lock(struct bus *bus)
{
        mutex_lock(&bus->lock, false);
}


static inline void
bus_unlock(struct bus *bus)
{
        mutex_unlock(&bus->lock);
}


#define for_each_bus_device(bus, device) for_each_dlist_entry(&(bus)->devices, device)
#define for_each_bus_driver(bus, driver) for_each_dlist_entry(&(bus)->drivers, driver)

