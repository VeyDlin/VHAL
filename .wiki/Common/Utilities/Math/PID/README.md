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

## Cost

The table is measured with `vhal_size` (the test `PID.size.Size`), at `-Os`, as the controller's text and its RAM (the controller object)
minus a program that has no controller. Cortex-M4 is built without the floating-point unit flags of the test frame, so its float rows
include the soft-float library calls. With the hard-FPU flags (`-mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard`), measured by a probe at
`-Os` against the same baseline, the smallest PI costs 120 bytes of text and 32 of RAM, and the largest configuration 1428 bytes of text
and 152 of RAM.

| Configuration | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---------------|--------:|-------:|---------:|--------:|
| Smallest PI, `FixedRate` | 1088 | 32 | 3324 | 32 |
| PI with integrator limit, output limits and output rate limit | 1476 | 44 | 4008 | 44 |
| Largest configuration: every module, variable rate | 3104 | 152 | 6148 | 152 |
| IQ PI (`iq24`), `FixedRate` | 1656 | 32 | 3164 | 32 |

Each row is a configuration, not a module: a module's cost is the difference between two rows that differ by that module.
