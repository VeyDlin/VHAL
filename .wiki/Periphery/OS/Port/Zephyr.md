# OS layer on Zephyr

The Zephyr wrapper runs VHAL's threads, mutexes, events, mailboxes and timers on the Zephyr kernel. It is `Periphery/OS/Port/Zephyr/Wrapper.h`, selected with `VHAL_RTOS_ZEPHYR`. It gives the same `RtosWrapper` surface as the FreeRTOS wrapper, so the generic OS classes build unchanged.

## Enabling it

```cpp
#define VHAL_RTOS
#define VHAL_RTOS_ZEPHYR

// Optional primitives (enable as needed):
#define VHAL_RTOS_TIMER
#define VHAL_RTOS_CRITICAL_SECTION
#define VHAL_RTOS_EVENT
#define VHAL_RTOS_MAILBOX
#define VHAL_RTOS_MUTEX
```

The application's `prj.conf` sets `CONFIG_VHAL_RTOS=y`, which needs `CONFIG_MULTITHREADING` and selects `CONFIG_EVENTS`, because the signal and event waits use Zephyr's event objects. Dynamic threads also need `CONFIG_DYNAMIC_THREAD=y`.

## Types

| VHAL type | Zephyr type |
|-----------|-------------|
| `tStack` | `std::uint32_t` |
| `tTaskContext` | `ZephyrThreadContext`: the `k_thread` and the thread's `k_event` for signals |
| `tTaskHandle` | `ZephyrThreadContext *` |
| `tTime` | `k_ticks_t` |
| `tEvent` / `tEventHandle` | `struct k_event` / `struct k_event *` |
| `tEventBits` | `std::uint32_t` |
| `tMutex` / `tMutexHandle` | `struct k_mutex` / `struct k_mutex *` |
| `tMailBoxContext` / `tMailBoxHandle` | `struct k_msgq` / `struct k_msgq *` |
| `tTaskEventMask` | `std::uint32_t` |

`TicksPerSecond` is `std::chrono::duration<tTime, std::ratio<1, CONFIG_SYS_CLOCK_TICKS_PER_SEC>>`. The port needs at least 1000 ticks per second, so one millisecond is at least one tick.

## Priorities

`ThreadPriority` keeps VHAL's values, and a higher value runs first. Zephyr's preemptible priorities run the other way, where a lower number runs first, so the wrapper maps a level to `CONFIG_NUM_PREEMPT_PRIORITIES - 1 - level`. The port needs at least eight preemptible priorities.

| `ThreadPriority` | Value | Zephyr priority (`CONFIG_NUM_PREEMPT_PRIORITIES` = 15) |
|------------------|-------|--------------------------------------------------------|
| `clear` | 0 | 14 |
| `idle` | 1 | 13 |
| `low` | 2 | 12 |
| `belowNormal` | 3 | 11 |
| `normal` | 4 | 10 |
| `aboveNormal` | 5 | 9 |
| `high` | 6 | 8 |
| `realtime` | 7 | 7 |

`idle` is the value 1, not the idle thread's priority. Zephyr's cooperative priorities are not used.

## Timeouts

A timeout given in milliseconds is converted to ticks by the generic code, which truncates. On a 32768-tick clock (the nRF52840) one millisecond is 32 ticks, which is 976 µs, and 20 ms is 655 ticks. A wait may end up to one tick early by that conversion.

| Tick count | Zephyr timeout |
|------------|----------------|
| 0 or less | `K_NO_WAIT`: the call returns at once. A zero sleep yields. |
| at least the ticks of `waitForEver` | `K_FOREVER`: the call blocks until it is satisfied |
| otherwise | `K_TICKS(ticks)` |

`waitForEver` is 2^31 - 1 milliseconds, and `notWait` is 0.

## Interrupts

- An interrupt cannot wait. Every wait made in an interrupt becomes `K_NO_WAIT`.
- `Mutex::Lock` returns false in an interrupt. Zephyr forbids mutex operations there, so a mutex that is locked from an interrupt needs a different primitive. `Mutex::UnLock` does nothing in an interrupt.
- `MailBox::Put` and `MailBox::Get` do not block in an interrupt. A `Put` with a timeout returns at once.
- `IThread::Signal` and `Event::Signal` are safe in an interrupt, and they wake the waiting thread.
- `Rtos::Sleep` and `IThread::SleepUntil` return at once in an interrupt, because Zephyr's sleep asserts there.

## Signals on threads VHAL did not create

`IThread::WaitForSignal` reads the calling thread's custom data, which VHAL sets when it starts a thread. A thread that VHAL did not create, such as `main` or a test thread, has no context, so the wait returns 0 at once without touching the kernel. `IThread::Signal` on a thread object that has not been created does nothing.

## Signal and event bits

- A successful `WaitForSignal` or `Event::Wait` returns the bits that matched, masked by the caller's mask, and clears every bit it matched. This matches FreeRTOS, where a notification is consumed on receipt.
- On timeout the call returns 0 and keeps the bits. A later wait still sees them.

## Threads

- A `ThreadStatic<N>` stack is an array of `tStack` with Zephyr's stack alignment. The usable size is the array less the bytes Zephyr reserves, which include the stack guard when `CONFIG_HW_STACK_PROTECTION=y`.
- `Thread<N>` (dynamic) allocates its stack with `k_thread_stack_alloc` and needs `CONFIG_DYNAMIC_THREAD=y`. Without it, creating a dynamic thread is a compile error.
- Each thread's custom data is its context, set when the thread starts. A thread is started with `K_NO_WAIT`, so it runs as soon as the scheduler allows.
- `Resume` and `Suspend` use `k_thread_resume` and `k_thread_suspend`. Calling `Suspend` on a thread that has not been created returns false.
- The Zephyr kernel starts its scheduler before `main`, so `RtosWrapper::Start` does nothing and `IsSchedulerRun` returns true.
- `HandleSysTickInterrupt` does nothing: Zephyr owns the system tick.

## Mutexes

Zephyr mutexes have priority inheritance. A mutex is not locked or unlocked in an interrupt (see the Interrupts section). `Mutex::Lock` returns true only when the lock is taken.

## Mailboxes

A `MailBox<T, N>` is a `k_msgq` over VHAL's buffer. `Put` copies the item into the queue, so the caller's item is free after the call.
