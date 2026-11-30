#include "Harness.h"
#include <VhalCheck.h>
#include <Utilities/Math/Simulation/Motors/Pmsm.h>
#include <cmath>


// Checks of the stationary-frame voltage of the PMSM block (SetStationaryVoltage). The block turns the alpha-beta voltage into dq at each
// stage's electrical angle, so the integration sees a voltage held in the stator frame.
namespace {


using Motor = Simulation::Pmsm<double>;


struct PmsmBus : Motor::Signals {
	double speed = 0.0;
};


Motor::Parameters SurfaceParameters() {
	Motor::Parameters parameters;
	parameters.resistance = 0.5;
	parameters.ld = 2.0e-3;
	parameters.lq = 2.0e-3;
	parameters.psi = 0.01;
	parameters.polePairs = 4;
	return parameters;
}


// (a) At zero speed the angle stays at zero, so a stationary voltage (alpha, beta) is the dq command (alpha, beta): the two runs give the
// same currents. The derivatives are the same expressions of the same numbers, so the states agree to rounding (1e-12).
void CheckStandstillAgainstDq() {
	const double alpha = 0.7;
	const double beta = -0.3;
	BlockRun<Motor, PmsmBus> stationary{ Motor(SurfaceParameters()) };
	BlockRun<Motor, PmsmBus> dq{ Motor(SurfaceParameters()) };
	stationary.inputs.speed = 0.0;
	dq.inputs.speed = 0.0;
	stationary.block.SetStationaryVoltage(alpha, beta);
	dq.block.SetVoltageCommand(alpha, beta);

	const int steps = 2000;
	for (int i = 0; i < steps; i++) {
		stationary.Step(1.0e-5);
		dq.Step(1.0e-5);
	}
	VHAL_CHECK_NEAR(stationary.state[0], dq.state[0], 1.0e-12);
	VHAL_CHECK_NEAR(stationary.state[1], dq.state[1], 1.0e-12);
	VHAL_CHECK_NEAR(stationary.state[2], 0.0, 0.0);
}


// (b) A constant dq voltage (vd, vq) at a constant electrical speed w, with the stationary voltage turned each step to the rotor's angle
// (the inverse Park of the dq voltage at the angle of the step). The steady currents are the solution of
//   R id - w Lq iq = vd,   R iq + w (Ld id + psi) = vq,
// which for Ld = Lq = L gives iq = (vq - w psi) R / (w^2 L^2 + R^2) and id = w L iq / R. The held stationary voltage differs from the
// continuous one by at most |V| w dt within a step, so the steady current error is at most |V| w dt / |Z| with |Z| = sqrt(R^2 + (w L)^2)
// (the impedance of the steady state). With |V| = 2 V, w = 125.66 rad/s, dt = 1 us, R = 0.5 ohm, L = 2 mH: |V| w dt = 2.51e-4 V and
// |Z| = sqrt(0.5^2 + 0.2513^2) = 0.5596 ohm, so the bound is 2.51e-4 / 0.5596 = 4.5e-4 A. The bound is the derivation above; the run settles after 50 ms = 10 tau (tau = L / R = 4 ms).
void CheckSteadyStateAtSpeed() {
	const double vd = 0.0;
	const double vq = 2.0;
	const double psi = 0.01;
	const double resistance = 0.5;
	const double inductance = 2.0e-3;
	const double polePairs = 4.0;
	const double electricalSpeed = 2.0 * 3.14159265358979323846 * 20.0;
	const double dt = 1.0e-6;

	BlockRun<Motor, PmsmBus> run{ Motor(SurfaceParameters()) };
	run.inputs.speed = electricalSpeed / polePairs;

	const int steps = 50000;
	for (int i = 0; i < steps; i++) {
		const double theta = run.state[2];
		const double cosTheta = std::cos(theta);
		const double sinTheta = std::sin(theta);
		run.block.SetStationaryVoltage(vd * cosTheta - vq * sinTheta, vd * sinTheta + vq * cosTheta);
		run.Step(dt);
	}

	const double iq = (vq - electricalSpeed * psi) * resistance
		/ (electricalSpeed * electricalSpeed * inductance * inductance + resistance * resistance);
	const double id = electricalSpeed * inductance * iq / resistance;
	const double bound = 4.5e-4;
	VHAL_CHECK_NEAR(run.state[0], id, bound);
	VHAL_CHECK_NEAR(run.state[1], iq, bound);
}


}


int main() {
	CheckStandstillAgainstDq();
	CheckSteadyStateAtSpeed();

	return VhalCheck::Finish("Simulation PMSM stationary voltage");
}
