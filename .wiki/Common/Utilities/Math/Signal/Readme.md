# Signal

Small signal utilities that sit beside the filters: a dead zone, and the duty-cycle outputs of a heater (time-proportional, and burst firing on whole mains cycles). Each block has its own header, so a program includes only what it uses.

| Header | Block | Page |
|---|---|---|
| `Utilities/Math/Signal/DeadZone.h` | `DeadZone<T>(value, lower, upper)` | [DeadZone](DeadZone.md) |
| `Utilities/Math/Signal/TimeProportional.h` | `TimeProportional<T, Ticks>` | [TimeProportional](TimeProportional.md) |
| `Utilities/Math/Signal/BurstFiring.h` | `BurstFiring<T, HalfCycles>` | [BurstFiring](BurstFiring.md) |
| `Utilities/Math/Signal/DutyWindow.h` | the shared window core (not a public type) | described in [TimeProportional](TimeProportional.md) |

Saturation is `std::clamp`; there is no block for it.

```cpp
#include <Utilities/Math/Signal/BurstFiring.h>
#include <Utilities/Math/Signal/DeadZone.h>
#include <Utilities/Math/Signal/TimeProportional.h>

bool Heater(float error, float duty) {
	float band = DeadZone<float>(error, -0.5f, 0.5f);
	TimeProportional<float, 100> relay;
	BurstFiring<float, 40> triac;
	bool byWindow = relay.Tick(duty);
	bool byCycle = triac.Tick(duty);
	return band != 0.0f && (byWindow || byCycle);
}
```

## Measured sizes

Cortex-M4 (hard FPU) and Cortex-M0+, -Os, against a loop with no block (`Filter/.test/size/Size.cmake`):

| Block | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| `DeadZone`, float, window (-0.2, 1.0) | 56 | 0 | 2872 | 0 |
| `TimeProportional<float, 100>` | 104 | 8 | 2960 | 8 |
| `TimeProportional<IQ<24>, 100>` | 76 | 8 | 176 | 8 |
| `BurstFiring<float, 40>` | 100 | 8 | 2960 | 8 |
| `BurstFiring<IQ<24>, 40>` | 80 | 8 | 180 | 8 |

The float text on M0+ is the soft-float library.
