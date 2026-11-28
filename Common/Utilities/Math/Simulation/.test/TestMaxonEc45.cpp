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
// The steady state of the model: the torque 1.5 p psi iq balances Tf, so iq0 = Tf / (1.5 p psi) = 0.2136 A (the model's torque
// constant 1.5 p psi is 0.866 Kt, so the model needs more current than the catalogue's 0.185 A). The voltage balance vq = Rs iq0 +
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

	const double rpm = speed * 60.0 / (2.0 * std::numbers::pi);
	VHAL_CHECK_NEAR(rpm, Sourced::NoLoadSpeedRpm, 0.02 * Sourced::NoLoadSpeedRpm);
}


// (b) The speed after a voltage step of 24 V, without friction, on the brushed-equivalent model: L di/dt = V - R i - ke w and
// J dw/dt = Kt i, with R = 1.03 ohm and L = 0.572 mH (the terminal values, lines 10 and 11). The characteristic equation is
// lambda^2 + (R / L) lambda + Kt ke / (J L) = 0. Its slow root is 84.69 1/s, a time constant of 11.81 ms. The quasi-static time
// constant J R / ke^2 is 12.39 ms, the catalogue's 12.4 ms (line 15). The 4.7 % difference is the electrical lag L / R = 0.56 ms.
// The PMSM dq model with the stator values has the same two roots, since its R / Ls and ke^2 / (2 J Ls) equal R / L and ke^2 / (J L).
// The brushed form is used here because its voltage command needs no cross-coupling feed-forward. The slow rate is measured from the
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


// (c) The stall current. The catalogue's 23.3 A is V / R with the terminal (phase-to-phase) resistance, 24 / 1.03 = 23.30 A, which is
// the data check below. The model at standstill has no cross-coupling, so its current is vq / Rs with vq = V / sqrt(3) and the
// stator resistance Rs = R / 2: 13.856 / 0.515 = 26.91 A. That is 2 / sqrt(3) (1.155) times the catalogue value, so the single-resistance
// dq model with this voltage mapping does not reproduce the catalogue's stall current. The model value is asserted, not the catalogue's.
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
}


}


int main() {
	CheckNoLoadSpeed();
	CheckStepPole();
	CheckStallCurrent();

	return VhalCheck::Finish("Simulation maxon EC 45 flat 251601");
}
