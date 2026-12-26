#pragma once


// The configuration of the threaded host test of the BLE loop check: the host port of the OS layer, with the event and mutex primitives
// that the round uses.
#define VHAL_RTOS
#define VHAL_RTOS_HOST

#define VHAL_RTOS_TIMER
#define VHAL_RTOS_CRITICAL_SECTION
#define VHAL_RTOS_EVENT
#define VHAL_RTOS_MAILBOX
#define VHAL_RTOS_MUTEX
