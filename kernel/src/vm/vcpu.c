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


#include <lib/print.h>
#include <vm/vm.h>
#include <vm/vcpu.h>
#include <vm/vobject.h>

#include <cpu.h>


static bool
vcpu_property_affinity_valid_string(const char *string)
{
        char ch;
        /* Each nibble corresponds to 4 CPUs */
        size_t i = 0, max_size = CONFIG_CPUS_MAX / 4;

        if (!strcmp(string, "any")) {
                return true;
        }

        while ((ch = *string++)) {
                if (!ch) {
                        return i != 0;
                } else if (i >= max_size) {
                        return false;
                } else if (!(('0' <= ch && ch <= '9')
                          || ('a' <= ch && ch <= 'a')
                          || ('A' <= ch && ch <= 'F')
                )) {
                        return false;
                }
                i++;
        }

        return true;
}


static int
vcpu_property_affinity_set(struct vobject *vobject, const char *string)
{
        struct vcpu *vcpu = (struct vcpu *) vobject;
        char ch;
        size_t i = 0;
        int j;

        vcpu->vcpu_task_create.cpu_affinity = &vcpu->vcpu_task_create_cpu_affinity;
        CPUSET_STATIC_STRUCT_MEMBER_INIT(&vcpu->vcpu_task_create_cpu_affinity, cpu_affinity);

        if (!strcmp(string, "any")) {
                cpuset_fill(&vcpu->vcpu_task_create_cpu_affinity.cpu_affinity);
                return 0;
        }

        cpuset_zero(&vcpu->vcpu_task_create_cpu_affinity.cpu_affinity);

        while ((ch = *string++)) {
                if ('0' <= ch && ch <= '9') {
                        ch -= '0';
                } else if ('a' <= ch && ch <= 'f') {
                        ch -= 'a';
                        ch += 0x0a;
                } else if ('A' <= ch && ch <= 'F') {
                        ch -= 'A';
                        ch += 0x0a;
                } else {
                        return -ERROR_INVALID_VALUE;
                }

                for (j = 0; j < 4; j++) {
                        if (ch & (1 << j)) {
                                cpuset_set(&vcpu->vcpu_task_create_cpu_affinity.cpu_affinity, i);
                        }
                        i++;
                }
        }

        return 0;
}


static bool
vcpu_property_sched_valid_string(const char *string)
{
        const char *valid_scheds[] = { "fair", "rms", "posix-rt" };
        size_t i;
        
        for (i = 0; i < array_size(valid_scheds); i++) {
                if (!strcmp(string, valid_scheds[i])) {
                        return true;
                }
        }

        return false;
}


static int
vcpu_property_sched_set(struct vobject *vobject, const char *string)
{
        struct vcpu *vcpu = (struct vcpu *) vobject;

        vcpu->vcpu_task_create.sched = &vcpu->vcpu_task_create_sched;

        if (!strcmp(string, "fair")) {
                vcpu->vcpu_task_create.sched->sched_type = SCHED_FAIR;
        } else if (!strcmp(string, "rms")) {
                vcpu->vcpu_task_create.sched->sched_type = SCHED_RMS;
        } else if (!strcmp(string, "posix-rt")) {
                vcpu->vcpu_task_create.sched->sched_type = SCHED_POSIX_RT;
        } else {
                return -ERROR_INVALID_VALUE;
        }

        return 0;
}


static bool
vcpu_property_sched_rms_period_valid_uinteger(u64 uinteger)
{
        return uinteger < RMS_NR_PRIOS;
}


static int
vcpu_property_sched_rms_period_set(struct vobject *vobject, u64 uinteger)
{
        struct vcpu *vcpu = (struct vcpu *) vobject;
        vcpu->vcpu_task_create_sched.rms.period = (char) uinteger;
        return 0;
}


static int
vcpu_property_sched_rms_exec_set(struct vobject *vobject, u64 uinteger)
{
        struct vcpu *vcpu = (struct vcpu *) vobject;
        vcpu->vcpu_task_create_sched.rms.exec = (unsigned int) uinteger;
        return 0;
}


static bool
vcpu_property_sched_posix_rt_type_valid_string(const char *string)
{
        if (!strcmp(string, "rr")) {
                return true;
        } else if (!strcmp(string, "fifo")) {
                return true;
        }
        return false;
}


static int
vcpu_property_sched_posix_rt_type_set(struct vobject *vobject, const char *string)
{
        struct vcpu *vcpu = (struct vcpu *) vobject;

        if (!strcmp(string, "rr")) {
                vcpu->vcpu_task_create_sched.posix_rt.type = POSIX_RT_RR;
        } else if (!strcmp(string, "fifo")) {
                vcpu->vcpu_task_create_sched.posix_rt.type = POSIX_RT_FIFO;
        } else {
                return -ERROR_INVALID_VALUE;
        }

        return 0;
}


static bool
vcpu_property_sched_posix_rt_priority_valid_uinteger(u64 uinteger)
{
        return uinteger < POSIX_RT_NR_PRIOS;
}


static int
vcpu_property_sched_posix_rt_priority_set(struct vobject *vobject, u64 uinteger)
{
        struct vcpu *vcpu = (struct vcpu *) vobject;
        vcpu->vcpu_task_create_sched.posix_rt.priority = (unsigned int) uinteger;
        return 0;
}


static void
vcpu_task(void *ptr)
{
        struct vcpu *vcpu = ptr;

        semaphore_down(&vcpu->launch_sem, false);
        wait_queue_wait(&current_task()->task_wait_queue, false);
}


static int
vcpu_object_init(struct vobject *vobject)
{
        struct vcpu *vcpu = (struct vcpu *) vobject;

        spinlock_init(&vcpu->lock);
        semaphore_init(&vcpu->launch_sem, 0);

        vcpu->vcpu_task_create.acquire = true;
        /* TODO: make a better name for the task. */
        vcpu->task = task_create_vcpu("VCPU", vcpu_task, vcpu, &vcpu->vcpu_task_create);
        if (IS_ERR_PTR(vcpu->task)) {
                return PTR_ERR(vcpu->task);
        }

        return 0;
}


static struct vtype vcpu_type = {
        .name = "vcpu",
        .vobject_size = sizeof(struct vcpu),
        .vobject_init = vcpu_object_init,
        .abstract = true,
        .properties_nr = 6,
        .properties = {
                {
                        .name = "cpu-affinity",
                        .type = VPROPERTY_STRING,
                        .flags = VPROPERTY_DEFAULT,
                        .default_string = "any",
                        .valid_string = vcpu_property_affinity_valid_string,
                        .process_string = vcpu_property_affinity_set
                },
                {
                        .name = "sched",
                        .type = VPROPERTY_STRING,
                        .flags = VPROPERTY_DEFAULT,
                        .default_string = "fair",
                        .valid_string = vcpu_property_sched_valid_string,
                        .process_string = vcpu_property_sched_set
                },
                {
                        .name = "sched-rms-period",
                        .type = VPROPERTY_UINT,
                        .flags = VPROPERTY_DEPENDS | VPROPERTY_REQUIRED,
                        .depends = "sched",
                        .depends_value_check = true,
                        .depends_value_string = "rms",
                        .valid_uinteger = vcpu_property_sched_rms_period_valid_uinteger,
                        .process_uinteger = vcpu_property_sched_rms_period_set
                },
                {
                        .name = "sched-rms-exec",
                        .type = VPROPERTY_UINT,
                        .flags = VPROPERTY_DEPENDS | VPROPERTY_REQUIRED,
                        .depends = "sched",
                        .depends_value_check = true,
                        .depends_value_string = "rms",
                        .process_uinteger = vcpu_property_sched_rms_exec_set
                },
                {
                        .name = "sched-posix-rt-type",
                        .type = VPROPERTY_STRING,
                        .flags = VPROPERTY_DEPENDS | VPROPERTY_REQUIRED,
                        .depends = "sched",
                        .depends_value_check = true,
                        .depends_value_string = "posix-rt",
                        .valid_string = vcpu_property_sched_posix_rt_type_valid_string,
                        .process_string = vcpu_property_sched_posix_rt_type_set
                },
                {
                        .name = "sched-posix-rt-priority",
                        .type = VPROPERTY_UINT,
                        .flags = VPROPERTY_DEPENDS | VPROPERTY_REQUIRED,
                        .depends = "sched",
                        .depends_value_check = true,
                        .depends_value_string = "posix-rt",
                        .valid_uinteger = vcpu_property_sched_posix_rt_priority_valid_uinteger,
                        .process_uinteger = vcpu_property_sched_posix_rt_priority_set
                }
        }
};


int
vm_vcpu_vtype_register(void)
{
        return vtype_register(&vcpu_type);
}
