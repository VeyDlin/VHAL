# OS

RTOS abstraction layer for VHAL. Wraps FreeRTOS (or other RTOS backends) into C++ classes with type safety, chrono-based timing, and RAII resource management.

All OS primitives live in the `OS` namespace. Enable them in `VHALConfig.h`:

```cpp
#define VHAL_RTOS
#define VHAL_RTOS_FREERTOS

// Optional primitives (enable as needed):
#define VHAL_RTOS_TIMER
#define VHAL_RTOS_CRITICAL_SECTION
#define VHAL_RTOS_EVENT
#define VHAL_RTOS_MAILBOX
#define VHAL_RTOS_MUTEX
```

## Overview

| Class | Description |
|-------|-------------|
| `Rtos` | Scheduler control: create threads, start scheduler |
| `ThreadStatic<N>` / `Thread<N>` | Base classes for tasks with static or dynamic stack |
| `Mutex` | Mutual exclusion lock |
| `Event` | Event flag group for inter-thread signaling |
| `MailBox<T, N>` | Typed message queue between threads |
| `CriticalSection` | RAII critical section (disables interrupts) |
| `Timer<N>` / `TimerStatic<N>` | Software timer built on a thread with a compile-time stack size |

## FreeRTOS Priorities

The current FreeRTOS wrapper defines `ThreadPriority::clear = 0`, `idle = 1`,
`low = 2`, `belowNormal = 3`, `normal = 4`, `aboveNormal = 5`, `high = 6`, and
`realtime = configMAX_PRIORITIES - 1`. These are the wrapper's numeric values;
`idle` is not the FreeRTOS idle task's priority. Configure `configMAX_PRIORITIES`
so every priority used by your application is in range. Prefer the enum names
over hard-coded values.

## Zephyr

The Zephyr wrapper, `VHAL_RTOS_ZEPHYR`, gives the same surface on the Zephyr kernel: see [Port/Zephyr](Port/Zephyr.md) for its types, priorities, timeouts and interrupt rules.

The host wrapper, `VHAL_RTOS_HOST`, runs the same classes on `std::thread` and the C++ standard library. It is for tests on a PC, where threads run at the same time, and it is not a target port: see [Port/Host](Port/Host.md).

## What the RtosRunner needs

The [RtosRunner](../../Common/Protocols/Network/TcpIp/SocketPorts.md#runner-with-a-thread) includes `Thread.h`, `Rtos.h`, `Event.h`, `Mutex.h` and `CriticalSection.h` directly. It does not include `Adapter.h`, so the optional primitive macros are not needed for it. Its settings are the RTOS choice in `VHALConfig.h` and a port (FreeRTOS, Zephyr or host). The port must provide:

- thread creation with a static stack (`ThreadStatic`), so `configSUPPORT_STATIC_ALLOCATION` is 1 on FreeRTOS;
- events with a wait that takes its own time-out (`Event::WaitFor`) and a signal from an interrupt;
- a mutex that is not recursive and is taken with `waitForEver`;
- a critical section;
- `Rtos::Sleep` and `Rtos::WaitRoundedUp`.

The runner does not need the mail box or the software timer.
