#include "ClosedLoopHarness.h"
#include <Utilities/Math/FOC/Modules/Angle/SensorlessSmo.h>
#include <complex>
#include <cstdio>


// The sensorless angle on the maxon plant at a constant speed. The plant is the PMSM of the Simulation library with the maxon EC 45
// flat 251601 values (sourced, 24 V), a rotor of 1000 times the catalogue inertia (the speed changes by less than 1 % in the run) started
// at 300 rad/s mechanical. The stator voltage is the command (vd, vq) = (0, 10 V) turned to the stator frame at the tick's angle and
// held over the tick (SetStationaryVoltage); the estimator is fed the same command and that angle, as the loop would. The transfer
// table covers the electrical speed up to 1000 turns per second.
//
// Bound (turns of the compensated angle over the settled window, derived before the run):
//   speed: the held speed of a period is the speed of the period before the one it is applied in, so it lags the true speed by about
//     2 ratio = 80 ticks. The electrical acceleration is p times the mechanical one: torque 1.5 p psi iq = 0.237 N m, so 17.6 rad/s^2
//     mechanical, 140.6 rad/s^2 electrical, which is 5.6e-8 turn per tick per tick. The speed error is at most 80 * 5.6e-8 = 4.5e-6 turn
//     per tick, and the lag's slope in w is at most 2.5 turn per turn (the secant of the closed form between 0.0098 and 0.0192): the
//     term is 1.2e-5 turn.
//   plant: the RK4 integration with four substeps (h = 12.5 us) of the rotating EMF: per tick at most 4 h^5 / 120 * W^4 * (psi w / L)
//     = 7e-10 A (W = 2400 rad/s, psi w / L = 2e4 A/s), over 4000 ticks 3e-6 A, about 1e-6 turn of angle at 0.8 pu. The term is 1e-6.
//     Measured: 4 against 64 substeps differ by 3e-9 turn.
//   table: the lag is the table's linear interpolation, with the interpolation bound B of the build (SmoExactTable::lagBound, 1.0e-7
//     turn for this configuration: 128 intervals, a step of 3.9e-4 turn per tick, and sup|lag''| of 5.3 from the closed form on the grid
//     plus the third-derivative remainder, in the header).
//   number type (derived): float 3e-7 turn, from the float rounding of the entries (2^-24 relative, 1e-8 turn for entries of 0.4), the
//     float atan2 (5e-7 rad, 8e-8 turn), and the roundings of the sums and of the Fraction (6e-8 turn). IQ24 2.2e-6 turn: the IQ atan2 of
//     the observer, 1.15e-5 rad (1.8e-6 turn, measured by the sweep of IQAtan2.h), and the same roundings. Double 1e-12 turn.
//   boundary layer: inside it the observer is exactly the linear model of SensorlessSmo.h (no term). Its margin is checked in the test:
//     E0 |den| / (|c| G |Q - 1 + K| |E|) > 1, with the values of the run.
// So the bounds are 1.2e-5 + 1e-6 + B + the number type's term (3e-7 float, 2.2e-6 IQ24, 1e-12 double), with B of the build.
// The measured errors are 1.9e-6 (float), 3.8e-6 (IQ24) and 1.9e-6 (double): the IQ difference is the IQ atan2 term.
namespace {


constexpr double plantTs = 1.0 / 20000.0;
constexpr double spinSpeed = 300.0;
constexpr int spinTotal = 4000;
constexpr int spinWindow = 1000;
constexpr double commandVolts = 10.0;


constexpr FOC::SmoConfig SpinConfig() {
	return FOC::SmoConfig{
		.sampleRate = 20000.0,
		.voltageBase = 24.0,
		.currentBase = 10.0,
		.resistance = Simulation::MaxonEc45Flat251601::StatorResistance,
		.inductance = Simulation::MaxonEc45Flat251601::StatorInductance,
		.slidingGain = 0.5,
		.filterGain = 0.25,
		.errorLimit = 0.5,
		.fluxLinkage = Simulation::MaxonEc45Flat251601::FluxLinkage,
		.convergedFraction = 0.5,
		.speedRatio = 40,
		.topElectricalSpeed = 1000.0,
		.minElectricalSpeed = 50.0
	};
}


template<typename T>
using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<T>().SensorlessSmo(SpinConfig()).CurrentSense().VoltageMode().SinePwm();
}>;


template<typename T>
constexpr auto spinBuilder = FOC::LoopBuilder<T>().SensorlessSmo(SpinConfig()).CurrentSense().VoltageMode().SinePwm();


template<typename T>
const FOC::SmoTransferTable<T>& TableOf() {
	return static_cast<const FOC::Tag::SensorlessSmo::Config<T>&>(spinBuilder<T>).table;
}


template<typename T, typename Loop>
FOC::SensorlessEstimator<T>& EstimatorOf(Loop& loop) {
	return FOC::LoopAccess::template DataOf<FOC::Tag::SensorlessSmo>(loop).estimator;
}


using SpinPlant = Simulation::Plant<+[] {
	return Simulation::PlantBuilder<double>()
		.Add<Simulation::Pmsm>(Simulation::Pmsm<double>::Parameters{
			Simulation::MaxonEc45Flat251601::StatorResistance,
			Simulation::MaxonEc45Flat251601::StatorInductance,
			Simulation::MaxonEc45Flat251601::StatorInductance,
			Simulation::MaxonEc45Flat251601::FluxLinkage,
			Simulation::MaxonEc45Flat251601::PolePairs })
		.Add<Simulation::Rotor>()
			.Inertia(1000.0 * Simulation::MaxonEc45Flat251601::RotorInertia)
			.InitialSpeed(spinSpeed)
		.Add<Simulation::ConstantLoad>()
		.Add<Simulation::Inverter>()
			.DcBus(24.0)
		.Add<Simulation::CurrentSensor>()
		.Substeps(4);
}>;


// The boundary-layer margin of a run at the turns per tick w and the back EMF emf (per unit of Vb): E0 |den| / (|c| G |Q - 1 + K| emf).
// The values are those of SensorlessSmo.h, in double.
double BoundaryMargin(double w, double filterGain, double slidingGain, double errorLimit, double emf) {
	const double rs = Simulation::MaxonEc45Flat251601::StatorResistance;
	const double ls = Simulation::MaxonEc45Flat251601::StatorInductance;
	const double vb = 24.0;
	const double ib = 10.0;
	const double oneMinusF = -std::expm1(-rs * plantTs / ls);
	const double f = 1.0 - oneMinusF;
	const double g = vb / ib / rs * oneMinusF;
	const double d = 2.0 * slidingGain;
	const std::complex<double> q = std::exp(std::complex<double>(0.0, 2.0 * 3.14159265358979323846 * w));
	const double omega = 2.0 * 3.14159265358979323846 * w / plantTs;
	const std::complex<double> factor = rs * (q - f) / (std::complex<double>(rs, omega * ls) * oneMinusF);
	const std::complex<double> denominator = (q - f) * (q - 1.0 + filterGain) + g * d * ((1.0 + filterGain) * q - (1.0 - filterGain));
	const double errorPerEmf = std::abs(factor) * g * std::abs(q - 1.0 + filterGain) / std::abs(denominator);
	return errorLimit / (errorPerEmf * emf);
}


template<typename T>
void SpinChecks(const char* name, double bound) {
	Drive<T> loop;
	FOC::SensorlessEstimator<T>& estimator = EstimatorOf<T>(loop);
	const FOC::SmoTransferTable<T>& table = TableOf<T>();
	SpinPlant plant;

	double maxComp = 0;
	double maxUncomp = 0;
	for (int k = 0; k < spinTotal; k++) {
		const double thetaBefore = plant.Get<Simulation::Pmsm>().ThetaE();
		double wrapped = thetaBefore / (2.0 * 3.14159265358979323846);
		wrapped -= std::floor(wrapped);
		// The command (0, Vq) at the angle of the tick, as the stator-frame voltage InversePark(0, Vq, theta) of the stator.
		plant.Get<Simulation::Pmsm>().SetStationaryVoltage(-commandVolts * std::sin(thetaBefore), commandVolts * std::cos(thetaBefore));
		plant.Advance(plantTs);

		const Simulation::CurrentSensor<double>& sense = plant.Get<Simulation::CurrentSensor>();
		const double a = sense.PhaseA() / 10.0;
		const double b = sense.PhaseB() / 10.0;
		const T compensated = estimator.template Resolve<false>(T(0), FOCCheck::FromDouble<T>(commandVolts / 24.0),
			FOCCheck::FromDouble<T>(wrapped), FOCCheck::FromDouble<T>(a), FOCCheck::FromDouble<T>((a + 2.0 * b) / std::sqrt(3.0)), table);
		const double uncompensated = FOCCheck::ToDouble(estimator.observerAngle);

		if (k >= spinTotal - spinWindow) {
			const double trueAngle = plant.Get<Simulation::Pmsm>().ThetaE() / (2.0 * 3.14159265358979323846);
			const double trueTurns = trueAngle - std::floor(trueAngle);
			maxComp = std::fmax(maxComp, FOCCheck::CircularError(FOCCheck::ToDouble(compensated), trueTurns));
			maxUncomp = std::fmax(maxUncomp, FOCCheck::CircularError(uncompensated, trueTurns));
		}
	}

	const double w = FOCCheck::ToDouble(estimator.measure.speed) / 40.0;
	const double emf = Simulation::MaxonEc45Flat251601::FluxLinkage * spinSpeed * Simulation::MaxonEc45Flat251601::PolePairs / 24.0;
	const double margin = BoundaryMargin(w, 0.25, 0.5, 0.5, emf);

	char label[160];
	std::snprintf(label, sizeof label, "SensorlessSmo settled angle error at 300 rad/s %s", name);
	FOCCheck::Report(label, maxComp, bound, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo uncompensated angle error at 300 rad/s, for comparison %s (lag %.4g turn)", name,
		FOCCheck::ToDouble(estimator.lagTurns));
	std::printf("%s: max %.4g turn\n", label, maxUncomp);
	std::snprintf(label, sizeof label, "SensorlessSmo the estimator is converged at the end %s", name);
	FOCCheck::Expect(estimator.IsConverged(), label, __LINE__);
	std::snprintf(label, sizeof label, "SensorlessSmo boundary-layer margin above 1 (%.3g) %s", margin, name);
	FOCCheck::Expect(margin > 1.0, label, __LINE__);
}


}


int main() {
	// The table's bound of the build, a term of every bound below (a quarter of the largest second difference of the table).
	const double tableBound = FOC::SmoExactTable::Build(SpinConfig()).lagBound;
	SpinChecks<float>("float", 1.2e-5 + 1e-6 + tableBound + 3e-7);
	SpinChecks<IQ<24, 64>>("IQ24", 1.2e-5 + 1e-6 + tableBound + 2.2e-6);
	SpinChecks<double>("double", 1.2e-5 + 1e-6 + tableBound + 1e-12);

	return FOCCheck::Finish();
}
