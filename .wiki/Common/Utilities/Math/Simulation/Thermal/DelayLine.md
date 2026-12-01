# DelayLine

The transport delay of the thermal block. The class is [Signal::DelayLine](../../Signal/DelayLine.md), which takes a float, a double or an IQ. `Simulation::DelayLine` is an alias of it, so a Simulation user spells the same type under its old name.

```cpp
#include <Utilities/Math/Simulation/Thermal/DelayLine.h>

void Run() {
	Simulation::DelayLine<double, 8> line;
	line.Push(1.5);
	const double last = line.Delayed(1);
}
```

The members, `Push` and `Delayed`, are described on the shared page.
