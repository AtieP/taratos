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


#include <drivers/bus.h>


/**
 * Initialize a bus.
 * @param bus the bus
 * @param name name of the bus
 * @param bus_ops the bus operations
 */
void
bus_init(struct bus *bus, const char *name, struct bus_ops *bus_ops)
{
        mutex_init(&bus->lock);
        bus->name = name;
        bus->bus_ops = bus_ops;
        dlist_init(&bus->devices);
        dlist_init(&bus->drivers);
}


/**
 * Match unbounded devices to their drivers. The {@link bus} must be locked.
 * @param bus the bus
 */
void
bus_device_drivers_match(struct bus *bus)
{
        struct device *device;
        struct driver *driver;

        for_each_bus_device(bus, device_) {
                device = dlist_entry(device_, struct device, bus_node);
                if (device->driver) {
                        continue;
                }
                for_each_bus_driver(bus, driver_) {
                        driver = dlist_entry(driver_, struct driver, bus_node);
                        if (bus->bus_ops->device_driver_match(device, driver)) {
                                device->driver = driver;
                                if (bus->bus_ops->device_setup(device) == 0) {
                                        device->flags |= DEVICE_FLAG_BOUND;
                                        dlist_add_tail(&driver->devices, &device->driver_node);
                                } else {
                                        device->driver = nullptr;
                                }
                        }
                }
        }        
}

