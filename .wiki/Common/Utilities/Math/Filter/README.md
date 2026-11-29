# Filter

A collection of lightweight signal filtering utilities for embedded systems.

## Table of Contents

- [Quick Start](#quick-start)
- [Hysteresis](#hysteresis)
- [KalmanFilter](#kalmanfilter)
- [LowPassFilter](#lowpassfilter)
- [ComplementaryFilter](#complementaryfilter)
- [Second-order sections](#second-order-sections): [Discretize](Discretize.md), [Biquad](Biquad.md), [BiquadCascade](BiquadCascade.md), [FirstOrderSection](FirstOrderSection.md)
- [Median and moving average](#median-and-moving-average): [MedianFilter](MedianFilter.md), [MovingAverage](MovingAverage.md)
- [Signal utilities](Signal/README.md): [DeadZone](Signal/DeadZone.md), [TimeProportional](Signal/TimeProportional.md), [BurstFiring](Signal/BurstFiring.md)
- [API Reference](#api-reference)

## Quick Start

```cpp
#include <Utilities/Math/Filter/ComplementaryFilter.h>
#include <Utilities/Math/Filter/Hysteresis.h>
#include <Utilities/Math/Filter/KalmanFilter.h>
#include <Utilities/Math/Filter/LowPassFilter.h>
#include <Utilities/Math/IQMath/IQ.h>

float QuickStart(float rawSensorValue, float rawValue) {
	// Smooth a noisy sensor reading with a Kalman filter
	KalmanFilter<float> kf(0.01f, 3.0f, 1.0f, 0.0f, 1.0f);
	float filtered = kf.Filter(rawSensorValue, 0.0f);

	// Simple low-pass filter
	LowPassFilter<float> lpf(10.0f, 1.0f);
	float smooth = lpf.Set(rawValue).Resolve().Get();

	// Hysteresis to suppress jitter
	Hysteresis<float> hyst(5.0f);
	float stable = hyst.Get(rawValue);

	return filtered + smooth + stable;
}
```

The same filters with IQ fixed-point math take the IQ type as their template argument, for example `KalmanFilter<IQ<16>>` and `LowPassFilter<IQ<16>>`. The attitude filter takes its sample from the sensor (`ComplementaryFilter<>::Sample`, see [ComplementaryFilter](#complementaryfilter)).

## Second-order sections

The biquad (RBJ cookbook shapes: low-pass, high-pass, band-pass, notch, peaking) is built with `BiquadDesign` and runs as a `Biquad`, a `FixedBiquad` (constant coefficients, computed by the compiler), or a cascade (`BiquadCascade`, `FixedBiquadCascade`). A floating-point section is the trapezoidal state-variable filter; an IQ section is direct form I with a 64-bit sum. `FirstOrderSection` is the Tustin first-order section, with input history, which `LowPassFilter` is not. See [Biquad](Biquad.md) for the measured accuracy and size, and [Discretize](Discretize.md) for the pre-warped tangent.

```cpp
#include <Utilities/Math/Filter/Biquad.h>

float Smooth(float raw) {
	Biquad<float> filter;
	filter.Set(BiquadDesign<float>().LowPass().CutoffHz(100.0).SampleHz(1000.0));
	return filter.Process(raw);
}
```

## Median and moving average

`MedianFilter<T, Count>` (odd `Count`) and `MovingAverage<T, Count>` are the non-linear and the boxcar filters for float and IQ. The moving average's float sum is recomputed once per `Count` samples, so its drift is bounded per window rather than growing; the IQ sum is exact. See [MedianFilter](MedianFilter.md) and [MovingAverage](MovingAverage.md).

## Hysteresis

`template <typename ValueType = float>`

A template class that implements adaptive hysteresis with an adjustable window. It maintains a range defined by a half-gap around the current value. When input crosses the window boundaries, the window shifts. An optional directional pull mode allows one-sided tracking.

### PullType Enum

| Value      | Behavior |
|------------|----------|
| `NoPull`   | Window adjusts symmetrically when the value moves outside either bound |
| `PullUp`   | Window tracks upward movement even within bounds |
| `PullDown` | Window tracks downward movement even within bounds |

### Usage

```cpp
#include <Utilities/Math/Filter/Hysteresis.h>

void Examples() {
	// Basic hysteresis with a half-gap of 2.0 (total dead-band of 4.0)
	Hysteresis<float> hyst(2.0f);

	hyst.Get(10.0f);  // Initializes window to [8, 12], returns 10
	hyst.Get(11.0f);  // Within window, returns 10 (unchanged)
	hyst.Get(13.0f);  // Exceeds upper bound, window shifts to [9, 13], returns 13

	// Pull-up mode: tracks every upward change
	Hysteresis<int> hystUp(3, Hysteresis<int>::PullType::PullUp);
	hystUp.Get(50);   // returns 50
	hystUp.Get(51);   // pulled up immediately, returns 51
	hystUp.Get(49);   // within window, returns 51

	// Pull-down mode: tracks every downward change
	Hysteresis<float> hystDown(1.0f, Hysteresis<float>::PullType::PullDown);
	hystDown.Get(100.0f);  // returns 100
	hystDown.Get(99.5f);   // pulled down immediately, returns 99.5
	hystDown.Get(100.5f);  // within window, returns 99.5
}
```

### Constructor

```text
Hysteresis(ValueType halfGap, PullType pull = PullType::NoPull);
```

- `halfGap` -- half of the dead-band width (must be >= 0).
- `pull` -- directional pull behavior (default: `NoPull`).

### Methods

| Method | Description |
|--------|-------------|
| `ValueType Get(ValueType value)` | Processes a new input value. Returns the filtered (stable) output. |

## KalmanFilter

`template <RealType Type = float>`

A scalar (1D) Kalman filter suitable for smoothing noisy sensor data with an optional control input.

### Constructor

```text
KalmanFilter(
    Type processNoise,        // R - process noise covariance
    Type measurementNoise,    // Q - measurement noise covariance
    Type stateTransition,     // A - state transition coefficient
    Type controlInputEffect,  // B - control input coefficient
    Type measurementMapping   // C - measurement mapping coefficient
);
```

### Usage

```cpp
#include <Utilities/Math/Filter/KalmanFilter.h>

float Track(float readADC, float encoderReading, float appliedVoltage) {
	// Typical sensor filtering (no control input)
	KalmanFilter<float> kf(0.01f, 3.0f, 1.0f, 0.0f, 1.0f);

	// In a periodic loop:
	float filtered = kf.Filter(readADC, 0.0f);

	// With control input (e.g., motor model with known acceleration)
	KalmanFilter<float> motorFilter(0.02f, 1.0f, 1.0f, 0.5f, 1.0f);
	float state = motorFilter.Filter(encoderReading, appliedVoltage);

	// Tune noise parameters at runtime
	kf.SetProcessNoise(0.05f);
	kf.SetMeasurementNoise(2.0f);

	// Retrieve last estimate without new measurement
	float last = kf.GetLastStateEstimate();
	return filtered + state + last;
}
```

### Methods

| Method | Description |
|--------|-------------|
| `Type Filter(Type measurement, Type controlInput)` | Runs one predict-correct cycle. Returns the updated state estimate. |
| `Type GetLastStateEstimate() const` | Returns the most recent state estimate without processing new data. |
| `void SetMeasurementNoise(Type noise)` | Updates the measurement noise covariance (Q) at runtime. |
| `void SetProcessNoise(Type noise)` | Updates the process noise covariance (R) at runtime. |

The first call to `Filter` sets the state estimate to `measurement / measurementMapping`, returns it, and ignores `controlInput`. Before the first call to `Filter`, `GetLastStateEstimate()` returns 0.

## LowPassFilter

`template <RealType Type = float>`

A first-order IIR (infinite impulse response) low-pass filter. Configured by a frequency time constant and a sampling time. Uses a fluent (chained) API.

### Constructor

```text
LowPassFilter(Type frequencyTime, Type samplingTime);
```

- `frequencyTime` -- inverse of the cutoff frequency (1 / f_cutoff).
- `samplingTime` -- the sampling period of the input signal.

The default constructor uses `frequencyTime = 10` and `samplingTime = 10`. It computes the coefficients in the same way, so the coefficient for the new sample and for the previous output are both 0.5.

### Usage

```cpp
#include <Utilities/Math/Filter/LowPassFilter.h>

float Smooth(float newSample) {
	// Create filter: frequencyTime=10, samplingTime=1
	LowPassFilter<float> lpf(10.0f, 1.0f);

	// Process a single sample (fluent API)
	float result = lpf.Set(newSample).Resolve().Get();

	// Or step-by-step
	lpf.Set(newSample);
	lpf.Resolve();
	return result + lpf.Get();
}
```

### Methods

| Method | Returns | Description |
|--------|---------|-------------|
| `LowPassFilter& Set(Type data)` | `*this` | Loads a new input sample. |
| `LowPassFilter& Resolve()` | `*this` | Computes one filter iteration. |
| `Type Get()` | `Type` | Returns the current filtered output. |

`Resolve()` computes `output = kx0 * input + ky1 * output`. The output starts at `0`, so the first `Resolve()` after `Set()` returns `kx0 * sample`, not the sample itself. The output approaches the input over several samples.

## ComplementaryFilter

`ComplementaryFilter` (`Utilities/Math/Filter/ComplementaryFilter.h`) gives the pitch and roll of a body from one accelerometer
and one gyroscope. The gyroscope is integrated, and the gravity direction from the accelerometer corrects the drift slowly.
It is portable: it has no adapter, no RTOS and no UI notion, and the caller passes the time between samples. The inputs are
g for the accelerometer and deg/s for the gyroscope, with the gyroscope bias already removed by the caller.

### Number types

`template <RealType T = float> requires RangeAtLeast<T, 180.0>`. Write `ComplementaryFilter<>` for `float`, or
`ComplementaryFilter<IQ<Q>>`. The filter itself needs the angles, which span -180 to 180 degrees, so a type whose range is below
180 is rejected at compile time. The gyroscope rate is the largest input, and its full scale depends on the sensor and its
setting, so the caller picks a type that holds it:

| Type | Range | Accepted | Largest gyroscope rate and acceleration |
|------|-------|----------|-----------------------------------------|
| `float` | any | yes | no limit |
| `IQ<16>` | 32768 | yes | 32768 deg/s, 32768 g |
| `IQ<20>` | 2048 | yes | 2048 deg/s (a 2000 deg/s full scale), 2048 g |
| `IQ<22>` | 512 | yes | 512 deg/s (a 500 deg/s full scale), 512 g |
| `IQ<23>` | 256 | yes | 256 deg/s (a 250 deg/s full scale), 256 g |
| `IQ<24>` | 128 | no | rejected at compile time |

An input beyond the range saturates silently. A 3000 deg/s rate on `IQ<20>` gives a pitch of 190 degrees instead of 293, while
`float` gives 279. The caller must keep the inputs within the range. The `Sample` fields, the tuning and the `Update` time step
are all `T`.

Measured against a double reference over a 4 s scenario (host test `.test/TestComplementaryFilter.cpp`, bounds in the
test): float 0.00006 degree, double below 1e-6 degree, `IQ<16>` 0.0014 degree, `IQ<20>` 0.0002 degree. With a varying time step (between 2^-11 and 3 * 2^-11 s, mean 2^-10 s) the errors are float 0.00008, double below 1e-6, `IQ<16>` 0.0011 and `IQ<20>` 0.0002 degree. The time step should be a value the type holds
exactly, such as 2^-10 s. At `IQ<16>` a 1 ms step is 66 raw steps, 0.7 percent high, and the gyroscope integral grows with it
(about 0.5 degree in 4 s), so use `IQ<20>` for a 1 kHz sample time.

### Angles

Pitch is the rotation about the sensor's Y axis, roll the rotation about X. Both are right-handed, so the gyroscope rate of an
axis is the derivative of its angle:

- accelerometer angles: `pitch = atan2(-ax, sqrt(ay^2 + az^2))`, `roll = atan2(ay, az)`
- the accelerometer angle is low-passed at `accelLowPassHz` (10 Hz by default): `alpha = 1 - exp(-2 pi f dt)`. For `float` and `double`
  the exponential is `ConstexprMath::Exponential` (`Utilities/Math/ConstexprMath.h`), which uses no C library and so links no
  `errno` state. Its relative error is below 1e-6 for `float` and 1e-14 for `double` over the argument range, so `alpha` moves by at
  most that much against `std::exp`: a step of the filter changes by less than 1e-6 in `float` and 1e-14 in `double`. `IQ` keeps its
  own exponential.
- complementary filter with time constant `timeConstantSec` (1 s by default):
  `correction = trust * dt / (tau + dt)`, `angle = (angle + rate * dt) * (1 - correction) + accelLowPass * correction`
- `trust = clamp(1 - | |a| - 1 g | / accelTrustG, 0, 1)` with `accelTrustG` = 0.25 g by default. While the device accelerates,
  the accelerometer measures more than gravity and its angle is not used.

Consequence: a constant gyroscope bias `b` settles at an angle error of about `b * tau`. A bias of 0.5 deg/s gives 0.5 deg with
the default time constant. A host test checks the settled error with a time constant of 0.5 s
(`motion.complementary.gyro_bias_settles_at_bias_times_tau`).

A caller that sees a gap in the samples calls `Reset` instead of `Update`: the angles restart from gravity rather than
integrating across the gap. The caller decides which gap counts, for example one longer than a limit it sets for the sample rate.

### Usage

```cpp
#include <Utilities/Math/Filter/ComplementaryFilter.h>

float Attitude(float ax, float ay, float az, float gx, float gy, float gz, float dtSec) {
	ComplementaryFilter<> filter;
	ComplementaryFilter<>::Tuning tuning;
	tuning.timeConstantSec = 1.0f;
	filter.SetTuning(tuning);

	ComplementaryFilter<>::Sample sample;
	sample.accelX = ax;       // g
	sample.accelY = ay;
	sample.accelZ = az;
	sample.gyroX = gx;        // deg/s, bias removed
	sample.gyroY = gy;
	sample.gyroZ = gz;

	filter.Reset(sample);           // the first sample, and the first sample after a gap
	filter.Update(sample, dtSec);   // every later sample; dtSec > 0
	return filter.GetPitchDeg() + filter.GetRollDeg();
}
```

### Tuning

| Field | Default | Meaning |
|-------|---------|---------|
| `timeConstantSec` | 1.0 | How long the gyroscope is trusted before gravity takes over (s) |
| `accelLowPassHz` | 10.0 | Corner of the low-pass filter on the accelerometer angles (Hz). Must not be negative |
| `accelTrustG` | 0.25 | Width of the window around 1 g in which the gravity correction is trusted (g). Must be greater than zero |

### Methods

| Method | Returns | Description |
|--------|---------|-------------|
| `SetTuning(const Tuning&)` | `ResultStatus` | Sets the tuning, used from the next `Update` on. A negative `accelLowPassHz` gives `invalidParameter` and keeps the previous tuning |
| `Reset(const Sample&)` | `void` | Sets both angles and the low-passed accelerometer angles to the gravity direction of the sample |
| `Update(const Sample&, dtSec)` | `void` | One filter step for a sample `dtSec` after the previous one. A NaN `dtSec` gives NaN angles, and so does an infinite one; the angles stay NaN until a `Reset` |
| `GetPitchDeg()` / `GetRollDeg()` | `float` | The filtered angles in degrees |

### Size

Measured on Cortex-M4 with the single-precision FPU (`-mfpu=fpv4-sp-d16 -mfloat-abi=hard`) and on Cortex-M0+, -Os, against a loop
with no filter (`Filter/.test/size/Size.cmake`, case 21, a `float` filter fed by one accelerometer and one gyroscope sample per step):

| Build | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| before the constexpr exponential | 2012 | 424 | 6020 | 424 |
| `float` filter, `ConstexprMath::Exponential` defined for every argument, with the library's `atan2` | 1492 | 32 | 5532 | 32 |
| with `Atan2` of [Trig.h](../Trig.md) for the accelerometer angles (the build of the case 21 limit) | 1152 | 32 | 5272 | 32 |

The `Atan2` of `Trig.h` takes 340 bytes less text on a Cortex-M4 and 260 bytes less on a Cortex-M0+ than the library's `atan2`.

The 32 bytes of RAM are the filter's own state: the tuning and the four angles, and the probe's volatile period.

## API Reference

### Hysteresis\<ValueType\>

| Member | Type | Description |
|--------|------|-------------|
| `Hysteresis()` | constructor | Default constructor. |
| `Hysteresis(ValueType halfGap, PullType pull)` | constructor | Initializes with half-gap and pull mode. |
| `Get(ValueType value)` | method | Processes input, returns filtered value. |
| `PullType` | enum class | `NoPull`, `PullUp`, `PullDown`. |

### KalmanFilter\<Type\>

| Member | Type | Description |
|--------|------|-------------|
| `KalmanFilter(Type, Type, Type, Type, Type)` | constructor | See constructor section above. |
| `Filter(Type measurement, Type controlInput)` | method | Predict-correct cycle. |
| `GetLastStateEstimate()` | method | Returns last estimate. |
| `SetMeasurementNoise(Type)` | method | Runtime noise tuning. |
| `SetProcessNoise(Type)` | method | Runtime noise tuning. |

### LowPassFilter\<Type\>

| Member | Type | Description |
|--------|------|-------------|
| `LowPassFilter()` | constructor | Default (frequencyTime=10, samplingTime=10). |
| `LowPassFilter(Type, Type)` | constructor | Custom frequency/sampling time. |
| `Set(Type)` | method | Load input sample. |
| `Resolve()` | method | Compute filter step. |
| `Get()` | method | Read filtered output. |
