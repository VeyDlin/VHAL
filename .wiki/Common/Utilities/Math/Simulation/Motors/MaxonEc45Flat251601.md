# MaxonEc45Flat251601

Sourced values of the maxon EC 45 flat, 42.8 mm, brushless, 50 W, part 251601 (the 24 V version). Source: maxon catalogue page 263,
April 2019 edition (19-EN-263.pdf). The catalogue values are at 25 C. Each constant names its line on that page.

Header: `Utilities/Math/Simulation/Motors/MaxonEc45Flat251601.h`. The constants are in the namespace `Simulation::MaxonEc45Flat251601`.

## Catalogue values

| Constant | Value | Unit | Line |
|---|---|---|---|
| `NominalVoltage` | 24.0 | V | 1 |
| `NoLoadSpeedRpm` | 6710.0 | rpm | 2 |
| `NoLoadCurrent` | 0.185 | A | 3 |
| `StallCurrent` | 23.3 | A | 8 |
| `TerminalResistance` | 1.03 | ohm, phase to phase | 10 |
| `TerminalInductance` | 0.572e-3 | H, phase to phase | 11 |
| `TorqueConstant` | 33.5e-3 | N m/A (equal to ke in SI units) | 12 |
| `SpeedConstantRpmPerVolt` | 285.0 | rpm/V | 13 |
| `MechanicalTimeConstant` | 12.4e-3 | s | 15 |
| `RotorInertia` | 1.35e-5 | kg m^2 (135 g cm^2) | 16 |
| `PolePairs` | 8 | (`std::size_t`) | 29 |

## Derived values

| Constant | Formula | Note |
|---|---|---|
| `StatorResistance` | `TerminalResistance / 2` | half the phase-to-phase value, for a star connection |
| `StatorInductance` | `TerminalInductance / 2` | half the phase-to-phase value, for a star connection |
| `FluxLinkage` | `TorqueConstant / (sqrt(3) * PolePairs)` | psi in Wb; derived, not catalogued |

`FluxLinkage` is derived under one assumption: the supply voltage is the peak line-to-line back-EMF, sqrt(3) p wm psi. The catalogue
rates the block-commutated motor this way. The value of psi is therefore a derivation under that assumption.

## Currents

The catalogue's currents (no load, stall) are supply currents of block commutation, with two phases in series. The dq model's iq is a
phase-current amplitude. With psi = ke / (sqrt(3) p) the dq torque 1.5 p psi iq equals (sqrt(3) / 2) ke iq, so the same torque needs
iq = (2 / sqrt(3)) I. The same factor gives equal copper loss, 1.5 iq^2 Rs = 2 I^2 Rs. The supply voltage V maps to vq = V / sqrt(3), a
line-to-line amplitude of V.

## Example

```cpp
namespace Sourced = Simulation::MaxonEc45Flat251601;

Simulation::Pmsm<double>::Parameters parameters{
	Sourced::StatorResistance,
	Sourced::StatorInductance,
	Sourced::StatorInductance,
	Sourced::FluxLinkage,
	Sourced::PolePairs
};
Simulation::Pmsm<double> motor{ parameters };
```

## Checks

`Simulation/.test/TestMaxonEc45.cpp` runs the set:

- The no-load speed at 24 V with the no-load current as a constant (Coulomb) friction torque `Kt I0`. The model's steady state is
  6787.0 rpm, 1.15 % above the catalogue's 6710 rpm. The ideal speed `V / ke` is 6841.3 rpm, 1.96 % above the catalogue. The check
  tolerance is 2 %, the catalogue's own spread.
- The slow pole of the speed after a voltage step, without friction. The model's slow root is 84.69 1/s (a time constant of 11.81 ms).
  The quasi-static time constant `J R / ke^2` with the terminal resistance is 12.39 ms, which matches the catalogue's 12.4 ms.
- The no-load current. The model's iq0 is 0.2136 A, which is `(2 / sqrt(3)) * 0.185 A` within the rounding of 0.185 A.
- The stall current. The catalogue's 23.3 A is `V / R` with the terminal resistance (23.30 A), a supply current. The model's stall iq is
  `(V / sqrt(3)) / Rs` = 26.91 A, which is `(2 / sqrt(3)) * 23.3 A` within the rounding of 23.3 A. Its input power `1.5 vq iq` is
  `V^2 / R` = 559.2 W.
