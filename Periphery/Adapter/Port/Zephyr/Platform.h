#pragma once


// Zephyr's kernel, reboot, hardware-info and interrupt APIs. Each header has its own include guard and C linkage.
#include <zephyr/kernel.h>
#include <zephyr/irq.h>
#include <zephyr/sleep.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/sys/time_units.h>
#include <zephyr/drivers/hwinfo.h>


// The critical section of this port masks the interrupts of one core. Common code that orders accesses only against an interrupt
// relies on this, so the port is single-core. System.cpp refuses CONFIG_SMP.
#define VHAL_SINGLE_CORE
