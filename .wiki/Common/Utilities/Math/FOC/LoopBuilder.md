# FOC::LoopBuilder

`FOC::LoopBuilder<T, Modules...>` is the chain of module calls of a loop. Its type holds the modules, so the loop of
[Loop](Loop.md) has the methods, the setters and the steps of the modules of the chain only. `LoopBuilder<T>()` is the empty chain:
every module method is on it. The header is `Utilities/Math/FOC/FOC.h`, which [Loop.h](Loop.md) includes.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using Servo = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).Zero(0.1f).VoltageMode().SinePwm();
}>;

Servo servo;
```

## Rules

- The order of the calls does not matter: the rules are checked on the finished chain (`Check()`), and each module checks its own
  requirements (`Validate`). The same modules in another order give the same loop.
- A module given twice is refused in its method, for example `FOC: SinePwm is given twice`.
- The loop needs one angle source, one torque path and one modulator. The messages are `FOC: the loop needs one angle source`,
  `FOC: one angle source`, `FOC: one torque path: VoltageMode or CurrentLoop`, `FOC: the loop needs one modulator` and
  `FOC: one modulator`.
- A module's own rules: `FOC: Zero needs AbsoluteSensor`, `FOC: FastTrig needs a float loop`, and for IQ the pole pairs must be below
  `2^(31 - Q)`.
- The methods are `constexpr` and return a new chain, so the chain is built at compile time.

## The roles and the order of the steps

Each module has one role. The steps of one tick run in the order of the roles:

| Order | Role | Module in this version |
|---|---|---|
| 1 | `angleSource` | `AbsoluteSensor` |
| 2 | `sensing` | (none yet) |
| 3 | `loops` | (none yet) |
| 4 | `torque` | `VoltageMode` |
| 5 | `modulation` | `SinePwm` |
| 6 | `bus` | (none yet) |

A module of role `option` (`ZeroOffset`, `FastTrig`) has no step of its own. A new module is placed by its role, not by the order of
the calls.

## Adding a module

A new module is one header under `Common/Utilities/Math/FOC/Modules/<Folder>/` and one line in the umbrella header `FOC.h`. Loop.h
does not change.

1. In the header, a tag in `namespace FOC::Tag`, derived from `ModuleTag<Role, Tag>` (the role, and the tag itself, so every base is a
   distinct type). The tag may define:
   - `Step<T>(const Settings<T>&, LoopState<T>&, Storage&)`, the tick of the module, with the module's own data (none by default);
   - `Init<T>(const Settings<T>&, Storage&)`, the initial value of the module's data, set by the loop's constructor (none by default);
   - `template<RealType T, typename Config> struct Data`, the run-time values of the module, a protected base of the loop, which
     exists only in a loop whose chain makes it so (empty by default);
   - `Validate(const Config&)`, its rules on the finished chain (none by default);
   - `template<typename Self> using Builder = XApi<Self>;`, the builder methods, which are on every builder;
   - `template<typename Self, typename T> using Runtime = XRuntime<Self, T>;`, the setters of a loop that has the module.
2. The builder methods are a template `XApi<Self>`: each checks its call (given twice), sets the settings it changes, and returns
   `self.template Add<Tag::X>(settings)`.
3. The setters are a template `XRuntime<Self, T>`: each reaches the loop's state or data through `LoopAccess`, which the loop
   befriends (the loop has no public state), and returns `Self&` or a
   `ResultStatus`. A loop has a setter only when its module is in the chain.
4. In `FOC.h`, add `Tag::X` to `ModuleList`. That list is the only place where the builder learns the module's name.

The loop's own rules (one angle source, one torque path, one modulator) are in `LoopBuilder::Check`, and they count the roles of the
tags. A module's constants that are read at build time are in `Settings<T>` (`LoopBuilder.h`): add a field there when a module needs
one.

## Modules of this version

The three modules of the smallest loop and the option were moved to this mechanism: `AbsoluteSensor` and `ZeroOffset` in
`Modules/Angle/AbsoluteSensor.h`, `VoltageMode` in `Modules/Torque/VoltageMode.h`, `SinePwm` in `Modulation/SinePwm.h`, `FastTrig`
in `Option/FastTrig.h`. `FOC.h` lists them in `ModuleList`, and `Loop.h` names none of them.
