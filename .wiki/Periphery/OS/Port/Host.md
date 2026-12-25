# OS layer on the C++ standard library

The host port runs VHAL's threads, mutexes, events, mailboxes and timers on `std::thread` and the standard synchronisation primitives. It is `Periphery/OS/Port/Host/Wrapper.h`, selected with `VHAL_RTOS_HOST`. It gives the same `RtosWrapper` surface as the other ports, so the generic OS classes build unchanged. It is for tests on a PC, where threads really run at the same time, and for running the thread sanitizer over code that uses the OS layer. It is not a target port: nothing here stops an interrupt.

## Enabling it

```cpp
#define VHAL_RTOS
#define VHAL_RTOS_HOST

// Optional primitives (enable as needed):
#define VHAL_RTOS_TIMER
#define VHAL_RTOS_CRITICAL_SECTION
#define VHAL_RTOS_EVENT
#define VHAL_RTOS_MAILBOX
#define VHAL_RTOS_MUTEX
```

The tick rate defaults to 1000 ticks per second. Define `VHAL_RTOS_HOST_TICK_HZ` before the include of the OS layer to set another rate. It must divide 1000, so that a tick is a whole number of milliseconds.

The port uses `std::thread`, so a program on GCC links with `-pthread`.

## Types

| VHAL type | Host type |
|-----------|-----------|
| `tStack` | `std::uint32_t`. Stacks are not used. |
| `tTaskContext` | `HostTaskContext`: a mutex, a condition variable and the thread's signal bits |
| `tTaskHandle` | `HostTaskContext *` |
| `tTime` | `std::uint32_t`, a tick count of `std::chrono::steady_clock` |
| `tEvent` / `tEventHandle` | `HostEvent` / `HostEvent *` |
| `tEventBits` | `std::uint32_t` |
| `tMutex` / `tMutexHandle` | `HostMutex` / `HostMutex *` |
| `tMailBoxContext` / `tMailBoxHandle` | `HostMailBox` / `HostMailBox *` |
| `tTaskEventMask` | `std::uint32_t` |

`TicksPerSecond` is `std::chrono::duration<tTime, std::ratio<1, VHAL_RTOS_HOST_TICK_HZ>>`. The tick count is 32 bits wide, so it wraps after about 49 days at 1000 ticks per second.

## Priorities

`ThreadPriority` keeps the values of the FreeRTOS port, from `clear` (0) to `realtime` (7). The host port ignores the priority of a thread.

## Timeouts

A timeout given in milliseconds is converted to ticks by the generic code, which truncates. A wait shorter than one tick is no wait at all: at 100 ticks per second, `Event::WaitFor(9ms)` returns at once and `WaitFor(15ms)` waits one tick, 10 ms.

| Tick count | Host timeout |
|------------|--------------|
| 0 | No wait: the call checks its condition once and returns. A zero sleep yields. |
| `UINT32_MAX` | Forever: the call blocks until it is satisfied. `waitForEver` is this value. |
| otherwise | The wait ends at the steady clock's time that is this many ticks away |

`waitForEver` is the largest tick count, and `notWait` is 0.

## Threads

- A thread is detached when it is created, and it starts its work after that. It ends when its `Execute()` returns: the OS layer has no way to end a thread from outside. A thread object must outlive its thread.
- A program with threads ends with `std::_Exit` after its report. A return from `main` would destroy the thread objects while the threads still use them.
- Nothing can signal a thread that VHAL did not create, such as `main`: a `WaitForSignal` there lasts until its time-out and returns 0.
- `Suspend` suspends only the calling thread. A `Resume` that comes before the `Suspend` releases it at once. FreeRTOS would lose that resume, because a resume of a task that is not suspended does nothing.
- `Rtos::Start` does nothing, and `IsSchedulerRun` returns true. `HandleSysTickInterrupt` does nothing: the host clock is the operating system's.

## Signals and events

- `IThread::Signal` sets bits on the thread. `WaitForSignal` waits until any bit is set, returns the bits that the mask selects, and consumes all of them, as the other ports do.
- An event signal wakes every waiter whose condition holds after the bits are set. The bits that a woken waiter waits for are cleared once every condition is checked, so a waiter that clears a bit does not keep another waiter from waking.
- A waiter returns the bits that were set when it woke. A timeout returns the bits that are set at that moment, and clears nothing. The generic `Event` masks the result, as described in [Event](../Event.md).

## Mutexes

- A mutex is not recursive, as on FreeRTOS. A second lock by its owner with no time-out can never end, so the port prints `VHAL host port: a second lock of a mutex by its owner, with no time-out: this is a deadlock` and aborts.
- A lock by the owner with a time-out waits until the time-out and returns false. No other thread can release the mutex while its owner waits.
- An unlock by a thread that does not own the mutex prints a message and aborts.
- A lock with no time-out on a mutex held by another thread waits for it. `Lock(notWait)` returns false at once.
- A mutex is not handed over, as on FreeRTOS: an unlock wakes one waiter, and the waiter takes the mutex only when it runs again, if no other thread took it first. The host's own scheduler decides how soon that is.
- `VHAL_RTOS_HOST_MUTEX_WAKE_US` (0 by default) models the time that a woken waiter takes to run on another core under FreeRTOS. Define it above 0 before the include of the OS layer, and a waiter that was woken spins for that many microseconds without the port's lock, then looks at the mutex again. A thread that locks in that time takes the mutex, and the waiter waits again. A lock that finds the mutex free takes it at once, and a time-out still ends the wait at its time. The model is spun, not slept, since a sleep of 50 microseconds lasts about 15 ms on Windows. At 0 the wait is the plain one, at no cost.

## Interrupts

The host port has no interrupts. `wInHandlerMode()` is false, except inside the test function `RunAsInterrupt(function)`, which sets a thread-local flag while it runs `function`. In that flag:

- A wait for events, a wait for thread signals, a sleep, a lock or an unlock of a mutex, and a suspend abort with a message, as they must not happen in an interrupt on a target.
- The thread signal, the event signal, the mailbox put and get, and the resume do not wait. A mailbox put that finds the box full, or a get that finds it empty, returns at once.

## What the host port does not show

- Priorities are ignored, so a rule about the priority of two threads cannot be tested on the host.
- `StackDepth` is not used: the array is made, but no thread runs on it. A stack that is too small does not show here.
- Threads really run at the same time, so the host tests find races that `native_sim` does not: the `RtosRunner` tests (`Common/Protocols/Network/TcpIp/.test/TestRtosRunner*.cpp`) run on this port with the thread sanitizer. The events, mutexes and threads of the port have their own tests in `Periphery/OS/.test/`.

## Critical sections

`CriticalSection` is one process-wide recursive mutex. It keeps other threads out of the section, and it does not use `System::CriticalSection`, so it does not depend on the System module of the host tests.

## Mailboxes

A `MailBox<T, N>` is a queue over VHAL's buffer, guarded by a mutex. `Put` and `Get` copy the item, so the caller's item is free after the call. A put waits for room, and a get waits for an item, up to the time-out.
