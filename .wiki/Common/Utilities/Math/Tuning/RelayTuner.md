# RelayTuner

A relay autotuner. It puts a relay with hysteresis in the loop, measures the oscillation that the loop then sustains, and returns its ultimate gain and period with the quality of the oscillation. The rules of [Rule](Rule.md) are called on the result.

```cpp
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>
#include <Utilities/Math/Tuning/Ultimate.h>
```

## Configuration

The configuration is a captureless lambda that returns a `RelayTunerBuilder`. Each call of the builder is given once.

Smallest:

```cpp
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>

using Tuner = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(2.0f, 0.5f, 0.0f)
		.Measure(3, 1)
		.Timeout(20000)
		.FixedRate(1000.0f);
}>;
```

Turns on: the relay (amplitude 2, hysteresis 0.5, bias 0), 3 cycles averaged after 1 settled cycle, a timeout, and a tick rate of 1 kHz.

Largest: the same block with more cycles and a longer timeout (there are no option modules):

```cpp
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>

using TunerLong = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(2.0f, 0.5f, 0.0f)
		.Measure(5, 2)
		.Timeout(40000)
		.FixedRate(1000.0f);
}>;
```

Turns on: 5 cycles averaged after 2 settled cycles, a timeout of 40000 ticks, and the tick rate.

| Call | Meaning |
|---|---|
| `Relay(amplitude, hysteresis, bias)` | The output is `bias + amplitude` while the measurement is above `+hysteresis`, and `bias - amplitude` while it is below `-hysteresis`. The relay starts high. |
| `Measure(cycles, settle)` | The cycles averaged, and the cycles dropped at the start. A cycle is the time between two rising switches of the relay. |
| `Timeout(ticks)` | The ticks of the run. A run whose cycles are not complete by then ends with the timeout state. |
| `FixedRate(hz)` | The tick rate of the loop, in hertz. It converts the period from ticks to seconds. |

The configuration refuses, at compile time, a missing call, a call given twice, a relay amplitude that is not above the hysteresis, a negative hysteresis, a non-finite relay value, fewer than three cycles, a timeout of zero ticks, and a tick rate that is not positive. The messages start with `RelayTuner: `.

## Use

The measurement is the error, the setpoint minus the process output (the negative of the deviation from the operating point): the relay's input is that error. For a positive plant the relay starts high and drives the output up, so the error falls until the relay switches low. Fed the deviation instead, the loop is positive feedback and the run ends as `timeout`.

```cpp
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>
#include <Utilities/Math/Tuning/Ultimate.h>

using Tuner = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(2.0f, 0.5f, 0.0f)
		.Measure(3, 1)
		.Timeout(20000)
		.FixedRate(1000.0f);
}>;

float RunTuning(Tuner& tuner, float error, float& plantInput) {
	Tuning::RelayOutput<float> out = tuner.Step(error);       // once per control tick, error = setpoint - output
	plantInput = out.command;                                 // the relay's output goes to the plant

	if (tuner.State() == Tuning::RelayState::done) {
		Tuning::Ultimate<float> result = tuner.Result();
		return result.gain;
	}
	return 0.0f;
}
```

| Member | Description |
|---|---|
| `RelayOutput<RealType> Step(RealType measurement)` | One step of the run. `command` is the relay's output while the run is running, and the bias once it has ended. A measurement that is not finite (NaN, or an infinity) ends the run as aborted. |
| `RelayState State() const` | `running`, `done`, `timeout` or `aborted`. |
| `void Abort()` | Ends a running run now as `aborted`. The command goes to the bias from the next step on. |
| `Ultimate<RealType> Result() const` | The ultimate point of the averaged cycles. It is valid once `State()` is `done`; calling it earlier stops the program. |

The run is done at the rising switch that completes the `Settle` cycles plus the `Cycles` cycles: the first `Settle` cycles are dropped, and the next `Cycles` are averaged. The run does not test that the cycles have settled: a done run has its counted cycles whatever their spread. The `quality` field of the result is the caller's check of that.

## Result

`Ultimate<RealType>` holds three values:

| Field | Meaning |
|---|---|
| `gain` | The ultimate gain `Ku = 4 d / (pi a)`, with `d` the relay amplitude and `a` the mean amplitude of the averaged cycles. |
| `period` | The mean period of the averaged cycles, in seconds: the mean in ticks over `FixedRate`. |
| `quality` | The largest relative spread of the periods and of the amplitudes of the averaged cycles. Zero for a steady oscillation. |

The gain is the describing function of the relay: `|N(a)| = 4 d / (pi a)` for any hysteresis below `a` (Astrom and Murray, Feedback Systems, Chapter 10, "Describing Functions", eqs. (10.18) and (10.19), and Example 10.12). The hysteresis moves the oscillation's frequency off the phase crossover, so the period is the measured one.

The period is in seconds, the unit of the rules: `ZieglerNichols`, `TyreusLuyben` and `Simc` take it as the ultimate period in seconds, and the integral and derivative gains they give are per second, the units that `PID::Controller` stores.
