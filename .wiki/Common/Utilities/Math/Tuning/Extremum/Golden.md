# GoldenSearch

A non-blocking golden-section search for the maximum of a measured objective on a bracket. The caller asks for a point, applies it, measures the objective and reports it. Each report makes at most one decision, so a control tick does a bounded amount of work.

```cpp
#include <Utilities/Math/Tuning/Extremum/Golden.h>
```

## Method

The two interior probes sit at the ratio 1/phi = 0.6180339887 of the bracket, and each decision keeps the part of the bracket that holds the larger value. The probe that is kept is reused, so one new point is measured per decision, and the bracket width is multiplied by 1/phi = 0.618034 at each decision (Brent (1973), Algorithms for Minimization without Derivatives, chapter 5, section 4, eq. (4.1)).

The search stops when the bracket is no wider than the tolerance. It also stops when the two interior probes meet, which can happen when the tolerance is below the float resolution, and when the ties in a row reach `MaxTies`.

A tie is a difference between the two interior values that is within `NoiseMargin`. A tie keeps the side of the last improvement, so a flat objective with noise does not move the bracket in a random direction. Each tie counts; a value that is clearly different resets the count.

With `Parabolic`, the best measured point and its two neighbours among the bracket's measured points give a parabola. Its vertex, by the formula of Brent (1973), chapter 5, section 4, eqs. (4.3) to (4.5), replaces the best point when it lies between the two neighbours. Otherwise the best point is kept. The vertex is formed by the helper `Tuning::ParabolicVertex` in `Extremum/Parabola.h`, which the search includes only when `Parabolic` is named.

The objective is maximised. A minimum is found by reporting its negative.

## Configuration

The configuration is a captureless lambda that returns a `GoldenSearchBuilder`. Each call of the builder is given once.

Smallest:

```cpp
#include <Utilities/Math/Tuning/Extremum/Golden.h>

using Search = Tuning::GoldenSearch<+[] {
	return Tuning::GoldenSearchBuilder<float>()
		.Bracket(0.0f, 1.0f)
		.Tolerance(0.01f);
}>;
```

Turns on: the bracket and the tolerance. No tie margin and no vertex.

Largest:

```cpp
#include <Utilities/Math/Tuning/Extremum/Golden.h>

using SearchFull = Tuning::GoldenSearch<+[] {
	return Tuning::GoldenSearchBuilder<float>()
		.Bracket(0.0f, 1.0f)
		.Tolerance(0.01f)
		.NoiseMargin(0.002f)
		.MaxTies(4)
		.Parabolic();
}>;
```

Turns on: the noise margin (differences inside it are ties), the tie count that ends a flat objective, and the parabolic vertex.

| Call | Meaning |
|---|---|
| `Bracket(low, high)` | The interval that holds the maximum. `low` must be below `high`. Required. |
| `Tolerance(width)` | The bracket width at which the search stops. Positive, and below the bracket width. Required. |
| `NoiseMargin(margin)` | Differences up to this value are ties. Not negative. Default: zero, so only equal values tie. |
| `MaxTies(ties)` | The ties in a row that end the search. At least one. Default: 8. |
| `Parabolic()` | The best point is replaced by the parabolic vertex when the vertex lies between its neighbours. |

A call given twice, and a configuration without a bracket or a tolerance, are refused at compile time.

## Use

Each tick, the caller asks for the point, applies it, measures the objective and reports it.

```cpp
#include <Utilities/Math/Tuning/Extremum/Golden.h>

using Search = Tuning::GoldenSearch<+[] {
	return Tuning::GoldenSearchBuilder<float>()
		.Bracket(0.0f, 1.0f)
		.Tolerance(0.01f);
}>;

// The objective measured at the point of the previous tick goes in first, and the point of this tick comes out. On the first tick there is
// no requested point yet, so the report is refused and the search does not move.
float TickOfSearch(Search& search, float measured) {
	search.Report(measured);
	return search.Request();
}
```

`Request()` returns the point to apply. The same point is returned until it is reported. After the stop it returns the best point.

`Report(value)` takes the objective measured at the requested point and returns `ResultStatus`. A value that is not finite, or a report without a request, is refused with `invalidParameter`, and the search does not move.

```cpp
#include <Utilities/Math/Tuning/Extremum/Golden.h>
#include <Utilities/Result/ResultStatus.h>
#include <limits>

bool RefusesNonFinite() {
	using Search = Tuning::GoldenSearch<+[] {
		return Tuning::GoldenSearchBuilder<float>()
			.Bracket(0.0f, 1.0f)
			.Tolerance(0.01f);
	}>;

	Search search;
	const float point = search.Request();
	const bool refused = search.Report(std::numeric_limits<float>::quiet_NaN()) == ResultStatus::invalidParameter;
	return refused && search.Request() == point;
}
```

`Done()` is true once the search has stopped. `Width()` is the width of the bracket at the moment, which the decisions multiply by 1/phi each time.

```cpp
#include <Utilities/Math/Tuning/Extremum/Golden.h>

float ObjectiveAt(float point) {
	return -(point - 0.3f) * (point - 0.3f);
}

float RunToStop() {
	using Search = Tuning::GoldenSearch<+[] {
		return Tuning::GoldenSearchBuilder<float>()
			.Bracket(0.0f, 1.0f)
			.Tolerance(0.01f);
	}>;

	Search search;
	while (!search.Done()) {
		const float point = search.Request();
		search.Report(ObjectiveAt(point));
	}
	return search.Width();
}
```

`Best()` returns the best point once `Done()` is true. Calling it before the stop is a failed assertion.

```cpp
#include <Utilities/Math/Tuning/Extremum/Golden.h>

float FindPeak() {
	using Search = Tuning::GoldenSearch<+[] {
		return Tuning::GoldenSearchBuilder<float>()
			.Bracket(0.0f, 1.0f)
			.Tolerance(0.01f)
			.Parabolic();
	}>;

	Search search;
	while (!search.Done()) {
		const float point = search.Request();
		search.Report(-(point - 0.3f) * (point - 0.3f));
	}
	return search.Best();
}
```

## Accuracy

For a unimodal objective the maximum stays inside the bracket, so once `Done()` is true the best point is within the final width of the maximum. Without `Parabolic`, that is the bound. With `Parabolic` on an exact quadratic, the vertex is exact up to the rounding of the measured values.

The width after `N` decisions is `(1/phi)^N` times the bracket width, within the rounding of the arithmetic.

## Size

A search with the bracket and the tolerance only is the smallest configuration. The noise margin, the tie count and the vertex each add code only when named. The rows are in the module's size table for Cortex-M4 and Cortex-M0+.
