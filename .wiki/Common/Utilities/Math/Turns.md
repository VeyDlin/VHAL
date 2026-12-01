# Turns

The change of an angle in turns, wrapped into the half cycle. The difference of two electrical angles of a cyclic signal is the change in one tick, and the wrap gives the short way round the cycle. The FOC loop uses it for every angle difference; the function is shared, so no block keeps its own copy.

```cpp
#include <Utilities/Math/Turns.h>
```

`Turns::WrapTurns<T>(turns)` takes a float, a double or an IQ:

```cpp
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Turns.h>

float Short(float change) {
	return Turns::WrapTurns<float>(change);
}

iq24 ShortIq(iq24 change) {
	return Turns::WrapTurns<iq24>(change);
}
```

A value above 1/2 loses one turn, a value below -1/2 gains one, and the others are returned unchanged. So 0.75 becomes -0.25, and -0.75 becomes 0.25. The result is in the closed interval [-1/2, 1/2].

The FOC loop names the same function as `FOC::WrapTurns`. The FOC header `FOC/LoopState.h` re-exports it, so an FOC caller spells it as before.

## Size

The function is one comparison pair and an add or subtract of one turn. It is inlined at each call and takes no storage.
