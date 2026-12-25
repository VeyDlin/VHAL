#pragma once


// The configuration of the threaded host tests of the runner: the host port of the OS layer, with the primitives that RtosRunner and its
// tests use. The tick rate is set by the CMake file of the folder, where the tick test has its own definition.
#define VHAL_RTOS
#define VHAL_RTOS_HOST

#define VHAL_RTOS_TIMER
#define VHAL_RTOS_CRITICAL_SECTION
#define VHAL_RTOS_EVENT
#define VHAL_RTOS_MAILBOX
#define VHAL_RTOS_MUTEX
