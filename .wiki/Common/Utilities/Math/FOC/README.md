# FOC Math Blocks

Math blocks library for implementing Field-Oriented Control (FOC) in C++.
Rewritten from TI C28x DMC Library (IQmath macros) into modern C++ header-only style.

## Table of Contents

- [Quick Start](#quick-start)
- [Blocks from Simple to Complex](#blocks-from-simple-to-complex)
  - [1. Utilities (generators, ramps)](#1-utilities)
  - [2. Coordinate Transformations](#2-coordinate-transformations)
  - [3. PWM Generation](#3-pwm-generation)
  - [4. Speed and Voltage Measurement](#4-speed-and-voltage-measurement)
  - [5. Observers and Estimators](#5-observers-and-estimators)
  - [6. ACI Blocks (Induction Motor)](#6-aci-blocks)
  - [7. BLDC Commutation](#7-bldc-commutation)
- [Complete Examples](#complete-examples)
  - [FOC for PMSM](#foc-for-pmsm)
  - [V/Hz Open Loop](#vhz-open-loop)
  - [Sensorless FOC via SMO](#sensorless-foc-via-smo)

## Quick Start

All blocks are header-only. They use `VHAL.h` (types `uint8`, `int32`, etc.), the standard `<cmath>`, `<algorithm>`, `<limits>`, `<type_traits>` and `<concepts>`, and, for the blocks with a range requirement, `Utilities/Math/NumberRange.h` (which pulls in `IQ.h`).

Common API pattern, as a sketch (a block's own names and arguments replace `block`):
```text
block.Set(...)     // Set inputs
     .Resolve();   // Compute
auto result = block.Get();  // Get result
```

### Number types and ranges

Every block that does arithmetic is a template on its number type `T`: `float` (the default) or `IQ<Q>` from `Utilities/Math/IQMath/IQ.h`. An `IQ<Q>` holds magnitudes below `2^(31 - Q)`: IQ16 up to 32768, IQ20 up to 2048, IQ22 up to 512 and IQ24 up to 128. The run-time setters follow the number type: a loop of `IQ<Q>` takes a `float` (or the `IQ` value) in `SetVoltageLimit`, `SetSpeedReference` and `SetPositionReference`, and a `double` does not compile there. A `float` or `double` loop takes a `float` or a `double`. The rule is the `PID::SetterValue` clause of the PID wiki page.

The table gives, per block, the types it supports and the limit it has. The error figures are measured against the same block in double over 3000 steps of the reference motor (Rs 2, Rr 1.5, Ls = Lr 0.2, Lm 0.19, Ts 100 us, fb 50 Hz, per-unit values of about 0.3 to 0.9), so they show what each Q gives on that scenario.

| Block | Types | Range or Q limit |
|---|---|---|
| `Impulse` | none (integer period) | the period is a `uint32` count of calls, in the constructor and in `SetPeriod`; a float argument does not compile (`use of deleted function 'Impulse::Impulse(F) [with F = float]'`) |
| `CommutationTrigger<T>` | `float`, `IQ<Q>` for the voltages | the counters are integers; the decisions are signs, and IQ matches the double instance exactly. The nested types depend on `T`: write `CommutationTrigger<T>::Input`, not `CommutationTrigger::Input` (does not compile). `CommutationTrigger cmtn;` uses the float default |
| `ClarkeTransformation<T>` | `float`, `IQ<Q>` | max error against the formulas 1.7e-5 at Q16, 1.3e-6 at Q20 and 7e-8 at Q24 |
| `ParkTransformation<T>` | `float`, `IQ<Q>` | worst error 2.2e-5 at Q16, 1.4e-6 at Q20 and 1.2e-7 at Q24 over 720 angles (TestTurnsPark). The angle is in turns |
| `VoltageCalculator<T>` | `float`, `IQ<Q>` | 2e-5 at Q16, 9e-7 at Q20 and 9e-8 at Q24 |
| `SpaceVectorGenerator<T>` | `float`, `IQ<Q>` | 3e-5 at Q16, 2e-6 at Q20 and 1e-7 at Q24 (SVPWM output) |
| `SVGenMF<T>` | `float`, `IQ<Q>` | needs Q24 for 1e-4 (5.6e-5) and Q20 or higher in general: 1.8e-3 at Q20, 1.4e-2 at Q16. The step `freq * freqMax` is rounded each call and the bias adds up over the calls |
| `RampGenerator<T>` | `float`, `IQ<Q>` | matches the double instance on the same quantized step (error 0 at Q16 with step 2^-7, Q20 and Q24 with 0.01). The step product is rounded each call, so a step that is not a multiple of the LSB drifts |
| `RampController<T>` | `float`, `IQ<Q>` | the default resolution 2^-15 is 2^(Q - 15) LSB: 0 at Q13 and below, 2 LSB at Q16. Use a resolution of several LSB |
| `VHzProfile<T>` | `float`, `IQ<Q>` | no fixed range; within 1e-4 of the formulas at Q16 and Q24 (the slope is a quotient of the parameters) |
| `CurrentModel<T>` | `float`, `IQ<Q>` | `Kr = Ts / Tr` sets the Q: `Kr * 2^Q` LSBs (49 at Q16, 786 at Q20, 12583 at Q24 for Kr 7.5e-4). Setup values are not rounded to the Q (see below). Angle error 2.4e-2 turn at Q16, 7e-4 at Q20, 2e-5 at Q24 over 3000 steps |
| `ACIFluxEstimator<T>` | `float`, `IQ<Q>` | `requires` 2π in range, so Q 28 or lower (checked at compile time). The setup values are float for IQ, so a physical `Vb` (311 V) is held at IQ24. Only `Ib / Vb` enters the constants, so the per-sample currents and voltages are per-unit of `Ib` and `Vb`. Q20 keeps the angle within 1e-4 turn and the fluxes within 1e-4 |
| `ACISpeedEstimator<T>` | `float`, `IQ<Q>` | `K2 = 1 / (fb Ts)` must be below `2^(31 - Q)`: 200 (fb 50 Hz, Ts 100 us) fits up to Q23 (Q22 is what the tests run), so IQ24 needs fb above 78 Hz. The rpm is an int32 with a 64-bit product for IQ. `Ts` and the other setup values are float for IQ, not rounded to the Q, so the constants do not depend on the Q of `Ts`. The Q still bounds `K2` and the speed it reads back |
| `SlidingModeObserver<T>` | `float`, `IQ<Q>` | `requires` 2π in range, so Q 28 or lower. Only `Vb / Ib` enters, so the per-sample currents and voltages are per-unit of `Ib` and `Vb`. `1 - exp(-Rs Ts / Ls)` is computed as `-expm1` in float, so Q16 gives 1.4e-4 turn and Q24 2e-6 over 3000 steps |
| `SpeedCalculator<T>` | `float`, `IQ<Q>` | `K1 = 1 / (fb Ts)` must be below `2^(31 - Q)`: 200 fits up to Q23 (Q22 is what the tests run). `ComputeK1` does not check the range: a K1 at or above the limit saturates silently. Use `SpeedCalculator<T>::ComputeK1(fb, Ts)`, which takes `SetupReal<T>` values, so `Ts` is not rounded to the Q. The rpm is an int32 with a 64-bit product for IQ |
| `SpeedPeriodCalculator<T>` | `float`, `IQ<Q>` with Q 16 or lower | `requires` 32767 in range: the timer counts go up to 0x7FFF. IQ17 and above fail to compile. The speed is in `T`; the rpm is `float` for float and `int32` for IQ, from a 64-bit product, truncated toward zero. For IQ16 an rpm above 32767 is returned exactly (46800 rpm at 26 pu, from a 10-count period) |
| `Resolver`, `CounterTrigger`, `Ramp2Controller`, `Ramp3Controller` | integers only | not templates; no change |

**Range statements.** Each block header states its input range. The per-unit inputs must be below `2^(31 - Q)` in magnitude, and some blocks need less because an intermediate sum is larger than an input (Clarke below `2^(29 - Q)`, Park and SVPWM below `2^(30 - Q)`, VoltageCalculator modulation below `2^(29 - Q)`). The `RangeAtLeast` constraint is what the compiler checks. The other limits are documented in the headers.

**Setup values are float for IQ.** The setup inputs (`MotorParameters` for the constants blocks, and the `Ts` and `fb` of `ComputeK1`) are `SetupReal<T>`: `double` for `double`, and `float` for `float` and every `IQ<Q>`. They are read only when a constant is computed, so they are not rounded to the Q: `Ts = 100 us` is the float 100 us at any Q, and a physical `Vb` of 311 V fits IQ24. The constants are computed in `SetupReal<T>` and each is rounded to `T` once. Per-sample inputs stay `T`, so the Q still limits them. A constant from the setup carries the float error: about 1e-7 relative, and about 5e-7 where the formula subtracts close values (`Ls Lr - Lm^2` in `ACIFluxEstimator`). Measured against double, every constant of the reference motor is within one LSB up to Q24 (the worst is 0.98 LSB, `ACIFluxEstimator` K8 at Q24); a constant with `k * 2^Q` above about 2^21 can be a few LSB off, which is still below the speed resolution for the speed constants.

**Error figures.** The errors in this table are for the survey scenario of each block's host test (3000 steps, the motor values in the test). They are not bounds for other motors or step counts.

**Choosing Q.** A constant `k` is rounded to half an LSB, so its relative error is `0.5 / (k * 2^Q)`. Choose the Q from the smallest constant the block uses (for the estimators it is `Kr` or `1 / (fb Ts)` in the table) so that `k * 2^Q` is at least about 1000. The integrating blocks (the flux, angle and speed estimators, SVGenMF) add a rounding bias on every call, so a long run needs a larger Q than a single call does. The ranges in the table are checked at compile time for `SpeedPeriodCalculator`; the other limits depend on the motor and the sampling period, so they are up to the user.

```cpp
#include <Utilities/Math/IQMath/IQMath.h>
#include <Utilities/Math/FOC/SpeedPeriodCalculator.h>

SpeedPeriodCalculator<IQ<16>> speedPr;   // timer counts fit in IQ16
// SpeedPeriodCalculator<IQ<24>> speedPr;
//   error: template constraint failure for 'template<class T> requires RangeAtLeast<T, 3.2767e+4> class SpeedPeriodCalculator'
//   note: the expression '(NumberRange<T>::maxAbs) >= Need [with T = IQ<24, 256>; Need = 3.2767e+4]' evaluated to 'false'
```


---

## Blocks from Simple to Complex

### 1. Utilities

#### Impulse — periodic impulse

```cpp
#include <Utilities/Math/FOC/Impulse.h>

Impulse impulse(1000);  // Period = 1000 calls, a uint32 count; impulse.SetPeriod(500) takes a uint32 too

// In timer interrupt:
void TimerInterrupt() {
    impulse.Resolve();
    if (impulse.IsImpulse()) {
        // Perform action every 1000 ticks
    }
}
```

#### RampController — smooth ramp to setpoint

```cpp
#include <Utilities/Math/FOC/RampController.h>

RampController<float> ramp(
    5,       // delayMax — delay between steps (in Resolve calls)
    -1.0f,   // amplitudeMin
    1.0f,    // amplitudeMax
    0.001f   // resolution — step size
);

// In control loop:
void ControlStep() {
    ramp.SetTargetPosition(0.8f);
    ramp.Resolve();
    [[maybe_unused]] float smoothRef = ramp.Get().position;   // Smoothly ramps up to 0.8
    [[maybe_unused]] bool reached    = ramp.Get().equalFlag;  // true when target is reached
}
```

#### RampGenerator — sawtooth angle generator

```cpp
#include <Utilities/Math/FOC/RampGenerator.h>

RampGenerator<float> rampGen;

void Configure() {
    rampGen.stepAngleMax = 0.001f;  // Maximum angle step per call
    rampGen.outputMin = 0.0f;
    rampGen.outputMax = 1.0f;

    rampGen.Set(
        1.0f,   // frequency (pu) — 1.0 = base frequency
        1.0f,   // gain
        0.0f    // offset
    );
}

// In loop:
void Step() {
    rampGen.Resolve();
    [[maybe_unused]] float angle = rampGen.Get();  // 0.0 → 1.0, then reset
}
```

#### CounterTrigger — sector counter (modulo 6)

```cpp
#include <Utilities/Math/FOC/CounterTrigger.h>

CounterTrigger counter(CounterTrigger::Direction::Forward);

// Upon receiving commutation signal:
void OnCommutation() {
    counter.SetTrigger(true);
    counter.Resolve();
    [[maybe_unused]] int sector = counter.Get().step;  // 0, 1, 2, 3, 4, 5, 0, ...
}
```


### 2. Coordinate Transformations

#### ClarkeTransformation — abc → αβ

```cpp
#include <Utilities/Math/FOC/ClarkeTransformation.h>

ClarkeTransformation<float> clarke;

void Transform(float Ia, float Ib, float Ic, float vAlpha, float vBeta) {
    // Option 1: from two currents (third = -(Ia + Ib))
    clarke.SetPhase({Ia, Ib, 0});
    clarke.Resolve(ClarkeTransformation<float>::CurrentsMode::C2);

    // Option 2: from three currents
    clarke.SetPhase({Ia, Ib, Ic});
    clarke.Resolve(ClarkeTransformation<float>::CurrentsMode::C3);

    [[maybe_unused]] float iAlpha = clarke.GetClarke().alpha;
    [[maybe_unused]] float iBeta  = clarke.GetClarke().beta;

    // Inverse transform (αβ → abc):
    clarke.SetClarke({vAlpha, vBeta});
    clarke.ResolveInverse();
    [[maybe_unused]] float Va = clarke.GetPhase().a;
    [[maybe_unused]] float Vb = clarke.GetPhase().b;
    [[maybe_unused]] float Vc = clarke.GetPhase().c;
}
```

#### ParkTransformation — αβ → dq

The angle is in turns (one electrical turn is 1). The float path converts to radians in `TurnTrig` (`Math/TurnTrig.h`); the IQ path shifts
the raw value to a binary phase and takes no multiply.

```cpp
#include <Utilities/Math/FOC/ParkTransformation.h>

ParkTransformation<float> park;

void Rotate(float iAlpha, float iBeta, float Vd, float Vq, float electricalAngle) {
    // Forward: αβ → dq (the electrical angle in turns)
    park.SetAxis({iAlpha, iBeta, electricalAngle});
    park.Resolve();
    [[maybe_unused]] float Id = park.GetPark().dAxis;
    [[maybe_unused]] float Iq = park.GetPark().qAxis;

    // Inverse: dq → αβ
    park.SetPark({Vd, Vq, electricalAngle});
    park.ResolveInverse();
    [[maybe_unused]] float vAlpha = park.GetAxis().alpha;
    [[maybe_unused]] float vBeta  = park.GetAxis().beta;
}
```

#### Loop — the configured loop

`FOC::Loop<Make>` assembles the blocks of this folder that a loop needs, from the modules chosen in `FOC::LoopBuilder<T>`. The smallest
loop is an absolute angle sensor, a voltage torque path and a sine modulator: [Loop](Loop.md) and [LoopBuilder](LoopBuilder.md).

The size table of the loop is `.test/size/Size.cmake`, and these are all its rows. Each cost is the program minus a baseline with no
loop, in bytes at `-Os`: the text is code and constants, the RAM is data plus bss (the loop object). The Cortex-M4 rows are measured
with its single-precision FPU (hard float), the Cortex-M0+ rows with soft float.

| Configuration | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| smallest loop, float | 840 | 36 | 4748 | 36 |
| smallest loop, float, LibraryTrig | 4628 | 36 | 9016 | 36 |
| smallest loop, IQ<24, 64> | 748 | 36 | 956 | 36 |
| smallest loop, float, space vector in place of the sine PWM | 936 | 36 | 4872 | 36 |
| smallest loop, IQ<24, 64>, with bus voltage compensation | 896 | 44 | 1140 | 44 |
| smallest loop, IQ<24, 64>, with two-shunt current sensing | 1116 | 68 | 1360 | 68 |
| smallest current loop with Mtpa, IQ<24, 64> | 1672 | 144 | 2096 | 144 |
| typical current loop, float, two PI controllers | 1228 | 136 | 6112 | 136 |
| typical current loop, IQ<24, 64>, two PI controllers | 1572 | 136 | 1900 | 136 |
| current loop with decoupling, IQ<24, 64> | 1852 | 144 | 2288 | 144 |
| largest loop: current loop with decoupling, space vector, bus compensation, IQ<24, 64> | 3024 | 152 | 3212 | 152 |
| smallest speed track loop: position over speed on the voltage path, IQ<24, 64> | 1328 | 124 | 1632 | 124 |
| typical speed loop, IQ<24, 64>, current loop and speed loop | 1924 | 192 | 2404 | 192 |
| largest loop: position over speed over current, decoupling, space vector, bus compensation, IQ<24, 64> | 3720 | 276 | 4004 | 276 |
| current loop with Mtpa and decoupling, IQ<24, 64> | 1964 | 152 | 2464 | 152 |
| typical field-weakening loop: current loop with Mtpa and field weakening, decoupling, IQ<24, 64> | 3488 | 208 | 3856 | 208 |
| largest loop with Mtpa and field weakening: the largest loop above, IQ<24, 64> | 4376 | 336 | 4824 | 336 |
| resolver loop, IQ<24, 64> | 832 | 40 | 1052 | 40 |
| open loop, float | 768 | 44 | 5420 | 44 |
| alignment, absolute sensor, IQ<24, 64> | 836 | 48 | 1048 | 48 |
| sensorless current loop, float, space vector: SensorlessSmo with CurrentSense, CurrentLoop and SpaceVector | 3252 | 248 | 8552 | 248 |
| absolute-sensor current loop, float, space vector: the same chain with AbsoluteSensor (no observer) | 1328 | 136 | 6224 | 136 |
| sensorless current loop, IQ<24, 64>, space vector: SensorlessSmo with CurrentSense, CurrentLoop and SpaceVector | 4428 | 248 | 4624 | 248 |
| absolute-sensor current loop, IQ<24, 64>, space vector: the same chain with AbsoluteSensor (no observer) | 1664 | 136 | 2008 | 136 |
| handover, float: OpenLoop start and AbsoluteSensor run source, with CurrentSense, CurrentLoop and space vector | 2140 | 264 | 7268 | 264 |
| handover, float: OpenLoop start and SensorlessSmo run source, with CurrentSense, CurrentLoop, SpeedLoop and space vector | 4328 | 432 | 9800 | 432 |
| handover, IQ<24, 64>: OpenLoop start and SensorlessSmo run source, with CurrentSense, CurrentLoop, SpeedLoop and space vector | 5648 | 432 | 10480 | 432 |

The rows above were moved or added since the table was last measured (at c5dcb62). They were measured at the current head with the size
test (`FOC -L size -V`); the split of each move between commits is not measured, only attributed to the commits that changed the code of
that configuration:

- The largest position loop's M0+ text moved from 4012 to 4004 (−8) and the largest field-weakening loop's from 4828 to 4824 (−4). Both
  contain the speed loop and the decoupling, which read the measured angle since 4127a98, and the speed measure, whose reset is constexpr
  since 0f2cbe1; the decoupling without a handover keeps its statements (f4814d5).
- The sensorless IQ<24, 64> M4 text moved from 4424 to 4428 (+4). The change is in `SensorlessSmo.h`: the retune cell and its index
  (3ff8a76, 71d4600, 2cf6061) and the table's bound (815cbee).
- The handover rows (8e1ff98 added them to the size test) cost, against the nearest row without the handover: the float absolute handover
  is +812 M4 text, +128 M4 RAM, +1044 M0+ text and +128 M0+ RAM over the same chain with AbsoluteSensor (1328 / 136 / 6224 / 136; the
  difference is the OpenLoop start source and the handover). The float sensorless handover is +1076 / +184 / +1248 / +184 over the sensorless
  float loop without a speed loop (3252 / 248 / 8552 / 248), so it is the open-loop start, the speed loop and the handover together: no row
  isolates the handover from the speed loop. The IQ<24, 64> sensorless handover is +1220 / +184 / +5856 / +184 over the sensorless IQ<24, 64>
  loop without a speed loop (4428 / 248 / 4624 / 248). Its M0+ text cost is not analysed.

The rows that cost more than their modules alone:

- Speed reset: `SpeedLoop` and `SpeedScale` reset their speed measure on `Start` and on a tick that does not step the loop. Each speed
  module costs 12 bytes of M4 text (the speed track, the typical speed loop, the largest position loop and the largest field-weakening
  loop) and 12 bytes of M0+ text on the voltage path, or 20 bytes on the current path.
- Speed measure layout: the measure is a member of the speed state, and its fields are reached through that member. The compiler folds
  the offsets of the inlined measure differently, which makes the M0+ text of the largest position loop 4 bytes shorter and that of the
  largest field-weakening loop 20 bytes shorter. The operations on the counter, the sum and the flags are the same.
- Tick layout: `Loop::Resolve` inlines the role tick (`StepOrder::Tick`) into the caller, so the code of the size driver around the loop
  call changes by a few bytes with its register use and branch encodings. No module's code changes. These rows: M4 text -4 (two-shunt
  current sensing, typical current loop with IQ), +4 (typical field-weakening loop, Mtpa with decoupling, typical speed loop, largest
  field-weakening loop), +8 (current loop with decoupling); M0+ text -4 (two-shunt current sensing, current loop with decoupling,
  largest current loop, typical field-weakening loop), +4 (Mtpa with decoupling, typical speed loop).

The float typical row's RAM is 136 bytes on both CPUs. Its square root is `SquareRoot.h`, so the image has no `errno`, stdio state or
`__sf` of the library, which `std::sqrt` would link.

The IQ current loop's root is the digit-by-digit root of `IQSqrt.h`, which has no division and rounds to the nearest raw value. The
largest row links the 64-bit division helpers through `BusCompensation::SetBusVoltage`, which divides in IQ. No row links a
double-precision helper.

The loops of the size sources are constant-initialized, so no row has a start-up initializer: none of the twenty images has a `_GLOBAL__sub_I` function.

Ten of the twenty loop objects are declared `constinit`: SizeCurrentIq64, SizeCurrentLargest, SizeDecouplingIq64, SizeFieldIq64, SizeFieldLargestIq64, SizeMtpaDecouplingIq64, SizePositionLargestIq64, SizePositionScaleIq64, SizeSpeedIq64 and SmallestIq64Mtpa. Of the other ten, only SizeCurrentFloat holds a PID controller: its loop is constant-initialized without the declaration, because the PID constructor is `constexpr`. The other nine have no controller.
The constexpr PID constructor is qualified: a controller is constant-initialized when it has no schedule, no derivative filter and no settled-event hold. Otherwise the constructor calls `FormScheduleSteps`, `FilterCoefficientsAt` or `HoldSamples`, which are not `constexpr`, so the controller is not constant-initialized (a `constinit` loop with one would not compile). The IQ current loop had a start-up initializer before (`_GLOBAL__sub_I_loop`, which built the PID controllers, the decoupling and the field-weakening constants at
run time).

Mtpa's own cost, the current loop with Mtpa and decoupling less the current loop with decoupling: 112 bytes of M4 text, 176 of M0+ text, and 8 bytes of RAM.

Field weakening, on the Cortex-M4 text: the typical field-weakening row, 3488, less the same loop without FieldWeakening (the current loop with Mtpa and decoupling, 1964), is 1524 bytes, measured by symbol and address in the two images:
The two parts sum to that difference.

- (a) the 64-bit division helpers, 964 bytes: `__udivmoddi4` (800), `__aeabi_ldivmod` (160) and the zero-divisor handlers with their alignment (4).
  They serve the two 64-bit quotients of `FieldWeakeningLimitIq`: `limitRaw * invD / speedRaw` (the q bound) and `root * invQd / speedRaw` (the half width).
  The IQ quotients are 64-bit divisions, and the IQ current loop links `RoundedSquareRoot` (106 bytes) already.
- (b) FieldWeakening's own code, 560 bytes: the loops-role step with `FieldWeakeningLimitIq` inlined (528, one out-of-line copy),
  `FieldWeakeningClampQ` (52), `WrapTurns` (26), the unary negation of IQ that the clamp uses (14), and the field-weakening share of the
  current loop step (24), less the code that `Loop::Resolve` does not inline for its loops role (84).
  Each bound function exists once, with one call site. The row without FieldWeakening has none of these parts, so the difference is their sum:
  964 + 560 = 1524 bytes.


### 3. PWM Generation

#### SpaceVectorGenerator — SVPWM (3 modes)

```cpp
#include <Utilities/Math/FOC/SpaceVectorGenerator.h>

SpaceVectorGenerator<float> svg;

void Modulate(float vAlpha_norm, float vBeta_norm) {
    // Inputs: normalized αβ voltages (relative to Vdc/2)
    svg.Set(vAlpha_norm, vBeta_norm);

    // Mode 1: Standard sector SVPWM
    svg.Resolve();

    // Mode 2: Common-mode SVPWM (centered, minimal harmonics)
    svg.ResolveCommonMode();

    // Mode 3: Discontinuous PWM (DPWM, one phase always clamped). Outputs are in [-1, 1] up to an input amplitude of 2/sqrt3;
    // beyond that an output leaves [-1, 1].
    svg.ResolveDiscontinuousPwmMode();

    [[maybe_unused]] SpaceVectorGenerator<float>::Out pwm = svg.Get();
    // pwm.phaseA, pwm.phaseB, pwm.phaseC — switching functions in [-1, 1]
}
```

#### SVGenMF — medium-frequency SVPWM

```cpp
#include <Utilities/Math/FOC/SVGenMF.h>

SVGenMF<float> svmf;

void Configure(float baseFreq, float Ts) {
    svmf.freqMax = 6.0f * baseFreq * Ts;  // Maximum angle step

    svmf.Set(
        1.0f,   // frequency (pu)
        0.9f,   // gain (modulation depth)
        0.0f    // offset
    );
}

// In PWM loop:
void PwmStep(void (*SetPWM)(float, float, float)) {
    svmf.Resolve();
    SVGenMF<float>::Out pwm = svmf.Get();
    SetPWM(pwm.phaseA, pwm.phaseB, pwm.phaseC);
}
```

#### VoltageCalculator — modulation → phase voltages

```cpp
#include <Utilities/Math/FOC/VoltageCalculator.h>

VoltageCalculator<float> voltCalc;

void Reconstruct(float dcBusVoltage, float modulationA, float modulationB, float modulationC) {
    voltCalc.outputOfPhase = true;  // true if PWM is inverted

    voltCalc.Set(
        dcBusVoltage,      // DC bus voltage
        modulationA,       // Phase A duty cycle (from SVGEN)
        modulationB,       // Phase B duty cycle
        modulationC        // Phase C duty cycle
    );
    voltCalc.Resolve();

    [[maybe_unused]] VoltageCalculator<float>::Out v = voltCalc.Get();
    // v.phaseA, v.phaseB, v.phaseC — phase voltages
    // v.alpha, v.beta — αβ voltages (for observers)
}
```


### 4. Speed and Voltage Measurement

#### SpeedCalculator — speed via angle differentiation

```cpp
#include <Utilities/Math/FOC/SpeedCalculator.h>

SpeedCalculator<float> speedCalc;

void Configure() {
    speedCalc.baseSpeedRpm = 3600;  // Base speed for normalization

    // Differentiator and LPF coefficients
    // K1 = 1 / (fb * Ts), where fb — base frequency, Ts — sampling period.
    // ComputeK1 works in SetupReal<T> and rounds once; for IQ<Q> K1 must be below 2^(31 - Q)
    speedCalc.K1 = SpeedCalculator<float>::ComputeK1(60.0, 0.001);  // fb=60Hz, Ts=1ms
    // K2, K3 — LPF coefficients: K2 + K3 = 1
    speedCalc.K2 = 0.95f;   // Previous value weight (higher = stronger filtering)
    speedCalc.K3 = 0.05f;   // New value weight
}

// In loop (angle normalized 0..1):
void Step(float electricalAngleNorm) {
    speedCalc.Set(electricalAngleNorm).Resolve();
    [[maybe_unused]] float speedPU  = speedCalc.Get().speed;      // Speed in pu (-1..1)
    [[maybe_unused]] int   speedRPM = speedCalc.Get().speedRpm;   // Speed in RPM
}
```

#### SpeedPeriodCalculator — speed via period

```cpp
#include <Utilities/Math/FOC/SpeedPeriodCalculator.h>

// Two modes: by event period or by timestamp
SpeedPeriodCalculator<float> speedPr(
    100.0f,  // speedScaler — scaler converting 1/N cycles to speed
    1800.0f, // baseRpm — scaler converting per-unit speed to rpm
    0x7FFF,  // maximumOutput — timer count range (0x7FFF); T must hold 32767, so IQ<Q> needs Q 16 or lower
    SpeedPeriodCalculator<float>::InputSelect::EventPeriod
);

// On event (Hall/encoder):
void OnEvent(uint32 measuredPeriod) {
    speedPr.SetEventPeriod(measuredPeriod);
    speedPr.Resolve();
    [[maybe_unused]] float speedPU  = speedPr.Get().speed;
    [[maybe_unused]] float speedRPM = speedPr.Get().speedRpm;
}
```


### 5. Observers and Estimators

#### SlidingModeObserver — sensorless PMSM

The rotor angle is `Atan2` of [Trig.h](../Trig.md) for `float`, whose error is at most 5e-7 rad against the exact angle, so a `float` angle can differ from the one of the C library's `atan2` by that much (the angle is in turns, so by 8e-8 turn). `IQ` keeps its own `atan2`.

The base values below are physical (volts and amps). The setup values are float for `IQ<Q>` too, so the same physical values work with any Q. Only `Vb / Ib` enters the constants, so the per-sample currents and voltages must be per-unit of `Ib` and `Vb`.

```cpp
#include <Utilities/Math/FOC/SlidingModeObserver.h>

// Step 1: Compute constants from motor parameters
auto smoConst = SlidingModeObserver<float>::ComputeConstants({
    .Rs = 0.4f,     // Stator resistance [Ohm]
    .Ls = 0.0006f,  // Stator inductance [H]
    .Ib = 3.5f,     // Base current [A]
    .Vb = 14.0f,    // Base voltage [V] (Vdc / sqrt(3))
    .Ts = 50e-6f    // Sampling period [s]
});

// Step 2: Configure observer
SlidingModeObserver<float> smo;

void Configure() {
    smo.constants = smoConst;
    smo.Kslide = 0.1f;    // Sliding mode gain
    smo.Kslf   = 0.05f;   // Back-EMF filter constant
    smo.E0     = 0.5f;    // Saturation boundary
}

// Step 3: In control loop (inputs normalized to base values)
void Step(float vAlpha_pu, float vBeta_pu, float iAlpha_pu, float iBeta_pu) {
    smo.Set(vAlpha_pu, vBeta_pu, iAlpha_pu, iBeta_pu);
    smo.Resolve();

    [[maybe_unused]] float rotorAngle = smo.Get().theta;  // Estimated rotor angle (0..1)
}
```

#### CurrentModel — rotor current model (for ACI)

```cpp
#include <Utilities/Math/FOC/CurrentModel.h>

auto cmConst = CurrentModel<float>::ComputeConstants({
    .Rr = 2.0f,     // Rotor resistance [Ohm]
    .Lr = 0.1f,     // Rotor inductance [H]
    .fb = 60.0f,    // Base electrical frequency [Hz]
    .Ts = 0.001f    // Sampling period [s]
});

CurrentModel<float> curModel;

void Configure() {
    curModel.constants = cmConst;
}

// In loop (all inputs in pu):
void Step(float Id, float Iq, float Wr) {
    curModel.Set(
        Id,    // d-axis stator current
        Iq,    // q-axis stator current
        Wr     // Electrical angular speed of rotor
    ).Resolve();

    [[maybe_unused]] float thetaFlux = curModel.Get().theta;  // Rotor flux angle (0..1)
}
```

#### VHzProfile — V/Hz profile

```cpp
#include <Utilities/Math/FOC/VHzProfile.h>

VHzProfile<float> vhz;

void Configure() {
    vhz.parameters = {
        .lowFreq  = 10.0f,   // Lower frequency boundary [pu]
        .highFreq = 50.0f,   // Frequency at rated voltage [pu]
        .voltMax  = 1.0f,    // Voltage at highFreq [pu]
        .voltMin  = 0.1f     // Voltage at lowFreq [pu]
    };
}

// In loop:
void Step(float currentFrequency) {
    vhz.Set(currentFrequency).Resolve();
    [[maybe_unused]] float voltage = vhz.Get().voltage;
}
// Below lowFreq → voltMin (boost)
// lowFreq..highFreq → linear interpolation
// Above highFreq → voltMax (constant). Resolve() reads only the four fields above.
```

#### Resolver — resolver → angle

```cpp
#include <Utilities/Math/FOC/Resolver.h>

Resolver resolver;

void Configure() {
    resolver.parameters = {
        .stepsPerTurn = 4096,      // Encoder resolution
        .mechScaler   = 262118,    // 0.9999 / stepsPerTurn in Q30: 0.9999 * 2^30 / 4096
        .polePairs    = 4,         // Number of pole pairs
        .initTheta    = 0          // Offset between index and phase A
    };
}

// When reading position:
void Step(int32 rawEncoderValue) {
    resolver.Set(rawEncoderValue).Resolve();
    [[maybe_unused]] int32 elecAngle = resolver.Get().elecTheta;  // Electrical angle (Q24)
    [[maybe_unused]] int32 mechAngle = resolver.Get().mechTheta;  // Mechanical angle (Q24)
}
```


### 6. ACI Blocks

#### ACIFluxEstimator — flux estimation

The flux angle is `Atan2` of [Trig.h](../Trig.md) for `float`, with the same 5e-7 rad bound as the observer above. `IQ` keeps its own `atan2`.

The base values below are physical (amps and volts). The setup values are float for `IQ<Q>` too, so a physical `Vb` of 200 V works with any Q. Only `Ib / Vb` enters the constants, so the per-sample currents and voltages must be per-unit of `Ib` and `Vb`.

```cpp
#include <Utilities/Math/FOC/ACIFluxEstimator.h>

auto feConst = ACIFluxEstimator<float>::ComputeConstants({
    .Rs = 2.0f,     // Stator resistance [Ohm]
    .Rr = 3.0f,     // Rotor resistance [Ohm]
    .Ls = 0.1f,     // Stator inductance [H]
    .Lr = 0.12f,    // Rotor inductance [H]
    .Lm = 0.09f,    // Magnetizing inductance [H]
    .Ib = 10.0f,    // Base current [A]
    .Vb = 200.0f,   // Base voltage [V]
    .Ts = 0.001f    // Sampling period [s]
});

ACIFluxEstimator<float> fluxEst;

void Configure() {
    fluxEst.constants = feConst;
    fluxEst.piGains = { .Kp = 0.01f, .Ki = 0.001f };
}

// In loop (αβ currents and voltages in pu):
void Step(float idsS, float iqsS, float udsS, float uqsS) {
    fluxEst.Set(idsS, iqsS, udsS, uqsS).Resolve();

    ACIFluxEstimator<float>::Out flux = fluxEst.Get();
    [[maybe_unused]] float thetaFlux = flux.thetaFlux;  // Rotor flux angle (0..1)
    [[maybe_unused]] float psiDr     = flux.psiDrS;     // Rotor d-flux (pu)
    [[maybe_unused]] float psiQr     = flux.psiQrS;     // Rotor q-flux (pu)
}
```

#### ACISpeedEstimator — speed estimation

```cpp
#include <Utilities/Math/FOC/ACISpeedEstimator.h>

auto seConst = ACISpeedEstimator<float>::ComputeConstants({
    .Rr = 3.0f,     // Rotor resistance [Ohm]
    .Lr = 0.12f,    // Rotor inductance [H]
    .fb = 60.0f,    // Base frequency [Hz]
    .fc = 5.0f,     // LPF cutoff frequency [Hz]
    .Ts = 0.001f    // Sampling period [s]
});

ACISpeedEstimator<float> speedEst;

void Configure() {
    speedEst.constants = seConst;
    speedEst.baseRpm = 1800;
}

// In loop (inputs from ACIFluxEstimator):
void Step(float iqsS, float idsS, float psiDrS, float psiQrS, float thetaFlux) {
    speedEst.Set(iqsS, idsS, psiDrS, psiQrS, thetaFlux).Resolve();

    [[maybe_unused]] float speedPU  = speedEst.Get().speed;      // Speed in pu
    [[maybe_unused]] int   speedRPM = speedEst.Get().speedRpm;   // Speed in RPM
}
```


### 7. BLDC Commutation

#### CommutationTrigger — commutation by BEMF

```cpp
#include <Utilities/Math/FOC/CommutationTrigger.h>

#include <Utilities/Math/FOC/CounterTrigger.h>
#include <Utilities/Math/FOC/CommutationTrigger.h>
#include <Utilities/DataTypes.h>

CommutationTrigger<float> cmtn;   // the voltages are T; CommutationTrigger<IQ<20>> takes IQ voltages
CounterTrigger counter(CounterTrigger::Direction::Forward);

void ApplyCommutation(int32 step);   // the reader supplies: switches the bridge to the step's pattern

void Configure() {
    cmtn.SetWindowsNoise({
        .delta = 2,
        .dynamicThreshold = 10
    });

    cmtn.SetOptions({
        .maxOutput = 0x0000FFFF
    });
}

// In ADC interrupt (after measuring phase voltages):
void AdcInterrupt(float phaseA_voltage, float phaseB_voltage, float phaseC_voltage, uint8 currentSector, uint32 timerCount) {
    cmtn.SetInput({
        .Va = phaseA_voltage,
        .Vb = phaseB_voltage,
        .Vc = phaseC_voltage,
        .commutationPointer = currentSector,   // 0..5
        .virtualTimer = timerCount
    });
    cmtn.Resolve();

    if (cmtn.Get().trigger) {
        // Switch to next commutation
        counter.SetTrigger(true);
        counter.Resolve();
        ApplyCommutation(counter.Get().step);
    }
}
```


---

## Closed-loop scenarios

The closed-loop tests run the loops on the simulated plant of the sourced maxon EC 45 flat 251601 set (`Common/Utilities/Math/Simulation`): a surface PMSM with its rotor, the average inverter, the phase-current sense and a constant load. The harness (`Common/Utilities/Math/FOC/.test/ClosedLoopHarness.h`) takes the loop's three duties each tick, gives the motor the dq voltages they make on the bus, and returns the shaft angle and the phase currents to the loop. Every loop uses the decoupling of the set, except the sensorless start, which runs without it (see the scenario below). The current loop runs at the 20 kHz tick, the speed loop at 500 Hz and the position loop at 100 Hz.

The scenarios compare each loop with an exact discrete model of the same loop (`Common/Utilities/Math/FOC/.test/ClosedLoopModel.h`): the library's controllers mirrored tick by tick in double, with the q plant held over each tick by the matrix exponential. A run differs from the model by the terms the model does not have: the d-current cross terms of the q equation, the Runge-Kutta integrator of the plant, and the rounding of the number type. Each term is bounded before the run, and its effect on a sample is bounded by its size times the l1 sum of the model's impulse response over the earlier ticks. The model has no clamp, so the four linear scenarios (speed step, load step, heavy inertia and position) also check that on no tick does a PI output or a PI integrator reach its limit, the voltage vector reach the modulator's circle of radius 1/2, or the inverter limit act. The integrator is read with the controller's `GetIntegral`.

- `TestLoopHandover.cpp`: the angle handover ([Handover](Modules/Angle/Handover.md)) from an open-loop start to a scripted absolute sensor, in float, double and IQ<24, 64>: the ramp against the acceleration, the join (the joined angle, the measured angle, the speed of each period and the decoupling's steps across the switch, with a quarter-turn load offset), the speed controller's release, the rule's count, the timeout, the refusals, Start and Reset, the references without a speed loop, and the zero offset and the readiness wiring of a `SensorlessSmo` run source (the readout only). The rule against a plant-driven `SensorlessSmo` run source is in `TestClosedSensorlessStart.cpp` (below).
- `TestClosedSpeedStep.cpp`: a speed step of 40 rad/s on the speed loop over the current loop, in double, float and IQ<24, 64>. Every speed sample is within its bound of the model. The overshoot, the 10 to 90 percent rise and the settling are within the bounds of the model's crossings.
- `TestClosedLoadStep.cpp`: the speed step with a 2 mN m load torque opposing the rotation from 0.6 s, in double, float and IQ<24, 64>. Every sample is within its bound. The dip depth and time and the return to 1 percent of the reference are within the bounds of the model's.
- `TestClosedHeavyInertia.cpp`: the rotor inertia times 20 with the speed gains of the speed step, for 5 s, in double, float and IQ<24, 64>. Every speed sample is within its bound of the model, and the model's response to a disturbance decays (the loop is stable).
- `TestClosedPositionShortWay.cpp`: a position step from 0 to 0.9 turns on the position loop (cyclic input) over the speed loop, for 1 s, in double. Every tick of the shaft angle and of the speed is within its bound of the model. The shaft takes the short way, -0.1 turns, and its final angle is within the model's residual plus the bound.
- `TestClosedSensorless.cpp`: the sensorless angle ([SensorlessSmo](Modules/Angle/SensorlessSmo.md)) at 300 rad/s mechanical on the plant
  with a rotor of 1000 times the inertia, in float, double and IQ<24, 64>. The stator voltage is held in the stator frame over each tick
  (`Pmsm::SetStationaryVoltage`), and the estimator is fed the same command. The transfer comes from the build's table. After the observer
  settles, the angle error is within 2.92e-5 turn (float), 3.11e-5 turn (IQ24) and 2.89e-5 turn (double) of the plant's angle; the bounds,
  the table's interpolation term among them, are derived in the test's header. The run's IsConverged is true at the end (its speed is
  above the floor). The uncompensated angle lags by 0.044 turn. The boundary-layer margin of
  the run is 4.3.
- `TestClosedSensorlessStart.cpp`: the sensorless start on the same plant, with a calibrated phase sense, without decoupling, in float,
  double and IQ<24, 64>: an open-loop start from rest, the handover to the observer, the join, the speed loop at 60 rad/s mechanical and a
  load step. The observer's angle after the join is within its bound on the plant's speed, every tick; the steady windows before the load
  step and after its return are within the model's settled error; the load step's transient is printed against the model's response. The
  start with a current too low to drag the rotor fails at its timeout. The checks are listed in [Handover](Modules/Angle/Handover.md#the-closed-loop-start).
  `TestClosedHoldLimit.cpp` checks the inverter's limit under the stationary hold (no false ticks on the nominal bus, and the limit seen
  on a 4 V bus).
- `TestClosedFieldWeakening.cpp`: field weakening at 620 rad/s mechanical, 1.25 times the base speed of 496 rad/s, with a 9.6 V limit, in double, float and IQ<24, 64>. Two runs.
  - (a) At the operating point. The loop starts at its equilibrium: the speed at its reference, iq zero (no load torque), id at the field weakening bound, and the dq voltages the plant needs with its resistance. Every state is set to that equilibrium (the plant's speed and d current through the builder's setters `InitialSpeed` and `InitialCurrents`, the loop's integrators through the PI's tracking, the held references, the angle histories). The run holds for 0.1 s, then steps the speed reference by 1 percent (6.2 rad/s mechanical), still in field weakening. At every tick the speed, the d and q currents, the q reference and the applied voltage are within their bounds of a linearized model of the loop (`Common/Utilities/Math/FOC/.test/ClosedLoopOperatingPoint.h`). The model's terms are the plant's linear part, held exactly over a tick, and the linear parts of the PI controllers, the decoupling and the bound. The terms it does not have are the second-order terms of the bound, the residual of the plant's and the decoupling's cross products over a tick, the Runge-Kutta error of the plant, and the rounding of each operation. The d current bound is about 0.015 A. The d current check fails for a voltage limit 0.5 percent high, which moves the d current by 0.034 A, and for a flux linkage in the loop's decoupling 1 percent high, which moves it by 0.095 A.
  - (b) From rest. The start-up reaches the limit from rest, where the speed PI saturates, so no linear model bounds it. At every tick the d reference never exceeds the bound recomputed from the loop's own speed estimate and q reference, the limit flag agrees with that recomputation, and no inverter clamp acts.

  The ellipse has no resistance (FieldWeakening.h), so the voltage stays 0.41 percent above the limit at the operating point, the stator drop it leaves out. That excess is at most 2 percent up to 1.8 times the base speed, a fact of the ellipse without resistance.

Mtpa does not apply to this set, a surface machine (Ld = Lq); field weakening does.

## Complete Examples


### Where Input Data Comes From

#### Phase Currents (Ia, Ib, Ic)

Measured by ADC through shunt resistors (inline shunt) or current sensors (ACS712, hall).

```cpp
#include <Utilities/DataTypes.h>

// Example: 12-bit ADC, Vref=3.3V, 10mOhm shunt, x20 amplifier, 1.65V offset
float AdcToAmps(uint16 adcRaw) {
    float voltage = (adcRaw / 4095.0f) * 3.3f;  // ADC → voltage
    float diff = voltage - 1.65f;                 // Remove offset (bipolar)
    return diff / (0.01f * 20.0f);                // Voltage → current [A]
    // 0.01 = shunt [Ohm], 20 = gain
}
```

If only 2 phases are measured (shunts on low-side switches):
```cpp
#include <Utilities/DataTypes.h>

float AdcToAmps(uint16 adcRaw);   // the function above

void Currents(uint16 adcA, uint16 adcB) {
    float Ia = AdcToAmps(adcA);
    float Ib = AdcToAmps(adcB);
    [[maybe_unused]] float Ic = -(Ia + Ib);  // Third current from KCL: Ia + Ib + Ic = 0
}
```

#### Electrical angle from encoder

```cpp
#include <Utilities/DataTypes.h>
#include <cmath>

// Incremental encoder (connected to timer in encoder mode)
// encoderCount — current timer counter value
// cpr — counts per revolution (for 1000 PPR encoder: 4000 in x4 mode)
// polePairs — number of motor pole pairs
// offsetCount — offset from calibration (aligning index mark with phase A)

float GetElectricalAngle(uint32 encoderCount, uint32 cpr, uint32 polePairs, int32 offsetCount) {
    int32 adjusted = (int32)(encoderCount - offsetCount);

    // Mechanical angle in turns
    float mechAngle = (float)(adjusted % (int32)cpr) / (float)cpr;

    // Electrical = mechanical × polePairs
    float elecAngle = mechAngle * polePairs;

    // Normalize to [0, 1)
    elecAngle = fmodf(elecAngle, 1.0f);
    if (elecAngle < 0) elecAngle += 1.0f;

    return elecAngle;  // [turns] — directly into ParkTransformation
}
```

```cpp
#include <Utilities/DataTypes.h>
#include <cmath>

// Absolute magnetic encoder (AS5048A, MA730, etc.) — SPI/I2C
// Returns 0..16383 (14-bit) per revolution

float GetElectricalAngleFromAbsEncoder(uint16 rawAngle, uint16 polePairs, uint16 offsetRaw) {
    uint16 adjusted = rawAngle - offsetRaw;
    float mechAngle = (float)adjusted / 16384.0f;
    float elecAngle = fmodf(mechAngle * polePairs, 1.0f);
    if (elecAngle < 0) elecAngle += 1.0f;
    return elecAngle;  // [turns]
}
```

#### Encoder Offset Calibration

On first startup you need to find `offsetCount` / `offsetRaw` — align the electrical zero
with phase A:

```cpp
#include <Utilities/Math/FOC/ParkTransformation.h>
#include <Utilities/DataTypes.h>

// The readers of the encoder and the bus: the board supplies them.
int32 ReadEncoder();
uint16 ReadSPI();
int32 offsetCount = 0;
uint16 offsetRaw = 0;

void CalibrateEncoder() {
    // 1. Apply voltage vector at angle 0 (phase A)
    //    This is Vd=amplitude, Vq=0, theta=0
    ParkTransformation<float> invPark;
    invPark.SetPark({5.0f, 0.0f, 0.0f});  // Vd=5V, Vq=0, angle=0
    invPark.ResolveInverse();
    [[maybe_unused]] ParkTransformation<float>::Axis ab = invPark.GetAxis();
    // ... write ab.alpha, ab.beta to PWM ...

    // 2. Wait 2-3 seconds for the rotor to align

    // 3. Read current encoder position — this is the offset
    offsetCount = ReadEncoder();  // For incremental
    offsetRaw   = ReadSPI();      // For absolute
}
```

#### DC Bus Voltage (Vdc)

```cpp
#include <Utilities/DataTypes.h>

// Voltage divider + ADC. Example: 24V bus, 10:1 divider, Vref=3.3V
float GetVdc(uint16 adcRaw) {
    return (adcRaw / 4095.0f) * 3.3f * 10.0f;  // [V]
}
```


---

### FOC for PMSM

Full FOC loop with position sensor (encoder/resolver).

```
               ┌──────────┐     ┌──────────┐     ┌──────┐
  Ia,Ib,Ic ───>│  Clarke  ├────>│   Park   ├────>│ PI_d │──> Vd
               │ (abc→αβ) │     │  (αβ→dq) │     └──────┘
               └──────────┘     └────┬─────┘     ┌──────┐
                    ↑                │      ────>│ PI_q │──> Vq
                    │                │           └──────┘
                    │        electricalAngle        │
                    │                │              │
               ┌──────────┐     ┌────┴─────┐     ┌──────────┐
  PWM A,B,C <──│  SVGEN   │<────│ Inv Park │<────┤ Vd, Vq   │
               │ (αβ→PWM) │     │ (dq→αβ)  │     └──────────┘
               └──────────┘     └──────────┘
```

#### PWM and Interrupt Setup

FOC code runs in an **ADC interrupt**, which is triggered by the **same PWM timer**
that generates PWM for the motor power switches.

```
PWM timer (TIM1/TIM8 on STM32, EPWM on C2000)
    │
    ├─── Channels 1,2,3 → half-bridges for phases A, B, C (complementary + deadtime)
    │
    └─── Trigger Output → ADC Start
              │
              └─── ADC EOC IRQ → FOC_ISR()
```

**Why this approach:**
- The PWM timer generates a trigger at the **center of the PWM period** (in center-aligned mode).
  At this moment all low-side switches are on, and current through shunts is stable — no noise from switching.
- Using a **separate timer** is possible, but it must be synchronized with the PWM.
  Otherwise the ADC will sample at a random point within the PWM period, and currents will be noisy.

**Choosing PWM frequency (= FOC call frequency):**
- 10-20 kHz — typical for most BLDC/PMSM
- Higher = better dynamics, but more switching losses and MCU load
- Below 8 kHz — audible motor whine

If the MCU cannot keep up, you can divide: PWM at 20 kHz, FOC on every 2nd or 4th call.

```cpp
#include <Utilities/Math/FOC/ClarkeTransformation.h>
#include <Utilities/Math/FOC/ParkTransformation.h>
#include <Utilities/Math/FOC/SpaceVectorGenerator.h>
#include <Utilities/Math/PID/Controller.h>

#include <Utilities/DataTypes.h>

// The readers and writers of the board: the ADC, the encoder timer and the PWM timer. The board supplies them.
float AdcToAmps(uint16 adcRaw);                 // the shunt example above
uint16 ADC_ReadPhaseA();
uint16 ADC_ReadPhaseB();
uint32 TIM_GetEncoderCount();
float GetElectricalAngle(uint32 encoderCount, uint32 cpr, uint32 polePairs, int32 offsetCount);   // the encoder example above
void TIM_SetDutyA(float duty);
void TIM_SetDutyB(float duty);
void TIM_SetDutyC(float duty);
const uint32 encoderCPR = 4096;
int32 encoderOffset = 0;

// ===== Motor parameters =====
const float Vdc = 24.0f;          // DC bus voltage [V] (or measure via ADC)
const uint32 POLE_PAIRS = 4;
const uint32 PWM_FREQ = 20000;    // 20 kHz

// ===== Global objects (persist between ISR calls) =====
ClarkeTransformation<float> clarke;
ParkTransformation<float> park;
ParkTransformation<float> invPark;
SpaceVectorGenerator<float> svg;

// PI controller for d-axis current: keeps Id = 0 (for SPM motors). The output is the voltage, limited to half the bus (24 V).
using CurrentPid = PID::Controller<+[] {
    return PID::Builder<float>()
        .Proportional(5.0f)              // Kp — tune: start with Ls * bandwidth
        .Integral(500.0f)                // Ki — tune: start with Rs * bandwidth
        .OutputLimits(-12.0f, 12.0f)     // Output limit [V] — no more than half-bus
        .FixedRate(PWM_FREQ);
}>;

CurrentPid pidId;

// PI controller for q-axis current: controls torque
CurrentPid pidIq;

// PI speed controller (outer loop, can be called less frequently)
using SpeedPid = PID::Controller<+[] {
    return PID::Builder<float>()
        .Proportional(0.5f)
        .Integral(10.0f)
        .OutputLimits(-3.5f, 3.5f)      // Limit = rated current [A]
        .FixedRate(PWM_FREQ / 10);      // Called every 10th time
}>;

SpeedPid pidSpeed;

float IqRef = 0;  // q-axis current reference [A] — from speed loop

// ===== ADC interrupt — called at PWM frequency =====
//
// This is the PWM timer interrupt (TIM1 on STM32) that drives the power switches.
// NOT an arbitrary timer — specifically the one that generates PWM for phases A, B, C.
//
// Currents Ia, Ib, Ic — from ADC through shunt resistors:
//   Ia = (ADC_raw - 2048) * (Vref / 4096) / (R_shunt * amplifier_gain) [A]
//
// electricalAngle — from encoder:
//   elecAngle = (encoderCount / CPR) * polePairs [turns]
//
void FOC_ISR() {
    // --- Get input data ---
    // Phase currents: ADC → amperes (see AdcToAmps above)
    float Ia = AdcToAmps(ADC_ReadPhaseA());
    float Ib = AdcToAmps(ADC_ReadPhaseB());
    float Ic = -(Ia + Ib);  // If only 2 shunts

    // Electrical angle: encoder → turns
    float electricalAngle = GetElectricalAngle(
        TIM_GetEncoderCount(), encoderCPR, POLE_PAIRS, encoderOffset
    );

    // --- 1. Measurement: abc → αβ → dq ---
    clarke.SetPhase({Ia, Ib, Ic});
    clarke.Resolve(ClarkeTransformation<float>::CurrentsMode::C3);
    auto ab = clarke.GetClarke();

    park.SetAxis({ab.alpha, ab.beta, electricalAngle});
    park.Resolve();
    auto dq = park.GetPark();
    // dq.dAxis — magnetizing current (want = 0 for SPM)
    // dq.qAxis — torque current (controlled via speed PI)

    // --- 2. Current PI controllers ---
    // IdRef = 0 for surface permanent magnets (SPM). For IPM can be < 0 (field weakening)
    // IqRef is set from the outer speed/position loop (or directly for torque control)
    //
    // reference = current setpoint [A]
    // feedback  = measured current [A] (from Park)
    // The rate is the PWM frequency of the builder (FixedRate(PWM_FREQ)).
    pidId.SetFeedback(dq.dAxis).SetReference(0.0f).Resolve();    // Id = 0 for SPM
    float Vd = pidId.Get();                                      // Output [V]

    pidIq.SetFeedback(dq.qAxis).SetReference(IqRef).Resolve();   // From speed loop [A]
    float Vq = pidIq.Get();                                      // Output [V]

    // --- 3. Actuation: dq → αβ → PWM duty cycles ---
    invPark.SetPark({Vd, Vq, electricalAngle});
    invPark.ResolveInverse();
    auto vab = invPark.GetAxis();
    // vab.alpha, vab.beta — voltages in stationary frame [V]

    // Normalize to half-bus: SVGEN expects input in approximately [-1, 1] range
    svg.Set(vab.alpha / (Vdc / 2.0f), vab.beta / (Vdc / 2.0f));
    svg.ResolveCommonMode();
    auto pwm = svg.Get();
    // pwm.phaseA/B/C — in range [-1, 1]

    // Set PWM duty cycle: convert [-1, 1] → [0, 1]
    // 0.0 = low-side switch always on, 1.0 = high-side switch always on
    // These are values for PWM timer compare register:
    //   TIM1->CCR1 = duty * TIM1->ARR
    TIM_SetDutyA((pwm.phaseA + 1.0f) * 0.5f);
    TIM_SetDutyB((pwm.phaseB + 1.0f) * 0.5f);
    TIM_SetDutyC((pwm.phaseC + 1.0f) * 0.5f);
}

// ===== Speed loop (can be called less frequently — e.g., every 10th FOC call) =====
void SpeedLoop_Update(float targetSpeedRPM, float measuredSpeedRPM) {
    pidSpeed.SetFeedback(measuredSpeedRPM).SetReference(targetSpeedRPM).Resolve();
    IqRef = pidSpeed.Get();   // Output = IqRef [A]
}
```


### V/Hz Open Loop

Simplest control — for pumps, fans, initial acceleration before switching
to sensorless FOC. **Does not require current sensors or encoder.**

Principle: voltage is proportional to frequency, angle is generated programmatically.

#### Choosing Interrupt Frequency

V/Hz is not tied to a specific PWM for current measurement (currents are not measured).
It can be called from the interrupt of the **same PWM timer** that drives the power switches.
Frequency = PWM frequency (10-20 kHz), or a divider of it.

```cpp
#include <Utilities/Math/FOC/VHzProfile.h>
#include <Utilities/Math/FOC/RampGenerator.h>
#include <Utilities/Math/FOC/SpaceVectorGenerator.h>
#include <Utilities/Math/FOC/ParkTransformation.h>

// ===== Parameters =====
#include <Utilities/DataTypes.h>

void TIM_SetDutyA(float duty);     // the PWM timer's compare registers: the board supplies them
void TIM_SetDutyB(float duty);
void TIM_SetDutyC(float duty);
float freqRef = 0.0f;              // frequency reference in pu, set from the main loop

const float Vdc = 300.0f;          // DC bus voltage [V]
const float PWM_FREQ = 10000.0f;   // 10 kHz
const float Ts = 1.0f / PWM_FREQ;  // 100 us

// ===== Objects =====
RampGenerator<float> rampGen;
VHzProfile<float> vhz;
SpaceVectorGenerator<float> svg;
ParkTransformation<float> invPark;

void VHz_Init() {
    // stepAngleMax determines the maximum angle slew rate
    // For base frequency fbase and PWM frequency fpwm:
    //   stepAngleMax = fbase / fpwm
    // Example: fbase=60Hz, fpwm=10kHz → stepAngleMax = 60/10000 = 0.006
    rampGen.stepAngleMax = 0.006f;
    rampGen.outputMin = 0.0f;
    rampGen.outputMax = 1.0f;

    // V/Hz profile: below lowFreq — boost, lowFreq..highFreq — linear, above — const
    vhz.parameters = {
        .lowFreq  = 0.15f,   // 15% of base (boost region)
        .highFreq = 0.85f,   // 85% of base (rated voltage)
        .voltMax  = 1.0f,    // Rated voltage (pu)
        .voltMin  = 0.1f     // Boost voltage at low frequency (pu)
    };
}

// ===== PWM timer interrupt (same timer that drives the switches) =====
// freqRef — frequency reference in pu (0..1), where 1.0 = base frequency
// Set from main loop (button, potentiometer, UART, etc.)
void VHz_ISR() {
    // Angle generation — rampGen increments angle on each call
    // frequency=freqRef → at freqRef=1.0 angle increases at maximum rate
    rampGen.Set(freqRef, 1.0f, 0.0f);
    rampGen.Resolve();
    float angle = rampGen.Get();  // 0..1 [turns]

    // Voltage amplitude from V/Hz profile
    vhz.Set(freqRef).Resolve();
    float Vamp = vhz.Get().voltage;  // 0..1 [pu]

    // Voltage formation: Vd=0, Vq=Vamp
    // (voltage vector perpendicular to "imaginary" flux vector)
    invPark.SetPark({0.0f, Vamp, angle});
    invPark.ResolveInverse();
    auto vab = invPark.GetAxis();

    svg.Set(vab.alpha, vab.beta);
    svg.ResolveCommonMode();
    auto pwm = svg.Get();

    // Duty cycles to PWM: [-1,1] → [0,1]
    TIM_SetDutyA((pwm.phaseA + 1.0f) * 0.5f);
    TIM_SetDutyB((pwm.phaseB + 1.0f) * 0.5f);
    TIM_SetDutyC((pwm.phaseC + 1.0f) * 0.5f);
}
```


### Sensorless FOC via SMO

FOC without position sensor — rotor angle is estimated from back-EMF
via Sliding Mode Observer. **Requires current sensors, does not require encoder.**

> Back-EMF is proportional to speed, so SMO **does not work at 0 RPM**.
> For startup use V/Hz ramp-up to ~5-10% of rated speed, then switch to SMO.

```cpp
#include <Utilities/Math/FOC/ClarkeTransformation.h>
#include <Utilities/Math/FOC/ParkTransformation.h>
#include <Utilities/Math/FOC/SpaceVectorGenerator.h>
#include <Utilities/Math/FOC/SlidingModeObserver.h>
#include <Utilities/Math/FOC/VoltageCalculator.h>
#include <Utilities/Math/FOC/SpeedCalculator.h>
#include <Utilities/Math/PID/Controller.h>

#include <Utilities/DataTypes.h>

// The readers and writers of the board. The board supplies them.
float AdcToAmps(uint16 adcRaw);                 // the shunt example above
uint16 ADC_ReadPhaseA();
uint16 ADC_ReadPhaseB();
uint16 ADC_ReadVbus();
float GetVdc(uint16 adcRaw);                    // the bus example above
void TIM_SetDutyA(float duty);
void TIM_SetDutyB(float duty);
void TIM_SetDutyC(float duty);

// ===== Motor parameters (from datasheet or measurements) =====
const float Rs = 0.4f;       // Stator resistance [Ohm] (measure with multimeter between phases / 2)
const float Ls = 0.6e-3f;    // Stator inductance [H] (measure with LCR meter between phases / 2)
const float Irated = 3.5f;   // Rated current [A] (from datasheet)
const float Vdc = 24.0f;     // DC bus voltage [V]
const uint32 PWM_FREQ = 20000;
const float Ts = 1.0f / PWM_FREQ;

// Base values for normalization (per-unit system)
const float Ibase = Irated;
const float Vbase = Vdc / sqrtf(3.0f);   // Line-to-line → phase

// ===== Objects =====
SlidingModeObserver<float> smo;
SpeedCalculator<float> speedCalc;
ClarkeTransformation<float> clarke;
ParkTransformation<float> park, invPark;
VoltageCalculator<float> voltCalc;
SpaceVectorGenerator<float> svg;

// Current PI controllers (same as FOC for PMSM example)
using SensorlessCurrentPid = PID::Controller<+[] {
    return PID::Builder<float>().Proportional(5.0f).Integral(500.0f).OutputLimits(-12.0f, 12.0f).FixedRate(PWM_FREQ);
}>;

SensorlessCurrentPid pidId;
SensorlessCurrentPid pidIq;

float IqRef = 0;  // From speed loop [A]

// Previous step duty cycles — needed by VoltageCalculator to reconstruct voltages
float lastDutyA = 0.5f, lastDutyB = 0.5f, lastDutyC = 0.5f;

void SensorlessFOC_Init() {
    // SMO: constants computed from motor parameters
    smo.constants = SlidingModeObserver<float>::ComputeConstants({
        .Rs = Rs,
        .Ls = Ls,
        .Ib = Ibase,
        .Vb = Vbase,
        .Ts = Ts
    });
    smo.Kslide = 0.1f;    // Start with 0.05-0.2, increase if angle is noisy
    smo.Kslf   = 0.05f;   // Back-EMF filter: smaller = stronger filtering, more delay

    // SpeedCalculator
    // K1 = differentiator coefficient: 1 / (baseFreq * Ts)
    //   baseFreq = (ratedRPM / 60) * polePairs
    //   Example: 3600 RPM, 4pp → baseFreq = 240 Hz → K1 = 1/(240*50e-6) = 83.3
    speedCalc.K1 = 83.3f;
    speedCalc.K2 = 0.95f;  // LPF: higher = stronger smoothing (0.9-0.99)
    speedCalc.K3 = 0.05f;  // K2 + K3 = 1.0
    speedCalc.baseSpeedRpm = 3600;
}

// ===== ADC interrupt (triggered by motor PWM timer) =====
//
// Same PWM timer that drives the power switches.
// No arguments passed — everything is read from ADC and previous duty cycles inside ISR.
//
void SensorlessFOC_ISR() {
    // --- Input data ---

    // Phase currents: ADC → amperes
    float Ia = AdcToAmps(ADC_ReadPhaseA());
    float Ib = AdcToAmps(ADC_ReadPhaseB());
    float Ic = -(Ia + Ib);

    // DC bus voltage (can measure each time or use a constant)
    float vdc = GetVdc(ADC_ReadVbus());

    // --- 1. Reconstruct αβ voltages from previous step duty cycles ---
    // VoltageCalculator computes phase voltages from modulation
    voltCalc.Set(vdc, lastDutyA, lastDutyB, lastDutyC);
    voltCalc.Resolve();
    auto volt = voltCalc.Get();

    // --- 2. Clarke: phase currents → αβ ---
    clarke.SetPhase({Ia, Ib, Ic});
    clarke.Resolve(ClarkeTransformation<float>::CurrentsMode::C3);
    auto ab = clarke.GetClarke();

    // --- 3. SMO: rotor angle estimation from back-EMF ---
    // Inputs are normalized to base values (per-unit)
    smo.Set(
        volt.alpha / Vbase,    // αβ voltage [pu]
        volt.beta  / Vbase,
        ab.alpha   / Ibase,    // αβ current [pu]
        ab.beta    / Ibase
    ).Resolve();

    float thetaNorm = smo.Get().theta;                  // Angle [0..1]
    float estAngle  = thetaNorm;                        // Angle [turns] — for Park

    // --- 4. Speed estimation ---
    speedCalc.Set(thetaNorm).Resolve();
    // speedCalc.Get().speedRpm — estimated speed [RPM]

    // --- 5. Park: αβ currents → dq (with estimated angle) ---
    park.SetAxis({ab.alpha, ab.beta, estAngle});
    park.Resolve();
    auto dq = park.GetPark();

    // --- 6. Current PI controllers ---
    float Vd = pidId.SetFeedback(dq.dAxis).SetReference(0.0f).Resolve().Get();
    float Vq = pidIq.SetFeedback(dq.qAxis).SetReference(IqRef).Resolve().Get();

    // --- 7. Inverse Park + SVGEN → duty cycles ---
    invPark.SetPark({Vd, Vq, estAngle});
    invPark.ResolveInverse();
    auto vab = invPark.GetAxis();

    svg.Set(vab.alpha / (vdc / 2.0f), vab.beta / (vdc / 2.0f));
    svg.ResolveCommonMode();
    auto pwm = svg.Get();

    // Set PWM duty cycle and save for next step
    lastDutyA = (pwm.phaseA + 1.0f) * 0.5f;
    lastDutyB = (pwm.phaseB + 1.0f) * 0.5f;
    lastDutyC = (pwm.phaseC + 1.0f) * 0.5f;

    TIM_SetDutyA(lastDutyA);
    TIM_SetDutyB(lastDutyB);
    TIM_SetDutyC(lastDutyC);
}
```


### Voltage-mode FOC (without current sensors)

Like in `ServoBLDC` — simplest FOC for positioning.
**Requires only encoder, does not require current sensors.**

Principle: position PID outputs voltage amplitude, which is entirely applied
to the q-axis (via Vd=0, Vq=amplitude). Current is not controlled — limited only by amplitude.

```cpp
#include <Utilities/Math/FOC/ParkTransformation.h>
#include <Utilities/Math/FOC/SpaceVectorGenerator.h>
#include <Utilities/Math/PID/Controller.h>

#include <Utilities/DataTypes.h>

// The reader and the writers of the board. The board supplies them.
float ReadAbsoluteEncoder();                    // degrees, 0..360
void TIM_SetDutyA(float duty);
void TIM_SetDutyB(float duty);
void TIM_SetDutyC(float duty);
float encoderOffset = 0;                        // the calibrated zero, degrees (see CalibrateEncoder above)

// ===== Parameters =====
const uint32 POLE_PAIRS = 16;    // Pole pairs
const float Vdc = 24.0f;         // DC bus voltage [V]
const uint32 ISR_FREQ = 5000;    // 5 kHz (for positioning 1-5 kHz is sufficient)

ParkTransformation<float> invPark;
SpaceVectorGenerator<float> svg;

// Position PID — output = voltage amplitude [V]
// The cyclic input 0..360°: the error takes the short way across the 0/360 crossover, so 359° → 1° is a step of +2°.
using PositionPid = PID::Controller<+[] {
    return PID::Builder<float>()
        .Proportional(5.0f)
        .Integral(0.5f)
        .Derivative(0.01f)
        .OutputLimits(-5.0f, 5.0f)      // Maximum amplitude [V] (indirectly limits current)
        .CyclicInput(0.0f, 360.0f)      // Cyclic data 0..360°
        .FixedRate(ISR_FREQ);
}>;

PositionPid positionPID;

float targetAngleDeg = 0;        // Target angle [degrees]

// ===== PWM timer interrupt (same timer that drives the switches) =====
// Frequency: 1-5 kHz is sufficient, since position loop bandwidth
// is typically 10-100 Hz (limited by mechanical inertia).
void VoltageFOC_ISR() {
    // --- Electrical angle ---
    // Example: absolute magnetic encoder (AS5048A) returns 0..360°
    float mechAngleDeg = ReadAbsoluteEncoder();  // 0..360 [degrees]
    float mechAngleTurns = (mechAngleDeg - encoderOffset) / 360.0f;
    float elecAngle = mechAngleTurns * POLE_PAIRS;
    // elecAngle [turns] — electrical angle for Park

    // --- Position PID → voltage amplitude ---
    // The cyclic input handles the 0°/360° crossover
    positionPID.SetFeedback(mechAngleDeg).SetReference(targetAngleDeg).Resolve();   // Current and target angle [degrees]
    float amplitude = positionPID.Get();
    // amplitude [V] — sign determines direction: + = forward, - = reverse

    // --- Inverse Park: all amplitude on q-axis ---
    // Vd=0 (no unnecessary flux), Vq=amplitude (torque)
    // No +90° shift needed — Park does this automatically:
    //   when Vd=0 and Vq=amplitude, voltage is perpendicular to rotor flux
    invPark.SetPark({0.0f, amplitude, elecAngle});
    invPark.ResolveInverse();
    auto ab = invPark.GetAxis();

    // --- SVPWM → duty cycles ---
    svg.Set(ab.alpha / (Vdc / 2.0f), ab.beta / (Vdc / 2.0f));
    svg.ResolveCommonMode();
    auto pwm = svg.Get();

    // Duty cycle: [-1,1] → [0,1]
    TIM_SetDutyA((pwm.phaseA + 1.0f) * 0.5f);
    TIM_SetDutyB((pwm.phaseB + 1.0f) * 0.5f);
    TIM_SetDutyC((pwm.phaseC + 1.0f) * 0.5f);
}

// Set target angle from main loop (main loop, UART, CAN, ...):
void SetTargetAngle(float degrees) {
    targetAngleDeg = degrees;  // 0..360
}
```