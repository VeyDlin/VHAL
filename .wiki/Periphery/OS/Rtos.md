# RTOS

Static class `OS::Rtos` that controls the FreeRTOS scheduler — creates threads, starts execution, and provides system-level sleep. The examples use `Rtos::` with `using namespace OS;`.

## Starting the Scheduler

The typical startup sequence:

```cpp
void Application::Init() {
    // Create all threads before starting
    Rtos::CreateThread(mainTask, ThreadPriority::normal, "main");
    Rtos::CreateThread(commTask, ThreadPriority::high, "comm");

    // Start the scheduler — this never returns
    Rtos::Start();
}
```

After `Rtos::Start()`, the scheduler takes control. Any code after it will never execute. All initialization that doesn't require the scheduler must happen before `Start()`.

## Creating Threads

```cpp
// Static stack (preferred):
Rtos::CreateThread(myTask, ThreadPriority::normal, "taskName");

// With default priority and no name:
Rtos::CreateThread(myTask);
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
Rtos::Sleep(100ms);
```

This is a static method — you can call it from anywhere. Inside a thread, prefer the instance method `Sleep()` inherited from `IThread` (same effect, but clearer intent).

## Rounding a Wait

`Event`, `Mutex` and `Rtos::Sleep` cut a time to whole ticks. A wait of 2 ms at 100 ticks per second is then no wait at all, so a loop that waits for a short time spins. `Rtos::WaitRoundedUp(time)` gives the time to pass to such a wait instead. The wait is never shorter than the time asked, and never shorter than one tick. The rounding is up to whole ticks and then one tick more:

| Time asked | 100 ticks per second | 1000 ticks per second |
|------------|----------------------|-----------------------|
| 2 ms | 20 ms | 3 ms |
| 100 ms | 110 ms | 101 ms |

A time too long for the tick counter gives `waitForEver`. `RtosRunner` rounds every wait and sleep with it.

```cpp
// Waits for an event for at least 2 ms, however fast the ticks are.
bool ready = event.WaitFor(Rtos::WaitRoundedUp(2ms)) != 0U;
```

## Scheduler State

```cpp
if (Rtos::IsSchedulerRun()) {
    // Scheduler is active, safe to use Rtos primitives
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

Your BSP interrupt file only needs the SysTick handler. It is a normal C function, and it calls `Rtos::HandleSysTickInterrupt()` for FreeRTOS scheduling:

```cpp
extern "C" void SysTick_Handler() {
    System::TickHandler();              // VHAL system tick
    Rtos::HandleSysTickInterrupt();     // FreeRTOS tick
}
```

`SysTick_Handler` must call both — `System::TickHandler()` for VHAL's delay/tick infrastructure and `Rtos::HandleSysTickInterrupt()` for FreeRTOS scheduling.

There are no C++ wrappers `Rtos::HandleSvcInterrupt()` or `Rtos::HandlePendSvInterrupt()`. A C++ handler that calls the kernel's PendSV handler corrupts the task context at -O0 on Cortex-M4F, because the call with `bl` overwrites the saved EXC_RETURN in r14.

> **Note:** Set SysTick and PendSV to the lowest interrupt priority in your BSP init, otherwise FreeRTOS assertions may fire. The lowest level depends on the chip's priority bits: 3 on a Cortex-M0+ (2 bits), 15 on an STM32F4 or G4 (4 bits), 7 on an nRF52840 (3 bits):
> ```cpp
> static constexpr uint32 LowestPriority = (1U << __NVIC_PRIO_BITS) - 1U;
> NVIC_SetPriority(PendSV_IRQn, LowestPriority);
> NVIC_SetPriority(SysTick_IRQn, LowestPriority);
> ```

## System::DelayMs Bridge

If code uses `System::DelayMs()` both before and after the scheduler starts, you need to bridge it to the RTOS:

```cpp
System::rtosDelayMsHandle = [](auto delay) {
    if (Rtos::IsSchedulerRun()) {
        Rtos::Sleep(std::chrono::milliseconds(delay));
        return true;   // handled by Rtos
    }
    return false;       // fallback to busy-wait
};
```

Without this, `System::DelayMs()` uses a busy-wait loop even when the scheduler is running, wasting CPU time.
