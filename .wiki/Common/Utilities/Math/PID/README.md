# PID

A PID controller whose modules are chosen at compile time. The configuration is a builder chain; a module that is not in the chain has no
code, no field and no setter in the image.

| Page | Contents |
|------|----------|
| [Controller](Controller.md) | The controller: `Resolve`, the run-time setters, events and reset |
| [Builder](Builder.md) | The builder: every module with its equation and its rule |
| [GainTable](GainTable.md) | The gain schedule rows |
| [Cascade](Cascade.md) | Outer and inner levels at different rates |

## Smallest controller

```cpp
#include <Utilities/Math/PID/Controller.h>

using SpeedPi = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(0.5f)
		.Integral(10.0f)
		.FixedRate(1000);
}>;

SpeedPi speed;

float SpeedStep(float feedback, float reference) {
	speed.SetFeedback(feedback).SetReference(reference).Resolve();
	return speed.Get();
}
```

`PID::Controller<Make>` takes a function that returns the builder. The builder's type is the set of its modules, so the controller type
is fixed by the chain. The number type is given once, to `PID::Builder<Type>`; `Type` is `float`, `double` or an `IQ<Q>`.

## Module order

The modules of a chain may come in any order: the same modules give the same controller. The rules between modules (a module that needs
another one, two modules that exclude each other) are checked on the finished chain, and each message names the module that is missing:

```
PID: DeadZone needs CyclicInput(min, max)
```

## Number types

| Type | Notes |
|------|-------|
| `float`, `double` | Floating point. A float literal of a builder method is converted by `RealFrom`. |
| `IQ<Q>` | Fixed point. A cyclic range must fit the type: `iq24` holds magnitudes up to 128, so a range to 360 is refused. |

Builder methods take a `float` or a `double` (converted to the number type); an `IQ` takes a `float` only.

The run-time setters (`SetIntegral`, `SetDerivative`, `SetBackCalculation`, `SetScheduleValue`, `CheckIntegral` and `CheckDerivative`, and the setters of the FOC loops) follow the same rule. A float, or the number type itself, is taken by every controller. A `double` is taken only by a `float` or `double` controller, where it is checked against the range of the type. On an `IQ` controller a `double` does not compile (it is refused at the setter's `requires` clause), and the setter takes a `float` or the `IQ` value. Pass `static_cast<float>` of a run-time double, or the value as a float literal.

An IQ step sums its terms in a 64-bit raw value of the same scale, so a term beyond the range of the type does not saturate before the
sum is complete: the sum saturates once, at the output, and the output limits then clamp it as they always do. Each wide term (P, D and
I) is clamped to +-2^(62 - 2Q) in real units, which is about +-16384 for `iq24`. That lies far outside the range of the type (+-128), so
the clamp changes a term only beyond it. A sum is wrong only when a term beyond the bound is brought back into the range by an opposing
term; a float or double is not clamped and has no such limit.

The error, the reference minus the feedback, is formed in the same wide value. Two in-range operands whose difference is beyond the
range of the type (a reference of 100 and a feedback of -50 in `iq24`) give the right output, not a difference saturated to 128. The
error is a difference of two 32-bit raw values, so its P and I products are exact (`WideScaleExact`). A difference of two errors, up to
2^34 raw, is not clamped before its product: the products of the derivative's change, of the velocity form's first difference and of its
second difference, and of a setpoint-weighted error, are exact (`WideScaleSplit`), and each product is rounded once, to nearest. A
velocity (incremental) controller keeps its error history and its change in the wide value, so an error beyond the range is not
saturated there; its output is narrowed once, at the end.

The integrator and the tracked error (`GetLastError`) are stored in the number type. The integrator's default limit is therefore the
range of the number type: an integrator beyond it holds the largest value of the type, and `GetLastError` of an error beyond the range
reads the saturated value. Set `IntegratorLimits` for a smaller limit.

`GetIntegral()` returns the integrator after the last update, in the number type, and only a controller with an integral term has it. A clamp of the integrator leaves it exactly at its limit, so a caller can tell that the limit acted.

## Cost

The table is measured with `vhal_size` (the test `PID.size.Size`), at `-Os`, as the controller's text and its RAM (the controller object)
minus a program that has no controller. Cortex-M4 is built with its single-precision FPU (`-mfpu=fpv4-sp-d16 -mfloat-abi=hard`), the
part as it is used.

| Configuration | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---------------|--------:|-------:|---------:|--------:|
| Smallest PI, `FixedRate` | 76 | 28 | 3280 | 28 |
| PI with integrator limit, output limits and output rate limit | 204 | 40 | 3932 | 40 |
| Largest configuration: every module, variable rate | 1692 | 152 | 6400 | 152 |
| IQ PI (`iq24`), `FixedRate` | 432 | 28 | 3148 | 28 |

Each row is a configuration, not a module: a module's cost is the difference between two rows that differ by that module.

The constructor and `UpdateHolds` of the controller are `constexpr`. When every call of the constructor is a constant expression, a
controller of global scope is constant-initialized: it is placed in `.data`, and no start-up initializer is linked for it. The smallest
PI, the PI with limits and the IQ PI are of this kind. The largest row is not: its constructor calls `FilterCoefficientsAt` (the derivative
filter), which is not `constexpr`, and `UpdateHolds` calls `HoldSamples` (the held events), a plain
static function. A configuration of this kind keeps its start-up initializer, 216 bytes of text on M4 for the largest row, and its
`.init_array` entry.

The RAM column is the controller object (28 bytes for the smallest PI), whose initial values are stored in flash and copied to RAM by the
start-up code. A configuration with a start-up initializer has one `.init_array` entry more, the address of that initializer. The size
tool's data column counts that entry, so the RAM column of such a row includes 4 bytes for it (the largest row's 152 is 148 for the
controller and 4 for the entry).

The smallest row is a float controller. Its wide forms are the identity for a float (`Bounded` returns its value, and `ProductOfExact` is
the product), so the 76 bytes of text on M4 hold no clamp and no wide product.

The IQ PI row is 432 bytes of text on M4 and 3148 on M0+. Its integral and proportional products are `ProductOfExact`, which is
`WideScaleExact`. `WideScaleSplit` is used only by `ProductOfWide`, for the
derivative, velocity and setpoint-weighted products, which this row does not configure. A velocity (incremental) controller of an IQ type
keeps its error history in 64 bits: 8 bytes more RAM per controller than a 32-bit history (not in the table).

The largest float row is 1692 bytes of text on M4 and 6400 on M0+. In that configuration `SizeRun` calls `SetSamplingFrequency(1000)`.
That setter is split into `CheckSamplingFrequency` and the apply step, so a refused rate is returned before anything is set. The check
costs about 68 bytes (M4) and 100 bytes (M0+). The rest of the row, the apply and the other calls of `SizeRun`, is 52 bytes (M4) and 64 bytes (M0+)
below the base (measured by building the row without the check); that part is not split further. The check is the cost of returning a
refused rate before anything is set.
