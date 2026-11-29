# FastTrig

An option for the float path of the modulator: `FastSin` and `FastCos` of `IQMath/FastTrig.h` replace `std::sin` and `std::cos`.
Header: `Common/Utilities/Math/FOC/Modules/Option/FastTrig.h`.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using Smallest = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).FastTrig().VoltageMode().SinePwm();
}>;
```

## Method

- `FastTrig()`: selects the fast path. It may be given once. It needs a loop whose number type is `float` exactly: a `double` loop
  and an IQ loop are refused (`FOC: FastTrig needs a float loop`), because they use the library sine.

## Cost

The library sine and cosine of float pull in the argument reduction of the library. Measured on a Cortex-M4 with the hard FPU
(`-mfpu=fpv4-sp-d16 -mfloat-abi=hard`, `-Os`), the text over the empty program (456 bytes) is 4628 bytes for the smallest loop in float
with `std::sin`, 824 bytes with `FastTrig`, and 812 bytes for the smallest loop in `IQ<24, 64>`, which has no float trigonometry.
The RAM of each loop is 36 bytes. The table is in the FOC size test (`.test/size/Size.cmake`).
