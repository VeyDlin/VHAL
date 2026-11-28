# MedianFilter

The median of the last `Count` samples, for an odd `Count`.

```cpp
#include <Utilities/Math/Filter/MedianFilter.h>
```

```cpp
#include <Utilities/Math/Filter/MedianFilter.h>

float Smooth(float input) {
	MedianFilter<float, 5> median;
	median.Reset(2.0f);                 // fills the window with a value
	return median.Process(input);       // the median of the last five samples
}
```

| Member | Description |
|---|---|
| `T Process(T input)` | The median of the window after the new sample. |
| `void Reset(T value)` | Fills the window with `value`. |

`Count` must be odd: an even count would need the mean of two middle values, which is another block (`the median needs an odd count`). `Count` may be 1.

## Method

The window keeps each sample in its slot of a ring, in arrival order, and a list of the slots in ascending order of their values. A new sample removes the oldest slot from the list by a linear search and a shift, and is inserted from the top by a shift. The output is the value of the middle slot of the list. Each sample costs O(Count), which is cheaper than a heap for Count up to about 15. The window starts at zero, so the first `Count - 1` outputs are biased toward zero.

A NaN sorts above every number, so a NaN leaves the window like any other sample and the list stays in one order. The median is a NaN when more than (Count - 1) / 2 samples of the window are NaN, and a finite number otherwise.

## Accuracy

`TestMedianFilter` compares every output with a sorted copy of the window, over 10 000 pseudo-random samples, for Count 1, 3, 5, 7 and 15, in float and IQ<16>. The comparison is exact: the ordering of both types is exact. A spike of 100 in a window of five does not reach the output.

For NaN, the test has two checks. A window of three fed with a NaN, then 1, 2, 3 and 4 has the medians 0, 1, 2, 2 and 3 (hand-computed). A window of seven, with every fifth input a NaN, is compared with a sorted reference over 10 000 samples.

## Size

Median of five, float: 176 bytes of text and 44 of RAM on Cortex-M4, 1024 bytes and 44 on Cortex-M0+. IQ<24>, five samples: 128 and 44 on M4, 412 and 44 on M0+. Median of three, float: 200 bytes and 28 of RAM on M4, 1048 bytes on M0+. Median of fifteen, float: 176 bytes and 124 of RAM on M4, 1024 bytes on M0+ (`Filter/.test/size/Size.cmake`, cases 6, 11, 17 and 18). The insertion loop carries `#pragma GCC unroll 1`: without it the compiler peeled that loop for a window of three and repeated the NaN checks of each step, which cost 40 bytes of text on M4.
