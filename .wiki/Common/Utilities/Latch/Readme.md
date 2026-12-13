# Latch

A one-bit latch for an event that an interrupt raises and a task takes. The code is in `Common/Utilities/Latch/Latch.h`, in the class `BasicLatch<lockFree>`, with the alias `Latch`.

It replaces `Trigger` (`Utilities/Trigger/Trigger.h`), which is removed. `EdgeTrigger` is removed with it: a rising-edge detector is a level sampled in a task, or a `Set()` from the edge interrupt itself.

## Use

```cpp
#include <Utilities/Latch/Latch.h>

Latch dataReady;

// In the interrupt:
void OnDataIrq() {
    dataReady.Set();
}

// In a task:
void Worker() {
    if (dataReady.Take()) {
        // one or more sets since the last take: one event
    }
}
```

## Interface

| Member | Meaning |
|---|---|
| `Latch()` | the latch is clear |
| `Latch(const Latch&)`, `operator=` | deleted: the latch has one owner |
| `void Set()` | sets the latch; safe in an interrupt, see the storage section |
| `[[nodiscard]] bool Take()` | returns `true` when the latch was set, and clears it, in one step |

`Take()` is one step: a `Set()` that arrives during the take stays for the next `Take()`. Two sets before a take make one event, since the latch holds a bit and not a count.

## Storage

`BasicLatch<true>` uses a `std::atomic<bool>`: `Set()` is a store and `Take()` is an exchange, with no critical section.

`BasicLatch<false>` uses a `volatile bool` under `System::CriticalSection`. Each `Set()` and each `Take()` enters one section.

`Latch` is `BasicLatch<std::atomic<bool>::is_always_lock_free>`. Where bool atomics are always lock-free, it is the first form. On Cortex-M0+, which has no exclusive load and store, it is the second.

The second form is safe in an interrupt only where the port's critical section is. On ESP32 the section is task-level, so call `Set()` from a task there.

## History

- `Trigger` and `EdgeTrigger` are removed (issue #12), and `Latch` replaces `Trigger`. Nothing in VHAL used them.
