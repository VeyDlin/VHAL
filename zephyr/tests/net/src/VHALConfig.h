#pragma once


// The Zephyr port with the OS layer on the Zephyr kernel. The runner needs the events, the mutexes and the timers of the OS layer.
#define VHAL_ZEPHYR
#define VHAL_SYSTEM_CONSOLE

#define VHAL_RTOS
#define VHAL_RTOS_ZEPHYR

#define VHAL_RTOS_TIMER
#define VHAL_RTOS_CRITICAL_SECTION
#define VHAL_RTOS_EVENT
#define VHAL_RTOS_MAILBOX
#define VHAL_RTOS_MUTEX
