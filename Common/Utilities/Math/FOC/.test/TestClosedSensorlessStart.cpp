#include "ClosedLoopHarness.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/PID/Controller.h>
#include <cmath>
#include <cstdio>
#include <type_traits>


// Closed-loop checks of the sensorless start on the maxon plant of the harness, in three parts. This file starts with the plant side of
// the start: the stationary hold of the inverter and the calibrated phase-current sense.
//
// (S) The sense. The plant's phase sensor has an offset of 0.3 A on phase A, -0.2 A on phase B and a gain error of 5 % on both phases,
// so the measured current is 1.05 i + offset. The loop's CurrentSense is calibrated to that: the offsets in per unit of CurrentBase and the
// gain 1 / 1.05 on each phase. The loop runs a current loop (AbsoluteSensor, CurrentSense, CurrentLoop, SinePwm) on the stationary hold
// (VoltageHold::stationary) with iq stepped to 0.1 per unit, so the rotor turns under the hold. Each tick, the loop's stationary currents
// (alpha, beta, per unit of CurrentBase) are compared with the plant's true ones at the same instant, the stationary currents of the
// plant's dq currents at its angle, which the loop reads on the next tick. The sensor latches at the end of each tick, so the first tick
// reads the unlatched value (zero, without the offset) and is not compared; from the second tick on the reading is the plant's.
//   The bound, derived before the run. Each value is formed in T by one of the following: the rounding of the measured phase current the
//   harness passes (one rounding of a value of at most 0.5 per unit, half an LSB of the number type for an IQ, u = 2^-24 times the value
//   for a float), the subtraction of the offset, the gain (a multiply by 1 / 1.05, rounded once), and the Clarke transform (one product and
//   one sum, each rounded). For a float that is about 8 roundings of at most 0.5 per unit, 8 u 0.5 = 2.4e-7 per unit, bounded by 3e-7. For
//   an IQ<24, 64> each rounding is half an LSB, 2^-25 = 3e-8, so 8 roundings give 2.4e-7, bounded by 4e-7. A double is exact to its
//   unit roundoff: 1e-12. The uncalibrated loop reads the sensor error itself: its alpha reads the offset of phase A (0.3 A, 0.03 per
//   unit) on top of the gain error, so its largest error must exceed 0.01 per unit (a check that the calibration is in the path).
namespace {


constexpr int senseTicks = 1000;
constexpr double senseReference = 0.1;
constexpr double offsetPhaseA = 0.3;
constexpr double offsetPhaseB = -0.2;
constexpr double gainError = 0.05;


template<typename T>
using SenseCurrentPid = PID::Controller<+[] {
	return PID::Builder<T>()
		.Proportional(ClosedLoop::LoopCurrentProportional())
		.Integral(ClosedLoop::LoopCurrentIntegral())
		.OutputLimits(-ClosedLoop::currentOutputLimit, ClosedLoop::currentOutputLimit)
		.IntegratorLimits(-ClosedLoop::currentIntegratorLimit, ClosedLoop::currentIntegratorLimit)
		.Tracking()
		.FixedRate(20000);
}>;


template<typename T>
using SenseLoop = FOC::Loop<+[] {
	return FOC::LoopBuilder<T>()
		.AbsoluteSensor(ClosedLoop::polePairs)
		.CurrentSense()
		.template CurrentLoop<SenseCurrentPid<T>, SenseCurrentPid<T>>()
		.SinePwm();
}>;


// The largest error of the loop's stationary currents against the plant's true ones over a run on the stationary hold. The plant's sensor
// has the error of the constants above; the loop is calibrated to it when calibrated is true.
template<typename T>
double SenseError(bool calibrated) {
	ClosedLoop::Plant plant;
	ClosedLoop::SetSenseError(plant, offsetPhaseA, offsetPhaseB, gainError);
	SenseLoop<T> loop;
	if (calibrated) {
		ClosedLoop::CalibrateSense(loop, offsetPhaseA, offsetPhaseB, gainError);
	}
	loop.SetCurrentReference(FOCCheck::FromDouble<T>(0.0), FOCCheck::FromDouble<T>(senseReference));

	double largest = 0.0;
	for (int tick = 0; tick < senseTicks; tick++) {
		const Simulation::Pmsm<double>& motor = plant.template Get<Simulation::Pmsm>();
		const double id = motor.CurrentD();
		const double iq = motor.CurrentQ();
		const double theta = motor.ThetaE();
		const double trueAlpha = (id * std::cos(theta) - iq * std::sin(theta)) / ClosedLoop::currentBase;
		const double trueBeta = (id * std::sin(theta) + iq * std::cos(theta)) / ClosedLoop::currentBase;

		ClosedLoop::Tick<ClosedLoop::VoltageHold::stationary>(plant, loop);

		const typename FOC::Tag::CurrentSense::template Data<T, typename SenseLoop<T>::Config>& sense =
			FOC::LoopAccess::template ConstDataOf<FOC::Tag::CurrentSense>(loop);
		const double alpha = FOCCheck::ToDouble(sense.alpha);
		const double beta = FOCCheck::ToDouble(sense.beta);
		// The sensor latches at the end of each tick, so the first tick reads the unlatched value (zero, without the offset): the first
		// reading is not compared.
		if (tick > 0) {
			largest = std::fmax(largest, std::fabs(alpha - trueAlpha));
			largest = std::fmax(largest, std::fabs(beta - trueBeta));
		}
	}
	return largest;
}


template<typename T>
void SenseChecks(const char* name, double bound) {
	const double calibrated = SenseError<T>(true);
	const double uncalibrated = SenseError<T>(false);

	char label[160];
	std::snprintf(label, sizeof label, "%s the calibrated sense reads the plant's stationary currents", name);
	FOCCheck::Report(label, calibrated, bound, __LINE__);
	std::snprintf(label, sizeof label, "%s the uncalibrated sense reads the sensor error (largest %.3g per unit)", name, uncalibrated);
	FOCCheck::Expect(uncalibrated > 0.01, label, __LINE__);
}


}


int main() {
	SenseChecks<float>("float", 3e-7);
	SenseChecks<IQ<24, 64>>("IQ24", 4e-7);
	SenseChecks<double>("double", 1e-12);
	return FOCCheck::Finish();
}
