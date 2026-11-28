#include "Harness.h"
#include <VhalCheck.h>
#include <Utilities/Math/Simulation/Mechanics/Rotor.h>
#include <Utilities/Math/Simulation/Motors/BrushedDc.h>
#include <Utilities/Math/Simulation/Motors/MaxonEc45Flat251601.h>
#include <Utilities/Math/Simulation/Motors/Pmsm.h>
#include <Utilities/Math/Simulation/Plant.h>
#include <cmath>
#include <cstddef>
#include <numbers>


// Checks of the simulation against the sourced maxon EC 45 flat 251601 set, from the catalogue values in MaxonEc45Flat251601.h.
// Checks (a) and (c) use the PMSM dq model with the set's stator values. Its d-axis voltage is commanded by the test to cancel the
// cross-coupling term we Lq iq, from the state at the start of each period, so the d current decays and the q current follows the q
// voltage. The q voltage is V / sqrt(3), which makes the ideal no-load speed V / ke. Check (b) uses the brushed-equivalent model with
// the terminal values, which needs no such command.
namespace {


namespace Sourced = Simulation::MaxonEc45Flat251601;


// The brushed-equivalent model with the terminal resistance and inductance (phase to phase) and no friction.
using Brushed = Simulation::Plant<+[] {
	return Simulation::PlantBuilder<double>()
		.Add<Simulation::BrushedDc>(Simulation::BrushedDc<double>::Parameters{
			Sourced::TerminalResistance,
			Sourced::TerminalInductance,
			Sourced::TorqueConstant
		})
		.Add<Simulation::Rotor>()
			.Inertia(Sourced::RotorInertia)
		.Substeps(1);
}>;


// The PMSM dq model with the stator values and a Coulomb friction torque of Kt times the no-load current.
using WithFriction = Simulation::Plant<+[] {
	return Simulation::PlantBuilder<double>()
		.Add<Simulation::Pmsm>(Simulation::Pmsm<double>::Parameters{
			Sourced::StatorResistance,
			Sourced::StatorInductance,
			Sourced::StatorInductance,
			Sourced::FluxLinkage,
			Sourced::PolePairs
		})
		.Add<Simulation::Rotor>()
			.Inertia(Sourced::RotorInertia)
			.Coulomb(Sourced::TorqueConstant * Sourced::NoLoadCurrent)
		.Substeps(1);
}>;


// Advances a PMSM plant by one period with the q voltage and the feed-forward d voltage.
template<typename PlantType>
void StepDecoupled(PlantType& plant, double voltageQ, double period) {
	Simulation::Pmsm<double>& motor = plant.template Get<Simulation::Pmsm>();
	const double electricalSpeed = static_cast<double>(Sourced::PolePairs) * plant.template Get<Simulation::Rotor>().Speed();
	motor.SetVoltageCommand(-electricalSpeed * Sourced::StatorInductance * motor.CurrentQ(), voltageQ);
	plant.Advance(period);
}


struct PmsmBus : Simulation::Pmsm<double>::Signals {
	double speed = 0.0;
};


// (a) No-load speed at 24 V with the no-load current as a constant (Coulomb) friction torque Tf = Kt I0 = 6.20 mN m.
// The steady state of the model: the torque 1.5 p psi iq balances Tf, so iq0 = Tf / (1.5 p psi) = (2 / sqrt(3)) I0 = 0.2136 A, where
// I0 = 0.185 A is the catalogue's supply current (see the currents in MaxonEc45Flat251601.h). The voltage balance vq = Rs iq0 +
// p psi wm gives wm = (V / sqrt(3) - Rs iq0) / (p psi) = 710.73 rad/s, which is 6787.0 rpm. The ideal V / ke is 716.42 rad/s, 6841.3 rpm.
// The catalogue's 6710 rpm is 1.96 % below the ideal, and the model is 1.15 % above the catalogue. The tolerance of 2 % is that
// spread of the catalogue (its no-load speed against its own speed constant), so the catalogue's data does not decide it.
void CheckNoLoadSpeed() {
	WithFriction plant;
	const double voltageQ = Sourced::NominalVoltage / std::sqrt(3.0);
	const double period = 1.0e-5;
	const int steps = 30000;

	for (int i = 0; i < steps; i++) {
		StepDecoupled(plant, voltageQ, period);
	}

	const double speed = plant.Get<Simulation::Rotor>().Speed();
	const double k = static_cast<double>(Sourced::PolePairs) * Sourced::FluxLinkage;
	const double iq0 = Sourced::TorqueConstant * Sourced::NoLoadCurrent / (1.5 * k);
	const double expected = (voltageQ - Sourced::StatorResistance * iq0) / k;
	VHAL_CHECK_NEAR(speed, expected, 1.0e-6 * expected);

	// The no-load iq is (2 / sqrt(3)) I0, within the rounding of 0.185 A (half of its last digit, 0.0005 A).
	VHAL_CHECK_NEAR(plant.Get<Simulation::Pmsm>().CurrentQ(), 2.0 / std::sqrt(3.0) * Sourced::NoLoadCurrent, 0.0005 * 2.0 / std::sqrt(3.0));

	const double rpm = speed * 60.0 / (2.0 * std::numbers::pi);
	VHAL_CHECK_NEAR(rpm, Sourced::NoLoadSpeedRpm, 0.02 * Sourced::NoLoadSpeedRpm);
}


// (b) The speed after a voltage step of 24 V, without friction, on the brushed-equivalent model: L di/dt = V - R i - ke w and
// J dw/dt = Kt i, with R = 1.03 ohm and L = 0.572 mH (the terminal values, lines 10 and 11). The characteristic equation is
// lambda^2 + (R / L) lambda + Kt ke / (J L) = 0. Its slow root is 84.69 1/s, a time constant of 11.81 ms. The quasi-static time
// constant J R / ke^2 is 12.39 ms, the catalogue's 12.4 ms (line 15). The 4.7 % difference is the electrical lag L / R = 0.56 ms.
// The PMSM dq model with the stator values has the same two roots: its quasi-static constant J Rs / (1.5 p^2 psi^2) equals 2 J Rs / ke^2
// = J R / ke^2, and its characteristic equation has R / Ls and ke^2 / (2 J Ls), which equal R / L and ke^2 / (J L). The brushed form is
// used here because the PMSM feed-forward of the d-axis voltage is sampled one period late, so it is not exact in a voltage step. The
// brushed model needs no feed-forward. The slow rate is measured from the
// decay of the error between 10 ms and 20 ms, when the fast root (-1716 1/s) has decayed by e^-17, and the speed at the end is V / ke.
void CheckStepPole() {
	Brushed plant;
	plant.Get<Simulation::BrushedDc>().SetVoltageCommand(Sourced::NominalVoltage);
	const double period = 1.0e-5;
	const int steps = 20000;
	const int firstStep = 1000;
	const int secondStep = 2000;
	double firstSpeed = 0.0;
	double secondSpeed = 0.0;

	for (int i = 1; i <= steps; i++) {
		plant.Advance(period);

		if (i == firstStep) {
			firstSpeed = plant.Get<Simulation::Rotor>().Speed();
		}

		if (i == secondStep) {
			secondSpeed = plant.Get<Simulation::Rotor>().Speed();
		}
	}

	const double steady = Sourced::NominalVoltage / Sourced::TorqueConstant;
	const double resistanceOverInductance = Sourced::TerminalResistance / Sourced::TerminalInductance;
	const double product = Sourced::TorqueConstant * Sourced::TorqueConstant / (Sourced::RotorInertia * Sourced::TerminalInductance);
	const double slowRoot = (-resistanceOverInductance + std::sqrt(resistanceOverInductance * resistanceOverInductance - 4.0 * product)) / 2.0;

	const double elapsed = static_cast<double>(secondStep - firstStep) * period;
	const double measuredRate = std::log((steady - firstSpeed) / (steady - secondSpeed)) / elapsed;
	VHAL_CHECK_NEAR(measuredRate, -slowRoot, 1.0e-3 * (-slowRoot));

	const double finalSpeed = plant.Get<Simulation::Rotor>().Speed();
	VHAL_CHECK_NEAR(finalSpeed, steady, 1.0e-6 * steady);

	// The catalogue's time constant against the quasi-static value J R / ke^2 with the terminal resistance.
	const double quasiStatic = Sourced::RotorInertia * Sourced::TerminalResistance / (Sourced::TorqueConstant * Sourced::TorqueConstant);
	VHAL_CHECK_NEAR(quasiStatic, Sourced::MechanicalTimeConstant, 1.0e-3 * Sourced::MechanicalTimeConstant);
}


// (c) The stall current. The catalogue's 23.3 A is the supply current of block commutation, two phases in series, so V / R with the
// terminal (phase-to-phase) resistance is 24 / 1.03 = 23.30 A (checked first). The dq iq is a phase-current amplitude. At standstill
// iq = vq / Rs = (V / sqrt(3)) / (R / 2) = (2 / sqrt(3)) V / R = (2 / sqrt(3)) 23.3 A = 26.91 A. The stall input power 1.5 vq iq equals
// V^2 / R = 559.2 W exactly, since 1.5 (V^2 / 3) (2 / R) = V^2 / R; its tolerance is the solver's.
void CheckStallCurrent() {
	VHAL_CHECK_NEAR(Sourced::NominalVoltage / Sourced::TerminalResistance, Sourced::StallCurrent, 0.05);

	Simulation::Pmsm<double>::Parameters parameters{
		Sourced::StatorResistance,
		Sourced::StatorInductance,
		Sourced::StatorInductance,
		Sourced::FluxLinkage,
		Sourced::PolePairs
	};
	BlockRun<Simulation::Pmsm<double>, PmsmBus> run{ Simulation::Pmsm<double>(parameters) };
	run.inputs.speed = 0.0;
	run.block.SetVoltageCommand(0.0, Sourced::NominalVoltage / std::sqrt(3.0));

	for (int i = 0; i < 20000; i++) {
		run.Step(1.0e-6);
	}

	const double expected = (Sourced::NominalVoltage / std::sqrt(3.0)) / Sourced::StatorResistance;
	VHAL_CHECK_NEAR(run.state[1], expected, 1.0e-6 * expected);
	VHAL_CHECK_NEAR(run.state[0], 0.0, 1.0e-9);

	// The stall iq is (2 / sqrt(3)) times the catalogue's 23.3 A, within the rounding of 23.3 (half of its last digit, 0.05 A).
	VHAL_CHECK_NEAR(run.state[1], 2.0 / std::sqrt(3.0) * Sourced::StallCurrent, 0.05 * 2.0 / std::sqrt(3.0));

	// The input power at standstill is V^2 / R (phase to phase), with the tolerance of the solver.
	const double power = 1.5 * (Sourced::NominalVoltage / std::sqrt(3.0)) * run.state[1];
	const double supplyPower = Sourced::NominalVoltage * Sourced::NominalVoltage / Sourced::TerminalResistance;
	VHAL_CHECK_NEAR(power, supplyPower, 1.0e-6 * supplyPower);
}


}


int main() {
	CheckNoLoadSpeed();
	CheckStepPole();
	CheckStallCurrent();

	return VhalCheck::Finish("Simulation maxon EC 45 flat 251601");
}
