# SquareRoot

The square root of a `float` or `double` without the C library. Header: `Common/Utilities/Math/SquareRoot.h`.

```cpp
#include <Utilities/Math/SquareRoot.h>

float Magnitude(float x, float y) {
	return SquareRoot(x * x + y * y);
}
```

## Why

`std::sqrt` sets `errno` for a negative input, so a program that calls it links `errno` and the stdio state of the library. The
functions here do not, and their image cost is the instruction only.

## Targets

| Target | `float` | `double` |
|---|---|---|
| Arm with a single-precision FPU (`__ARM_FP` bit 2) | `vsqrt.f32` | software |
| Arm with a double-precision FPU (`__ARM_FP` bit 3) | `vsqrt.f32` | `vsqrt.f64` |
| RISC-V with F (`__riscv_flen` 32 or more) or D (64) | `fsqrt.s` | `fsqrt.d` |
| host (x86) | `std::sqrt` | `std::sqrt` |
| any other target | software | software |

The software form is bit-level: the input's exponent is halved, the mantissa of the root is found by four Newton steps from a
linear start, and the result is scaled by a power of two. It is within one ulp of the correctly rounded root.

## Constant expressions

`SquareRoot` is a constant expression. A constant evaluation takes the software form on every target, since an instruction or the C
library cannot run at compile time; a run-time call takes the target's form from the table. The same value is within one ulp of the
correctly rounded root either way.

## Results

- A zero input gives zero with its sign; infinity gives infinity; NaN gives NaN.
- A negative input gives NaN.
- Denormal inputs are scaled and give the root of the denormal.

## Image cost

The Cortex-M4 float loops with the hardware path carry no `errno` and no `_impure_data`. A Cortex-M0+ float uses the software form,
which needs no library state either.
