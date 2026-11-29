#include "ClosedLoopModel.h"
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <cstdio>
#include <vector>


// Scenario (a) of the closed loops: a speed step of 40 rad/s from rest, on SpeedLoop over CurrentLoop, with the decoupling of the sourced
// maxon EC 45 flat 251601 set and the sine PWM. The plant is ClosedLoop::Plant (the classic Runge-Kutta integrator of the library, four
// substeps per tick). The loop runs in double (the reference), in float and in IQ<24, 64>. The run is 8000 ticks (0.4 s).
//
// The model is ClosedLoop::QLoop: the library's loop mirrored tick by tick in double, the q plant held exactly over each tick, and the d
// current taken as zero (ClosedLoopModel.h). The checked output is the shaft speed at the start of each speed period: 200 samples, one every
// 40 ticks (2 ms).
//
// What the run and the model differ by, with the size of each term and its l1 gain (ClosedLoopModel.h, ComputeSizes). Each term is an additive
// error of a tick in one channel; the error of a sample is the sum over the earlier ticks of each term's size times the speed's impulse
// response from that tick, so the bound of a sample is the sum over the channels of the size times the row sum of ErrorTable.
//   (1) The d current. The plant's d equation and q equation contain the cross terms p omega iq and p omega id. The loop's decoupling cancels
//       them at the tick averages, so the leftovers are epsilon = p (omega iq - omega_k iq_k), which moves the d current, and
//       -p (omega id - omega_k id_k), which moves the q current (A/s). Within a tick they are bounded by the tick times the derivatives of omega,
//       iq and id. The derivatives of the run are the model's own equations along its trajectory (the envelope) plus the bounds of the errors.
//       The d current is the response of the d axis (the d PI of the library, linear, DAxis) to epsilon; its l1 gain is DGains.
//   (2) The plant's integrator. The Runge-Kutta step differs from the exact hold by its local error. Its bound per tick is (Ts lambda)^5
//       e^(Ts lambda) / (120 4^4) times the state, with lambda the infinity norm of the plant's Jacobian over the run's box (the speed at its
//       largest value plus its bound, the currents at their bounds; ComputeSizes): the four substeps' local errors (h lambda)^5 / 120 e^(h lambda),
//       h = Ts / 4, with the earlier substeps' errors carried by e^(h lambda). The quadrature of the bilinear rate (omega id, omega iq), as
//       ClosedLoopOperatingPoint.h has it, is added to the q and d current channels. The hold's series truncation (Hold::truncation, printed by main)
//       is far below every channel and is not one.
//   (3) The number type. A float rounds each operation to 2^-24 of its value; an IQ<24, 64> to half an LSB, 2^-25 (the multiply rounds to the
//       nearest raw value). The measured angle carries the rounding of its mechanical turns (2^-25 turns) times the pole pairs, and of their
//       product: 2^-21 turns for a float, 2^-22 turns for an IQ. The measured q current takes id times that angle error (2 pi times its electrical
//       turns, in radians: the error rotates the measured pair), and the measured d current takes -iq times it. The speed sum adds forty float roundings; an IQ sum
//       is exact on the grid, and the speed reference is truncated to one LSB (2^-24 turns per period) in an IQ.
//   (4) The double. Its operations round to 2^-53 of their values; the same channels carry that size.
//
// The induction. The sizes of (1) and (2) depend on the magnitudes of the run, which are the envelope plus the bounds, and the bounds depend
// on the sizes. The bounds are the least fixed point of that map (SolveBounds), and the run is within them at every tick by that induction.
//
// The checks (CheckSpeedAgainstModel) are: every sample of the speed within its bound of the model; the overshoot within the largest bound;
// the rise, with the 10 and 90 percent samples between the model's samples moved by the bound; and the settling, with the last sample outside
// the 2 percent band between the model's last samples outside it, moved by the bound; the run settles before the end.
//

namespace {


constexpr double reference = 40.0;
constexpr std::size_t ticks = 8000;
constexpr std::size_t periodTicks = 40;
constexpr std::size_t samples = ticks / periodTicks;
constexpr double inertia = ClosedLoop::rotorInertia;


// The reference in electrical turns per speed period, as the loop takes it (SetSpeedReference: turns per second over the period rate).
double ReferenceTurns() {
	return ClosedLoop::ElectricalTurnsPerSecond<double>(reference) * ClosedLoop::speedPeriod;
}


// The run of the step on the loop of number type T: the speed of each speed period, sampled before the tick, and the limits that acted.
struct StepRun {
	std::vector<double> speeds;
	ClosedLoop::LimitTally limits;
};


template<typename T>
StepRun RunStep() {
	ClosedLoop::Plant plant;
	ClosedLoop::SpeedLoopOf<T> loop;
	const ResultStatus status = loop.SetSpeedReference(ClosedLoop::ElectricalTurnsPerSecond<T>(reference));
	FOCCheck::Expect(status == ResultStatus::ok, "speed step: the reference is accepted", __LINE__);

	StepRun run;
	run.speeds.reserve(samples);
	for (std::size_t tick = 0; tick < ticks; tick++) {
		if (tick % periodTicks == 0) {
			run.speeds.push_back(plant.Get<Simulation::Rotor>().Speed());
		}
		run.limits.Add(ClosedLoop::Tick(plant, loop));
	}
	return run;
}


template<typename T>
void CheckType(const char* name, const ClosedLoop::Trajectory& model, const ClosedLoop::ErrorTable& table, const ClosedLoop::DGains& dGains,
	const ClosedLoop::Arithmetic& arithmetic) {
	const StepRun run = RunStep<T>();
	ClosedLoop::ExpectNoLimit(name, run.limits);
	ClosedLoop::CheckSpeedAgainstModel(name, run.speeds, model, table, dGains, arithmetic, inertia, reference, periodTicks,
		ClosedLoop::speedPeriod);
}


}


int main() {
	const ClosedLoop::Trajectory model = ClosedLoop::RunTrajectory(inertia, ReferenceTurns(), ticks, {});
	const ClosedLoop::ErrorTable table = ClosedLoop::BuildErrorTable(inertia, ReferenceTurns(), ticks);
	const ClosedLoop::DGains dGains = ClosedLoop::BuildDGains();
	std::printf("model envelope: current %.5f A, speed %.4f rad/s, voltage %.5f per unit, largest derivatives %.2f A/s and %.2f rad/s^2\n",
		model.envelope.current, model.envelope.speed, model.envelope.voltage, model.envelope.currentDerivative,
		model.envelope.speedDerivative);
	std::printf("hold: the series truncation of the exact hold is %.3e\n", ClosedLoop::MakeHold(inertia).truncation);

	ClosedLoop::Arithmetic exact;
	exact.relative = true;
	exact.roundoff = std::ldexp(1.0, -53);
	exact.angleTurns = std::ldexp(1.0, -50);
	exact.referenceTurns = std::ldexp(1.0, -53) * ReferenceTurns();

	ClosedLoop::Arithmetic floatingPoint;
	floatingPoint.relative = true;
	floatingPoint.roundoff = std::ldexp(1.0, -24);
	floatingPoint.angleTurns = std::ldexp(1.0, -21);
	floatingPoint.referenceTurns = std::ldexp(1.0, -24) * ReferenceTurns();

	ClosedLoop::Arithmetic iq;
	iq.relative = false;
	iq.roundoff = std::ldexp(1.0, -25);
	iq.angleTurns = std::ldexp(1.0, -22);
	iq.referenceTurns = std::ldexp(1.0, -24);

	CheckType<double>("double", model, table, dGains, exact);
	CheckType<float>("float", model, table, dGains, floatingPoint);
	CheckType<IQ<24, 64>>("IQ<24, 64>", model, table, dGains, iq);

	return FOCCheck::Finish();
}
