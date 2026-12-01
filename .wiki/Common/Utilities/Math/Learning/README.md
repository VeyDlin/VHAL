# Learning

The learning blocks of the math library. A block of this folder produces a value from its inputs and changes its own parameters from a
feedback signal.

- [RadialBasisNetwork](RadialBasisNetwork.md): a Gaussian radial-basis feedforward on a grid of centres, one or two axes, for a value
  that a controller takes through `SetFeedforward`.

The include of every block of the folder is its own header, for example:

```cpp
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Feedforward = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f);
}>;

Feedforward feedforward;
```

## Sources

- D. S. Broomhead and David Lowe, "Multivariable Functional Interpolation and Adaptive Networks", Complex Systems 2 (1988), 321-355:
  the interpolating form, section 2, eq. (2.2), and the Gaussian radial function, section 3.
