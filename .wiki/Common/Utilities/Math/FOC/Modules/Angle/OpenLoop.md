# OpenLoop

The angle source of a loop without a position sensor: the electrical angle is integrated from a frequency that the caller sets. The
angle advances by `f / fs` turns per tick, where `f` is the electrical frequency in turns per second and `fs` the sample rate of the
loop, and it wraps in [0, 1).
Header: `Common/Utilities/Math/FOC/Modules/Angle/OpenLoop.h`.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().OpenLoop(20000).VoltageMode().SinePwm();
}>;

Drive drive;

void Tick() {
	drive.SetFrequency(50.0f);
	drive.SetCommand(0.2f).Resolve();
}
```

## Methods

- `OpenLoop(uint32 sampleRate)`: the sample rate of the loop in Hz, the rate of the ticks that call `Resolve`. At least 1. It is
  build-time: a loop has one sample rate.
  It is an angle source, so a loop has one `OpenLoop`, `AbsoluteSensor` or `ResolverAngle`.

## Setter

- `SetFrequency(T turnsPerSecond)` on the loop: the electrical frequency in turns per second. The increment per tick is computed
  when the value is set, so a frequency change takes effect on the next `Resolve`, and the angle is kept across it. It returns
  `ResultStatus`: `ok`; `invalidParameter` for a NaN or an infinity; `outOfRange` when the increment per tick, `f / fs`, is beyond
  the range of the number type. A refused value keeps the previous frequency. The frequency starts at zero, and `Reset` sets it
  back to zero.

## Equation

`theta_k = wrap(theta_(k-1) + f / fs)`, with `theta` in [0, 1) turns. After N ticks at a fixed frequency the angle is `N f / fs`
modulo 1. The increment is rounded to the number type once, when the frequency is set; for IQ<Q> that rounding is at most `2^-(Q+1)`
per tick.
