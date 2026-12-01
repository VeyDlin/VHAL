# Setters

The run-time setters of the control blocks: the types a setter takes, the check that a value fits the number type, the conversion of a checked value, and the state of a freezable loop. The PID controller uses them, and every block with setters takes them from this header.

```cpp
#include <Utilities/Math/Setters.h>
```

The header is in namespace `Setters`. The PID controller names the same entities as `PID::SetterValue`, `PID::ValueFits`, `PID::ToNumber` and `PID::FreezeState`, which are aliases.

## SetterValue

`Setters::SetterValue<F, Type>` is the concept of a value a setter takes for a number type `Type`. A value of the number type is always taken. A float is taken by every setter. A double is taken only when the number type is not an IQ type: a double is not a run-time value on an IQ path.

```cpp
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Setters.h>

static_assert(Setters::SetterValue<float, iq24>);
static_assert(Setters::SetterValue<iq24, iq24>);
static_assert(!Setters::SetterValue<double, iq24>);
static_assert(Setters::SetterValue<double, float>);
```

## ValueFits

`Setters::ValueFits<Type>(value)` is true when a value fits the number type. A value of the number type always fits. A floating-point value fits when its magnitude is at most the largest magnitude of the type (`NumberRange`), which is 128 for an iq24.

```cpp
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Setters.h>

bool Accepts(float value) {
	return Setters::ValueFits<iq24>(value);
}

static_assert(Setters::ValueFits<iq24>(-128.0f));
static_assert(!Setters::ValueFits<iq24>(129.0f));
```

## ToNumber

`Setters::ToNumber<Type>(value)` converts a checked value to the number type. A floating-point value is converted with the rounding of `RealFrom`: an IQ takes the nearest raw value. The caller checks the value with `ValueFits` first, so the conversion never saturates a value that was refused.

```cpp
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Setters.h>

iq24 Convert(float value) {
	if (!Setters::ValueFits<iq24>(value)) {
		return iq24(0.0f);
	}
	return Setters::ToNumber<iq24>(value);
}
```

## FreezeState

`Setters::FreezeState` is the state of a freezable loop: a frozen loop keeps its output and its state until it is thawed. It has one field, `frozen`, false by default.

```cpp
#include <Utilities/Math/Setters.h>

Setters::FreezeState Frozen() {
	Setters::FreezeState state;
	state.frozen = true;
	return state;
}
```

## Size

The header has no code of its own. `FreezeState` is one `bool` where it is held, and the functions are inlined at each call.
