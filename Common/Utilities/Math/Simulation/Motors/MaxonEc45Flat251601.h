#pragma once
#include <cstddef>


// Sourced values of the maxon EC 45 flat, 42.8 mm, brushless, 50 W, part 251601 (the 24 V version). Source: maxon catalogue page 263,
// April 2019 edition, 19-EN-263.pdf. Each value names its line on that page. The values are at 25 C.
//
// The stator values are half of the terminal values (the phase-to-phase values of the catalogue) for a star connection. The flux
// linkage is derived, not catalogued: psi = ke / (sqrt(3) p), with ke the torque constant in SI units (V s/rad). This assumes that
// the supply voltage is the peak line-to-line back-EMF, sqrt(3) p wm psi, which is how the catalogue rates the block-commutated motor.
// psi is derived under that assumption.
//
// Currents. The catalogue's currents (no load, stall) are supply currents of block commutation, with two phases in series. The dq
// model's iq is a phase-current amplitude. With psi = ke / (sqrt(3) p) the dq torque 1.5 p psi iq equals (sqrt(3) / 2) ke iq, so the
// same torque needs iq = (2 / sqrt(3)) I. The same factor gives equal copper loss, 1.5 iq^2 Rs = 2 I^2 Rs. The supply voltage V maps
// to vq = V / sqrt(3), a line-to-line amplitude of V.
namespace Simulation::MaxonEc45Flat251601 {


// Catalogue values.
constexpr double NominalVoltage = 24.0;           // line 1, V
constexpr double NoLoadSpeedRpm = 6710.0;        // line 2, rpm
constexpr double NoLoadCurrent = 0.185;          // line 3, A
constexpr double StallCurrent = 23.3;            // line 8, A
constexpr double TerminalResistance = 1.03;      // line 10, ohm, phase to phase
constexpr double TerminalInductance = 0.572e-3;  // line 11, H, phase to phase
constexpr double TorqueConstant = 33.5e-3;       // line 12, N m/A, equal to ke in SI units
constexpr double SpeedConstantRpmPerVolt = 285.0; // line 13, rpm/V
constexpr double MechanicalTimeConstant = 12.4e-3; // line 15, s
constexpr double RotorInertia = 1.35e-5;         // line 16, 135 g cm^2 = 1.35e-5 kg m^2
constexpr std::size_t PolePairs = 8;             // line 29


// Derived values.
constexpr double StatorResistance = TerminalResistance / 2.0;     // half the terminal value (star connection), ohm
constexpr double StatorInductance = TerminalInductance / 2.0;     // half the terminal value (star connection), H
constexpr double FluxLinkage = TorqueConstant / (1.7320508075688772 * static_cast<double>(PolePairs)); // psi = ke / (sqrt(3) p), Wb


}
