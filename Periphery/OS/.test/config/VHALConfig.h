#pragma once


// The configuration of the host tests of the OS layer: the host port, with every optional primitive enabled. The tick rate is not set
// here, so a test program sets it with a definition of its own (VHAL_RTOS_HOST_TICK_HZ).
#define VHAL_RTOS
#define VHAL_RTOS_HOST

#define VHAL_RTOS_TIMER
#define VHAL_RTOS_CRITICAL_SECTION
#define VHAL_RTOS_EVENT
#define VHAL_RTOS_MAILBOX
#define VHAL_RTOS_MUTEX
