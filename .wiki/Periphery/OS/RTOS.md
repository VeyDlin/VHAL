# RTOS

Static class that controls the FreeRTOS scheduler — creates threads, starts execution, and provides system-level sleep.

## Starting the Scheduler

The typical startup sequence:

```cpp
void Application::Init() {
    // Create all threads before starting
    RTOS::CreateThread(mainTask, ThreadPriority::normal, "main");
    RTOS::CreateThread(commTask, ThreadPriority::high, "comm");

    // Start the scheduler — this never returns
    RTOS::Start();
}
```

After `RTOS::Start()`, the scheduler takes control. Any code after it will never execute. All initialization that doesn't require the scheduler must happen before `Start()`.

## Creating Threads

```cpp
// Static stack (preferred):
RTOS::CreateThread(myTask, ThreadPriority::normal, "taskName");

// With default priority and no name:
RTOS::CreateThread(myTask);
```

Parameters:
- `thread` — reference to a `ThreadStatic<N>` or `Thread<N>` instance
- `prior` — thread priority (default: `ThreadPriority::normal`)
- `pName` — debug name visible in FreeRTOS-aware debuggers (default: `NULL`)

A `ThreadStatic<N>` needs `configSUPPORT_STATIC_ALLOCATION` set to 1 in `FreeRTOSConfig.h`. With 0, `CreateThread(thread)` for a `ThreadStatic` does not compile: the wrapper's static branch has a `static_assert` that names the setting. A `Thread<N>` needs `configSUPPORT_DYNAMIC_ALLOCATION` (the default) instead.

With `configSUPPORT_STATIC_ALLOCATION` set to 1, FreeRTOS takes the memory of the idle task from the application, and of the timer task when `configUSE_TIMERS` is 1. Define `vApplicationGetIdleTaskMemory()` and, with `configUSE_TIMERS` at 1, `vApplicationGetTimerTaskMemory()`, with the signatures in the kernel's `task.h` and `timers.h`, as the STM32G0 demo does in `Application/Application.cpp`. The link fails without them.

## Priority Levels

Priorities are numeric values. Higher number = higher priority = runs first when multiple threads are ready.

| Priority | Value | Use case |
|----------|-------|----------|
| `idle` | 1 | Background maintenance, logging |
| `low` | 2 | Non-time-critical processing |
| `belowNormal` | 3 | Low-priority I/O |
| `normal` | 4 | Default for most application tasks |
| `aboveNormal` | 5 | Time-sensitive communication |
| `high` | 6 | Fast-response tasks (motor control, safety) |
| `realtime` | configMAX_PRIORITIES - 1 | Hard-realtime (watchdog, emergency stop) |

Use `realtime` sparingly — a thread at this priority that doesn't yield will starve all other threads.

## System Sleep

```cpp
// Sleep from any context (scheduler must be running)
RTOS::Sleep(100ms);
```

This is a static method — you can call it from anywhere. Inside a thread, prefer the instance method `Sleep()` inherited from `IThread` (same effect, but clearer intent).

## Scheduler State

```cpp
if (RTOS::IsSchedulerRun()) {
    // Scheduler is active, safe to use RTOS primitives
} else {
    // Still in pre-scheduler init, use busy-wait only
}
```

Useful in code that runs both during init (before `Start()`) and at runtime.

## Interrupt Handlers

The FreeRTOS SVC and PendSV handlers are not written in C++. The kernel's `vPortSVCHandler` and `xPortPendSVHandler` must be the vector table entries themselves, so the port's `FreeRTOSConfig.h` maps them onto the startup vectors:

```cpp
#define vPortSVCHandler SVC_Handler
#define xPortPendSVHandler PendSV_Handler
```

Your BSP interrupt file only needs the SysTick handler. It is a normal C function, and it calls `RTOS::HandleSysTickInterrupt()` for FreeRTOS scheduling:

```cpp
extern "C" void SysTick_Handler() {
    System::TickHandler();              // VHAL system tick
    RTOS::HandleSysTickInterrupt();     // FreeRTOS tick
}
```

`SysTick_Handler` must call both — `System::TickHandler()` for VHAL's delay/tick infrastructure and `RTOS::HandleSysTickInterrupt()` for FreeRTOS scheduling.

History: `RTOS::HandleSvcInterrupt()` and `RTOS::HandlePendSvInterrupt()` were removed in issue #112. A C++ handler that calls the kernel's PendSV handler corrupts the task context at -O0 on Cortex-M4F, because the call with `bl` overwrites the saved EXC_RETURN in r14.

> **Note:** Set SysTick and PendSV to the lowest interrupt priority in your BSP init, otherwise FreeRTOS assertions may fire:
> ```cpp
> NVIC_SetPriority(PendSV_IRQn, 3);
> NVIC_SetPriority(SysTick_IRQn, 3);
> ```

## System::DelayMs Bridge

If code uses `System::DelayMs()` both before and after the scheduler starts, you need to bridge it to the RTOS:

```cpp
System::rtosDelayMsHandle = [](auto delay) {
    if (RTOS::IsSchedulerRun()) {
        RTOS::Sleep(std::chrono::milliseconds(delay));
        return true;   // handled by RTOS
    }
    return false;       // fallback to busy-wait
};
```

Without this, `System::DelayMs()` uses a busy-wait loop even when the scheduler is running, wasting CPU time.
