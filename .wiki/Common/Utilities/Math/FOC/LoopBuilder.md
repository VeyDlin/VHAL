# FOC::LoopBuilder

`FOC::LoopBuilder<T, Modules...>` is the chain of module calls of a loop. Its type holds the modules, so the loop of [Loop](Loop.md)
has the methods, the setters, the data and the steps of the modules of the chain only. `LoopBuilder<T>()` is the empty chain: every
module method is on it. The header that declares the builder and the module list is `Utilities/Math/FOC/FOC.h`, which
[Loop.h](Loop.md) includes.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using Servo = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).Zero(0.1f).VoltageMode().SinePwm();
}>;

Servo servo;
```

## Rules

- The order of the calls does not matter. The rules are checked on the finished chain (`Check()`), and each module checks its own
  requirements (`Validate`). The same modules in any order give the same loop, and the steps of one role run in the order of
  `ModuleList`.
- A module given twice is refused by its method, for example `FOC: SinePwm is given twice`.
- The loop needs one angle source (two with a `Handover`: a start source and a run source), one torque path and one modulator. The messages are `FOC: the loop needs one angle source`,
  `FOC: one angle source`, `FOC: Handover needs a start source (OpenLoop) and a run source`, `FOC: one torque path: VoltageMode or CurrentLoop`, `FOC: the loop needs one modulator` and
  `FOC: one modulator`.
- A module's own rules: `FOC: Zero needs AbsoluteSensor or ResolverAngle`, `FOC: LibraryTrig needs a float loop`, and for IQ the pole pairs must be below
  `2^(31 - Q)`.
- The methods are `constexpr` and return a new chain, so the chain is built at compile time.

## What a module is

A module is one header, its tag, and two lines in the umbrella `FOC.h`. The tag is a struct in `namespace FOC::Tag`, derived from
`ModuleTag<Role, Tag>`, with the role and the tag itself, so every base is a distinct type. The tag may define:

- `Config<T>`, the build-time values of the module. The builder holds it as a base, so each module's values are its own type.
- `Data<T, Chain>`, the run-time values of the module. The loop holds it as a protected base, so only the module's API and steps
  reach it.
- `Builder<Self>`, the builder methods: each checks its call, builds its `Config<T>`, and returns `self.template Add<Tag>(config)`.
  A method given twice returns the builder unchanged and records the refusal, so the chain is never formed with the module twice.
- `Runtime<Self, T>`, the setters of a loop that has the module. A setter exists only when the module is in the chain.
- `Validate(chain)`, the module's rules on the finished chain.
- `Init(chain, bus)`, the initial value of the module's data, set when the loop is built.
- `Step(chain, state, bus)`, the tick of the module, run in the order of its role.
- `Reset(bus)`, its run-time values back to zero, called by `Loop::Reset`.
- `Restart(bus)`, the memory that the first tick after a start must not use (CurrentLoop's previous angle, the speed modules' previous
  angle), called by `Loop::Start`.
- `Halt(bus)`, the readouts of the last tick (the limit flags) and the speed modules' previous angle, cleared by a tick that does not
  step the loop (a stopped loop or a non-finite input).
- `Finite(bus)`, false when an input is NaN or infinite (float and double), or when a position count is at the limit of its IQ (see
  [Position](Modules/Outer/Position.md)); the loop then outputs the zero vector for that tick.

No module adds a field to a shared struct. The loop's own signals are the four fields of `LoopState`: the electrical angle `theta`,
the voltage vector `vd` and `vq`, and the duties with the running flag. These are the contract between the angle source, the torque
path and the modulator, and nothing else is shared.

## Adding a module

A new module adds exactly three things to the code:

1. Its header under `Common/Utilities/Math/FOC/Modules/<Folder>/`, with the tag and the builder and runtime templates above.
2. One include line in `FOC.h`, for the new header.
3. One line in `ModuleList` in `FOC.h`, naming the tag.

`Loop.h` does not change. The loop reaches the module through `ModuleList` and through the modules' own tags.

## Parameterized modules

A module whose values are types (the two controllers of [CurrentLoop](Modules/Torque/CurrentLoop.md)) is a template struct that
derives from its `ModuleList` tag: `template<typename A, typename B> struct FooOf : Tag::Foo`. Its builder method is a member template
of the tag's builder API, and it adds `FooOf<A, B>`. The rest follows from the derivation:

- `Has<Tag::Foo>` is true for every parameterization, so a second call of the method, with the same or other types, is refused
  as given twice.
- The rules (`Check`, `Validate`) and the roles count the chain's module types, so the derived module is checked and counted in its
  role.
- The steps run the chain's own type: `Found<Tag::Foo>` names the derived module, so its own `Step`, `Data` and `Runtime` are the
  ones called. A tag that does not define one of them inherits the tag's default.

## The roles and the order of the steps

Each module has one role. The steps of one tick run by role, in this order:

| Order | Role | Module |
|---|---|---|
| 1 | `currents` | `CurrentSense` (it reads the raw phase currents and no angle, so it runs before the angle source) |
| 2 | `angleSource` | `AbsoluteSensor`, `ResolverAngle`, `OpenLoop`, `SensorlessSmo` (with a `Handover`, `OpenLoop` is the start source and the others the run source) |
| 3 | `angleJoin` | `Handover`: joins the start and run sources into the loop's angle, and holds the start's references and speed (see [Handover](Modules/Angle/Handover.md)) |
| 4 | `sensing` | `Alignment` |
| 5 | `loops` | `Position`, `SpeedLoop`, `SpeedScale`, `FieldWeakening`, `Mtpa` (in that order: the position sets the speed reference before the speed controller runs, the field weakening bounds the q reference, and Mtpa then sets the d reference from that bounded q reference) |
| 6 | `torque` | `VoltageMode`, `CurrentLoop` (one of the two) |
| 7 | `modulation` | `SinePwm`, `SpaceVector` |
| 8 | `bus` | `BusCompensation` |

Within a role, the steps run in the order of `ModuleList`. A module of role `option` (`ZeroOffset`, `LibraryTrig`, `Decoupling`) has no
step of its own; `CurrentLoop` reads the decoupling terms when it is given.

## Modules

`AbsoluteSensor` and `ZeroOffset` are in `Modules/Angle/AbsoluteSensor.h`, `VoltageMode` in `Modules/Torque/VoltageMode.h`,
`SinePwm` in `Modules/Modulation/SinePwm.h`, and `LibraryTrig` in `Modules/Option/LibraryTrig.h`. `SpaceVector` is in
`Modules/Modulation/SpaceVector.h`, a second modulator that replaces `SinePwm`. `BusCompensation` is in
`Modules/Bus/BusCompensation.h`, and `CurrentSense` is in `Modules/Sensing/CurrentSense.h`. `CurrentLoop` is in
`Modules/Torque/CurrentLoop.h` and `Decoupling` in `Modules/Option/Decoupling.h`. `ResolverAngle` is in
`Modules/Angle/ResolverAngle.h`, `OpenLoop` in `Modules/Angle/OpenLoop.h`, `SensorlessSmo` in `Modules/Angle/SensorlessSmo.h` (its page is
[SensorlessSmo](Modules/Angle/SensorlessSmo.md)), `Alignment` in `Modules/Angle/Alignment.h`, and `Handover` in `Modules/Angle/Handover.h` (its page is [Handover](Modules/Angle/Handover.md)).
`MeasuredAngle` is in `MeasuredAngle.h` in this folder: the angle the speed, the decoupling and the field weakening difference. `FOC.h`
includes them and lists them in
`ModuleList`.

`Position` is in `Modules/Outer/Position.h`, `SpeedLoop` in `Modules/Outer/SpeedLoop.h` and `SpeedScale` in `Modules/Outer/SpeedScale.h`
(the speed measurement they share is `SpeedMeasure.h` in this folder, and their controller state is `Modules/Outer/SpeedState.h`).

`Mtpa` is in `Modules/Field/Mtpa.h` and `FieldWeakening` in `Modules/Field/FieldWeakening.h`. Both run in the `loops` role after the
speed modules: `FieldWeakening` forms the bounds of the tick, `Mtpa` clamps the q reference to the q bound and sets the d reference from
it, and `CurrentLoop` then applies the q and d bounds to the references it reads.
