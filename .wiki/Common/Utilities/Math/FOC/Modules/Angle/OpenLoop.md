# OpenLoop

The angle source of a loop without a position sensor: the electrical angle is integrated from a frequency that the caller sets. The
phase advances by `f / fs` turns per tick, where `f` is the electrical frequency in turns per second and `fs` the sample rate of the
loop, and the angle is the phase in [0, 1) turns.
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
  It is an angle source, so a loop has one of them. With a [handover](Handover.md) `OpenLoop` is the start source, and the run source is `AbsoluteSensor`,
  `ResolverAngle` or `SensorlessSmo`.

## Setter

- `SetFrequency(T turnsPerSecond)` on the loop: the electrical frequency in turns per second. The increment per tick is computed
  when the value is set, so a frequency change takes effect on the next `Resolve`, and the phase is kept across it. It returns
  `ResultStatus`: `ok`; `invalidParameter` for a NaN or an infinity; `outOfRange` when `|f / fs|` is 0.5 turn per tick or more (an increment of 2^31 units or more).
  A refused value keeps the previous frequency. The frequency starts at zero, and `Reset` sets it back to zero.

## Resolution

The phase is a 32-bit accumulator: one electrical turn is 2^32 units. The frequency resolution is `fs / 2^32` Hz, which is
about 4.7e-6 Hz at `fs` = 20 kHz: one unit of the increment per tick. The increment is `round(f / fs * 2^32)`, formed in the number
type's setup precision when the frequency is set.

## Equation

`phase_k = phase_(k-1) + round(f / fs * 2^32)` modulo 2^32, so `phase_N` is `N` times the increment modulo 2^32: the phase does not
drift. The angle of the number type is the phase in turns: an IQ<Q> keeps the top Q bits (a truncation, below `2^-Q` turn); a float
or double is the phase times `2^-32` (a float rounds the phase to 24 bits, at most `2^-25` turn). A float phase near the top of the range
rounds up to the turn 1.0; that turn is the angle 0, so a float angle is always in `[0, 1)`.
