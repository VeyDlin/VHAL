# BurstFiring

Burst firing for a heater on mains: the load is switched only at zero crossings, and the on-run is a whole number of cycles, so the positive and the negative half-cycles are equal in number and the load carries no DC.

```cpp
#include <Utilities/Math/Signal/BurstFiring.h>
```

```cpp
#include <Utilities/Math/Signal/BurstFiring.h>

bool Output(float duty) {
	BurstFiring<float, 40> burst;   // 40 half-cycles per window (20 mains cycles)
	return burst.Tick(duty);        // called at every zero crossing of the mains
}
```

| Member | Description |
|---|---|
| `bool Tick(T duty)` | The output for the next half-cycle. Called once per zero crossing; the output changes only there. |

## Window

It is the [TimeProportional](TimeProportional.md) window with a unit of two half-cycles: `onHalfCycles = 2 round(duty * HalfCycles / 2)`, and the duty is latched at each window start. The duty step is `2 / HalfCycles`, which is why `HalfCycles` must be even. An odd count is refused (`whole cycles need an even count of half-cycles`).

## Accuracy

`TestBurstFiring` checks the 40-half-cycle window for duties 0, 0.25, 0.5, 0.333, 0.9 and 1: the on-count is 0, 10, 20, 14, 36 and 40 (always even), and the on-run is one contiguous run from the window start. For IQ<16> the on-count of each window equals `2 round(duty * 20)` in double, for every duty on the grid.

## Size

Float, 40 half-cycles: 100 bytes of text and 8 bytes of RAM on Cortex-M4, 2960 bytes on M0+ (soft float). IQ<24>: 80 bytes and 8 bytes on M4, 180 bytes on M0+ (`Filter/.test/size/Size.cmake`, cases 13 and 20). The window core is the same as the one of `TimeProportional`, with the unit of two ticks.
