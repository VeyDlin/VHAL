# FOC::LoopBuilder

`FOC::LoopBuilder<T, Modules...>` is the chain of module calls of a loop. Its type holds the modules, so the loop of
[Loop](Loop.md) has code only for the modules of the chain. `LoopBuilder<T>()` is the empty chain: every module method is on it.

```cpp
FOC::LoopBuilder<float>().AbsoluteSensor(4).Zero(0.1f).VoltageMode().SinePwm();
```

## Rules

- The order of the calls does not matter: the rules are checked on the finished chain (`Check()`), and each module checks its own
  requirements (`Validate`). The same modules in another order give the same loop.
- A module given twice is refused in its method, for example `FOC: SinePwm is given twice`.
- The loop needs one angle source, one torque path and one modulator. The messages are `FOC: the loop needs one angle source`,
  `FOC: one angle source`, `FOC: one torque path: VoltageMode or CurrentLoop`, `FOC: the loop needs one modulator` and
  `FOC: one modulator`.
- A module's own rules: `FOC: Zero needs AbsoluteSensor`, `FOC: FastTrig is for float`, and for IQ the pole pairs must be below
  `2^(31 - Q)`.
- The methods are `constexpr` and return a new chain, so the chain is built at compile time.

## Extension: a module in its own header

A module is a header under `Common/Utilities/Math/FOC/Modules/<Folder>/`, with three parts:

1. A tag in `namespace FOC::Tag`, derived from `ModuleTag<Role>` with `Role::angle`, `Role::torque`, `Role::modulator` or
   `Role::option`. The tag has the module's `Step` (its tick, a static template over `RealType T`) and, when needed, its
   `Validate(const Config&)` (its rules on the finished chain).
2. An `Api` template, `template<typename Self> struct XApi`, with one method per call. Each method checks the call (given twice),
   sets the settings it changes, and returns `self.template Add<Tag::X>(settings)`.
3. Two registration lines in `Loop.h`: the `XApi<Self>` base of `Apis<Self>`, and one `if constexpr` in `Resolve` that calls the
   step. No other file names the module.

The rules of a new module go in its `Validate`; the loop's rules (one angle source, one torque path, one modulator) are in
`LoopBuilder::Check` and count the roles of the tags.

Settings a module reads at build time are in `Settings<T>` (`LoopBuilder.h`): add a field there when a module needs one.
