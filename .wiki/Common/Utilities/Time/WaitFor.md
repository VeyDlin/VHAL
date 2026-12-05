# WaitFor

Polls a condition until it holds or a millisecond limit passes. The code is in `Common/Utilities/Time/WaitFor.h`, as a free function template.

It replaces `WaitCondition::WaitFor`, which is removed. The removal is listed in the history note below.

## Use

```cpp
#include <Utilities/Time/WaitFor.h>

bool ready = WaitFor([this]() -> bool {
    return state == ResultStatus::ready;
}, 50);   // true when the state became ready within 50 ms; false on timeout
```

## Signature

```cpp
template<typename Pred>
bool WaitFor(Pred&& pred, uint32 ms);
```

| Argument or result | Meaning |
|---|---|
| `pred` | a callable that returns `bool`; a lambda inlines, since it is a template argument |
| `ms` | the limit in milliseconds; `0` polls once |
| result | `true` when `pred` held; `false` when the limit passed while `pred` was still false |

## Behaviour

- `pred` runs first, at once. A condition that is already true costs one call.
- The clock is `System::GetMs()`, a 64-bit millisecond count. The limit is compared with unsigned subtraction in 64 bits, so there is no wrap at 2^32 ms.
- When an RTOS delay hook is set (`System::rtosDelayMsHandle` is not empty), the wait yields between two polls with `System::DelayMs(1)`, which calls the hook. Without a hook it polls back to back with no delay, so a wait on bare metal does not step in 1 ms units.
- The result is `false` only when the last call of `pred` returned `false` and the limit has passed.
- Nothing is allocated, and no `std::function` is built by the wait.

## Precondition

The millisecond clock must move while the wait runs. Do not call `WaitFor` inside a critical section or with the interrupts masked: the clock stops there, and the wait never times out. `System` does not expose whether a critical section is open, so `WaitFor` cannot refuse that case; the rule is the caller's to keep.

## Yield granularity

With a hook, the yield is one millisecond, given to the RTOS. Without one, the poll rate is the speed of the loop, so a flag that a peripheral sets in microseconds is seen at once. A wait with a hook set can react no faster than one millisecond.

## History

- `WaitCondition` (`WaitCondition::WaitFor<NoYield|RtosYield>`, `Utilities/WaitCondition/WaitCondition.h`) is removed. It returned `ResultStatus`, counted its timeout in `TickHandler` periods read through the 32-bit `GetTick32()`, and chose the yield by a policy type. The replacement is `WaitFor`: it returns `bool`, counts milliseconds from the 64-bit `GetMs()`, and yields only when an RTOS hook is set.
- `Trigger` and `EdgeTrigger` are removed; the latch `Trigger` had is `Latch`, see [Latch](../Latch/README.md).
