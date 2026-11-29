# LibraryTrig

An option for the float path of the loop: the sine and cosine of `float` are those of the C library (`std::sin` and `std::cos`)
instead of the sine and cosine of [Math/Trig.h](../../../Trig.md), which the float loop takes by default.
Header: `Common/Utilities/Math/FOC/Modules/Option/LibraryTrig.h`.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using Smallest = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).LibraryTrig().VoltageMode().SinePwm();
}>;
```

## Method

- `LibraryTrig()`: the float path calls the library sine and cosine. It may be given once. It needs a loop whose number type is `float`
  exactly: a `double` loop always takes the library, and an IQ loop takes its table, so both are refused
  (`FOC: LibraryTrig needs a float loop`).

## Cost

Measured on a Cortex-M4 with the hard FPU (`-mfpu=fpv4-sp-d16 -mfloat-abi=hard`, `-Os`), the smallest loop in float is 840 bytes of text
with the default sine and cosine, and 4628 bytes with `LibraryTrig`: the library sine and cosine pull in its argument reduction. On a
Cortex-M0+ the two are 4748 and 9016 bytes. The RAM of each loop is 36 bytes. The table is in the FOC size test
(`.test/size/Size.cmake`).
