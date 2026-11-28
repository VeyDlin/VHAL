# MedianFilter

The median of the last `Count` samples, for an odd `Count`.

```cpp
#include <Utilities/Math/Filter/MedianFilter.h>
```

```cpp
MedianFilter<float, 5> median;
float output = median.Process(input);     // the median of the last five samples

median.Reset(2.0f);                       // fills the window with a value
```

| Member | Description |
|---|---|
| `T Process(T input)` | The median of the window after the new sample. |
| `void Reset(T value)` | Fills the window with `value`. |

`Count` must be odd: an even count would need the mean of two middle values, which is another block (`the median needs an odd count`). `Count` may be 1.

## Method

The window keeps the samples in arrival order and in sorted order. A new sample removes the oldest from the sorted window by a linear search and a shift, and is inserted from the top by a shift. Each sample costs O(Count), which is cheaper than a heap for Count up to about 15. The window starts at zero, so the first `Count - 1` outputs are biased toward zero.

## Accuracy

`TestMedianFilter` compares every output with a sorted copy of the window, over 10 000 pseudo-random samples, for Count 1, 3, 5, 7 and 15, in float and IQ<16>. The comparison is exact: the ordering of both types is exact. A spike of 100 in a window of five does not reach the output.

## Size

Median of five, float: 140 bytes of text and 44 of RAM on Cortex-M4, 952 bytes and 44 on Cortex-M0+. IQ<24>, five samples: 128 and 44 on M4, 416 and 44 on M0+ (`Filter/.test/size/Size.cmake`, cases 6 and 11).
