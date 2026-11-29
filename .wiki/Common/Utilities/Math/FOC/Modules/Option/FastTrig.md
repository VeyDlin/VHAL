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
(`-mfpu=fpv4-sp-d16 -mfloat-abi=hard`, `-Os`), the smallest loop in float costs 4632 bytes of text with `std::sin` and 828 bytes
with `FastTrig` (the IQ<24, 64> loop costs 976 bytes, the same arithmetic without any float trigonometry). The table is in the FOC size test (`.test/size/Size.cmake`).
