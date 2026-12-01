# Compensation

`Common/Utilities/Math/Compensation`: feedforward blocks that cancel a disturbance the loop would otherwise reject slowly. Each block is a value type, and each is selected by a builder, so a module that is not configured has no code in the image. The number type is `float` or `double`, and the cogging block also takes an `IQ<Q>` type. The friction and repetitive blocks stay floating point, for the reasons on their pages.

| Block | Page | Does |
|---|---|---|
| `Friction` | [Friction](Friction.md) | The static friction torque: a Coulomb sign term with a linear band near zero speed, a viscous term, the Stribeck curve, and the LuGre bristle |
| `Gravity` | [Gravity](Gravity.md) | The gravity torque of one link about its joint, as a function of its angle in turns |
| `Cogging` | [Cogging](Cogging.md) | An anti-cogging table over one turn, read by linear interpolation, with an optional learning mode |
| `Repetitive` | [Repetitive](Repetitive.md) | A plug-in repetitive correction of a periodic error: a memory of one period, a centred zero-phase filter, and a learning gain |

The equation of the friction block is in [Models/Friction](../Models/Friction.md), shared with the plant's rotor.

```cpp
#include <Utilities/Math/Compensation/Friction/Friction.h>


using Friction = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f);
}>;


Friction friction;
```
