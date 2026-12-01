# Range

A closed interval of values with a minimum and a maximum. A block with output or integrator limits holds one of these. The block's own setters check that the minimum is not above the maximum before they store it.

```cpp
#include <Utilities/Math/Signal/Range.h>
```

`Signal::Range<Type>` is a struct of two fields of the number type, both zero by default:

```cpp
#include <Utilities/Math/Signal/Range.h>

float Clamp(float value) {
	Signal::Range<float> limits{ -1.0f, 1.0f };
	if (value < limits.minimum) {
		return limits.minimum;
	}
	if (value > limits.maximum) {
		return limits.maximum;
	}
	return value;
}
```

- `minimum`: the lower bound of the interval.
- `maximum`: the upper bound of the interval.

The header has no functions and no checks. The `PID` controller names this type `PID::Range`, an alias of `Signal::Range`, so `PID::Range<float>` and `Signal::Range<float>` are one type.

## Size

The type has no code. It takes two values of the number type wherever it is held.
