# WaitFor and WaitForYield

Two polls of a condition until it holds or a millisecond limit passes. The code is in `Common/Utilities/Time/WaitFor.h`, as two free function templates over one shared poll.

They replace `WaitCondition::WaitFor`, which is removed. The removal is listed in the history note below.

## Use

```cpp
#include <Utilities/Time/WaitFor.h>

bool ready = WaitFor([this]() -> bool {
    return state == ResultStatus::ready;
}, 50);   // true when the state became ready within 50 ms; false on timeout

bool replied = WaitForYield([this]() -> bool {
    return done;
}, 2000); // the same, but other tasks run between the polls when an RTOS hook is set
```

## Signature

```cpp
template<typename Pred>
bool WaitFor(Pred&& pred, uint32 ms);

template<typename Pred>
bool WaitForYield(Pred&& pred, uint32 ms);
```

| Argument or result | Meaning |
|---|---|
| `pred` | a callable that returns `bool`; a lambda inlines, since it is a template argument |
| `ms` | the limit in milliseconds; `0` polls once |
| result | `true` when `pred` held; `false` when the limit passed while `pred` was still false |

## Which to use

| Function | Between two polls | Used by |
|---|---|---|
| `WaitFor` | polls back to back, never yields, never calls the RTOS hook | `I2CAdapter::Await`: a transfer ends within microseconds, so it must not wait in 1 ms steps |
| `WaitForYield` | calls `System::DelayMs(1)` when `System::rtosDelayMsHandle` is set; with no hook, polls back to back | `AtClient::AwaitDone` (the AT client's Await) and `Requests::WaitAwaited` (the VUB Requests await): a reply can take milliseconds |

## Behaviour

- `pred` runs first, at once. A condition that is already true costs one call.
- The clock is `System::GetMs()`, a 64-bit millisecond count. The limit is compared with unsigned subtraction in 64 bits, so there is no wrap at 2^32 ms.
- `WaitFor` never yields. `WaitForYield` yields through `System::DelayMs(1)` between two polls, and only when `System::rtosDelayMsHandle` is not empty. Without a hook, `WaitForYield` polls back to back, as `WaitFor` does.
- The result is `false` only when the last call of `pred` returned `false` and the limit has passed.
- Nothing is allocated, and no `std::function` is built by either wait.

## Precondition

The millisecond clock must move while the wait runs. Do not call `WaitFor` or `WaitForYield` inside a critical section or with the interrupts masked: the clock stops there, and the wait never times out. `System` does not expose whether a critical section is open, so neither wait can refuse that case; the rule is the caller's to keep.

## Yield granularity

`WaitForYield` with a hook gives the RTOS one millisecond between two polls, so it reacts no faster than one millisecond. `WaitFor` and `WaitForYield` without a hook poll at the speed of the loop, so a flag that a peripheral sets in microseconds is seen at once.

## History

- `WaitCondition` (`WaitCondition::WaitFor<NoYield|RtosYield>`, `Utilities/WaitCondition/WaitCondition.h`) is removed. It returned `ResultStatus`, counted its timeout in `TickHandler` periods read through the 32-bit `GetTick32()`, and chose the yield by a policy type. Its `NoYield` policy is `WaitFor`, and its `RtosYield` policy is `WaitForYield`. Both return `bool` and count milliseconds from the 64-bit `GetMs()`.
- `Trigger` and `EdgeTrigger` are removed; the latch `Trigger` had is `Latch`, see [Latch](../Latch/README.md).
