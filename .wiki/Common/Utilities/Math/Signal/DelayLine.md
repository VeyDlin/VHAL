# DelayLine

A transport delay on the control step. `Push` stores the value of one control period, and `Delayed(depth)` returns the value pushed `depth - 1` pushes before the last one, so `Delayed(1)` is the last value pushed. The buffer is a fixed array of `Capacity` values, so no memory is allocated. The depth is from 1 to `Capacity`. Before a value has been pushed that far back, the value is zero.

The type takes a `RealType`: a float, a double or an IQ. The values are copied, so an IQ line holds raw values of its scale.

The line is separate from the library's `RingBuffer` (`Utilities/Buffer/RingBuffer.h`). A ring buffer is a queue: its values are read in order and consumed, and a read at an offset behind the last push is not part of it. The delay needs that read on every period, and it needs no policy and no 16-bit size limit, so it is a small class of its own.

The [FirstOrderThermal](../Simulation/Thermal/FirstOrderThermal.md) block holds one of these, with the `Depth` of the block as its capacity. The name `Simulation::DelayLine` is an alias of this type.

## Push

```cpp
#include <Utilities/Math/Signal/DelayLine.h>

void Run() {
	Signal::DelayLine<double, 8> line;
	line.Push(1.5);
}
```

## Delayed

```cpp
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Signal/DelayLine.h>

double Last() {
	Signal::DelayLine<double, 8> line;
	line.Push(1.5);
	return line.Delayed(1);
}

iq24 LastIq() {
	Signal::DelayLine<iq24, 4> line;
	line.Push(iq24::FromFloat(0.25f));
	return line.Delayed(1);
}
```

## Size

The line holds `Capacity` values of the type and a `size_t` index. It has no code of its own: `Push` and `Delayed` are inlined at each call.
