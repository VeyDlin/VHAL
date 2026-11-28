# TimeProportional

A time-proportional output for a relay or a solid-state switch: a window of `Ticks` ticks, on for `round(duty * Ticks)` of them, as one contiguous run from the start of the window. It drives a heater whose average power follows the duty.

```cpp
#include <Utilities/Math/Signal/TimeProportional.h>
```

```cpp
#include <Utilities/Math/Signal/TimeProportional.h>

bool Heater(float duty) {
	TimeProportional<float, 100> heater;
	return heater.Tick(duty);   // called once per tick; duty in [0, 1]
}
```

| Member | Description |
|---|---|
| `bool Tick(T duty)` | The output of the next tick. The duty is latched at each window start. |

## Window

At the start of each window the duty is clamped to [0, 1] and latched as `onTicks = round(duty * Ticks)` (ties rounded up). In the window the output is on for the first `onTicks` ticks and off for the rest. A duty change takes effect at the next window start, so its delay is at most `Ticks` ticks. The counts are `uint32`. For an IQ duty the rounding is in integers, `(raw * Ticks + 2^(Q-1)) >> Q`, so an IQ window of any length does not saturate. The rounding is `FilterArithmetic::RoundShift`, the helper shared with the filters.

The window core is `SignalDetail::DutyWindow<T, Ticks, Unit>`, shared with [BurstFiring](BurstFiring.md), which uses a unit of two ticks.

## Accuracy

`TestTimeProportional` checks, for duties 0, 0.25, 0.5, 0.333 and 1 with 100 ticks: the on-count of each of three windows is exactly 0, 25, 50, 33 and 100; the on-ticks form one run from the window start; and a duty change in the middle of a window takes effect at the next window start. For IQ<16> the on-count equals `round(duty * 100)` in double for every duty on the grid.

## Size

`TimeProportional<float, 100>`: 104 bytes of text and 8 bytes of RAM on Cortex-M4, 2960 bytes on M0+. `TimeProportional<IQ<24>, 100>`: 76 bytes and 8 bytes on M4, 176 bytes on M0+ (`Filter/.test/size/Size.cmake`, cases 10 and 12).
