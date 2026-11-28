# MovingAverage

The mean of the last `Count` samples.

```cpp
#include <Utilities/Math/Filter/MovingAverage.h>
```

```cpp
MovingAverage<IQ<16>, 8> average;
IQ<16> output = average.Process(input);

MovingAverage<float, 8> floatAverage;
float mean = floatAverage.Process(sample);
```

| Member | Description |
|---|---|
| `T Process(T input)` | The mean of the window after the new sample. The window starts at zero. |

## Method

For an IQ type the running sum `sum += x[n] - x[n-Count]` is an int64 of raw values, which is exact, and the output is the raw mean rounded to the nearest raw value (ties away from zero) and saturated.

For a floating-point type the running sum is of that type. It is recomputed from the window each time the ring wraps (once per `Count` samples), so between two recomputations it takes at most `Count` roundings, and the drift does not accumulate. The expected worst drift between two recomputations is at most `Count` roundings of half an ulp of the sum, which for Count = 8 and sums below 8 is 8 x 4.8e-7 in the sum, or about 4.8e-7 in the mean.

## Accuracy

`TestMovingAverage` checks IQ<16> output against the exact mean of the raw window for Count 2, 8 and 64 over 5000 samples (exact in every sample). For float Count = 8 over 10^6 samples, the drift against a recomputed window is at most 1e-5; the measured worst drift is 1.5e-7 (1e4 samples: 7e-8, 1e5 samples: 1.2e-7).

## Size

Moving average of 8, float: 84 bytes of text and 40 bytes of RAM on Cortex-M4; 2360 bytes on M0+ (soft float). IQ<24>, 8 samples: 188 bytes and 52 bytes of RAM on M4; 312 bytes on M0+ (`Filter/.test/size/Size.cmake`, cases 7 and 8).
