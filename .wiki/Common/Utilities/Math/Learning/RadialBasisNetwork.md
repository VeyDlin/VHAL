# RadialBasisNetwork

A radial-basis-function network: its value is the sum of weighted Gaussian basis functions on a grid of centres. The output is a
feedforward value, for example the value that a `PID::Controller` takes through `SetFeedforward`.

The header is `Utilities/Math/Learning/RadialBasisNetwork.h`. The number type is `float` or `double`, given once in the builder.

## Equations

A centre `c_i` of an axis with `n` centres from `low` to `high` is `c_i = low + i (high - low) / (n - 1)`, for `i` from 0 to `n - 1`.
Its basis function, with width `s`, is

    phi_i(x) = exp(-(x - c_i)^2 / (2 s^2))

The width `s` is the spacing of the axis, `(high - low) / (n - 1)`, unless `Width` gives it. The Gaussian is the form that Broomhead and
Lowe (1988, section 3) choose for the radial function, with its scale set by the width. The output is the weighted sum

    f(x) = sum_i w_i phi_i(x)

with the sum over the centres of the grid. With two axes, a basis function is the product of the two axes' basis functions,
`phi_ij(x, y) = phi_i(x) phi_j(y)`, and the weight of the pair `(i, j)` is at index `i * countY + j`.

The interpolating form of the network, `s(x) = sum_j lambda_j phi(||x - y_j||)`, is Broomhead and Lowe (1988), section 2, eq. (2.2).

The input is clamped to the interval of the grid before the basis functions are evaluated. An input beyond the grid has the output of
the nearest edge.

The exponential is `ConstexprMath::Exponential`, so no library call runs at run time. Its relative error is 1e-6 for `float` and 1e-14
for `double` (`ConstexprMath.h`).

## One axis, four centres, float

The smallest configuration: four centres on `[-1, 1]`, the output only and no learning.

```cpp
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Smallest = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f);
}>;

Smallest network;
```

## One axis, eight centres, double, with the width and the weights

The width replaces the spacing for every basis function. `Weights` gives the initial value of every weight.

```cpp
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Wide = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<double>()
		.Centres(8, -3.5, 3.5)
		.Width(0.75)
		.Weights(0.0);
}>;

Wide network;
```

## Two axes, a tensor grid

```cpp
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Grid = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(3, 3, -1.0f, 1.0f, -1.0f, 1.0f);
}>;

Grid network;
```

## Use, once per tick

`Update` evaluates the basis functions at the input and stores the output. `Output` returns the value of the last `Update`. A network
with one axis takes one input, and a network with two axes takes two.

```cpp
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Smallest = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f);
}>;

Smallest network;

float feedforwardValue(float reference) {
	network.Update(reference);
	return network.Output();
}
```

## Setters

`SetWeight(index, value)` sets one weight and returns a `ResultStatus`. A refused value keeps the old weight:

- `invalidParameter`: the index is beyond the grid, or the value is not finite;
- `outOfRange`: the value does not fit the number type.

```cpp
#include <Utilities/Math/Learning/RadialBasisNetwork.h>
#include <Utilities/Result/ResultStatus.h>

using Smallest = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f);
}>;

Smallest network;

ResultStatus setWeightOfCentre(float value) {
	return network.SetWeight(2, value);
}
```

## Builder rules

Each message starts with `Learning: `, and names the module that breaks a rule:

- `Centres` is given once, and it needs at least two centres on each axis;
- a centre is finite, fits the number type, and the high centre is above the low one;
- `Width` is given once, is finite, fits the number type, and is above zero;
- `Weights` is given once, and its value is finite and fits the number type;
- a network without `Centres` is refused.
