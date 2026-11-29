#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/Simulation/Motors/MaxonEc45Flat251601.h>
#include <Utilities/Math/Simulation/Motors/Pmsm.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <limits>
#include <numbers>
#include <type_traits>


// Host checks for the current torque path (CurrentLoop, with the Decoupling option) against double references.
//
// The plant is the dq model of a permanent-magnet machine (Krause et al.), discretized exactly for a voltage held over one tick:
// x(k+1) = Phi x(k) + Gamma u(k), with x = (id, iq), A = [[-R/L, w], [-w, -R/L]], u = (vd/L, vq/L - w psi/L), Phi = exp(A Ts) and
// Gamma = integral of exp(A s) over [0, Ts], both by their series in double (the terms are below 1e-16 after 30 terms here). The
// reference controller is the positional PI of PID::Builder, in double: I(k) = I(k-1) + Ki Ts e(k), u(k) = Kp e(k) + I(k). The
// loop is fed with the currents of the reference plant (quantized to its number type), so each comparison is the arithmetic of the
// loop alone, over the same inputs. Ts = 2^-14 s, exact in float, double and IQ<24, 64>, so the sample time has no rounding.
//
// The test plant has R = 1 ohm, L = 1 mH and Ld = Lq. The gains come from the bandwidth wc = 2 pi 200 rad/s and the PI zero at
// R/L: Kp = L wc / Vbus, Ki = R wc / Vbus, with Vbus = 24 V (the loop's per-unit voltages). The maxon set (Simulation/Motors) has
// R = 0.515 ohm and L = 0.286 mH (half of the terminal values), wc = 2 pi 150 rad/s.
//
// Bounds, counted, for a run of 1000 ticks. The loop's own arithmetic has about four roundings per tick on values below 0.3, and
// the integrator carries them without damping in the comparison (the reference gets the same measurements): float, half an ulp at
// 0.3 is 1.5e-8, so 1000 x 4 x 1.5e-8 = 6e-5, and the bound is 1e-4; IQ<24, 64>, half an LSB is 3e-8, so 1000 x 4 x 3e-8 = 1.2e-4,
// and the bound is 2e-4. Continuous: the exact discrete closed loop is compared with the continuous first-order response
// i* (1 - exp(-wc t)), wc = Kp Vbus / L. The discrete pole differs by a relative wc Ts / 2 (0.04 for the test plant, 0.03 for
// the maxon set), which moves the response by at most 0.37 x 0.04 = 0.015 of i*; the bound is 0.05 i*.
// Closed form: the steady state with an integral action is the plant's, vq = R iq* / Vbus at zero speed, and the decoupled steady
// state is vd = -w L iq* / Vbus and vq = (R iq* + w psi) / Vbus. Each is compared with the converged loop, within the same bound.
// Decoupling identity: the decoupled loop and the plain loop have the same PI states (the PI sees the same errors), so their outputs
// differ by exactly -crossD dTheta iq (d) and dTheta (crossQd id + crossPsi) (q), at every tick. The bound is 1e-6 (float) and
// 2e-5 (IQ): the terms are about 0.1 in magnitude.
// Circle limit: the d axis is clipped to the radius first, then the q axis to the remaining radius; checked in closed form.


namespace {

constexpr int ticks = 1000;
constexpr double busVolts = 24.0;
constexpr double sampleTime = 1.0 / 16384.0;
constexpr double pi = std::numbers::pi;
constexpr double sqrt3 = 1.7320508075688772;
constexpr unsigned int seed = 20261202u;
constexpr int polePairs = 4;

// The test plant: R = 1 ohm, L = 1 mH, Ld = Lq (the gains of the wc = 2 pi 200 rad/s bandwidth, per unit of 24 V).
constexpr float testKp = 0.05236f;
constexpr float testKi = 52.36f;

// The maxon set: R = 0.515 ohm, L = 0.286 mH, the gains of wc = 2 pi 150 rad/s.
constexpr float maxonKp = 0.011231f;
constexpr float maxonKi = 20.227f;


// The current controllers of a configuration, each a PID::Controller of the loop's number type, with the output and integrator limits
// of the unit range (not reached by the runs, so the reference has none).
template<typename T>
using TestPid = PID::Controller<+[] {
	return PID::Builder<T>().Proportional(testKp).Integral(testKi).OutputLimits(-1.0f, 1.0f).IntegratorLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

template<typename T>
using MaxonPid = PID::Controller<+[] {
	return PID::Builder<T>().Proportional(maxonKp).Integral(maxonKi).OutputLimits(-1.0f, 1.0f).IntegratorLimits(-1.0f, 1.0f).FixedRate(16384);
}>;


// The loops: sine PWM with the current loop of the test plant, with and without the decoupling, and with the space vector modulator.
template<typename T>
using PlainLoop = FOC::Loop<+[] {
	return FOC::LoopBuilder<T>().AbsoluteSensor(polePairs).CurrentSense().template CurrentLoop<TestPid<T>, TestPid<T>>().SinePwm();
}>;

template<typename T>
using DecoupledLoop = FOC::Loop<+[] {
	return FOC::LoopBuilder<T>().AbsoluteSensor(polePairs).CurrentSense().template CurrentLoop<TestPid<T>, TestPid<T>>().SinePwm()
		.Decoupling(1e-3, 1e-3, 0.01, 16384.0, busVolts);
}>;

template<typename T>
using SpaceLoop = FOC::Loop<+[] {
	return FOC::LoopBuilder<T>().AbsoluteSensor(polePairs).CurrentSense().template CurrentLoop<TestPid<T>, TestPid<T>>().SpaceVector();
}>;

template<typename T>
using MaxonLoop = FOC::Loop<+[] {
	return FOC::LoopBuilder<T>().AbsoluteSensor(polePairs).CurrentSense().template CurrentLoop<MaxonPid<T>, MaxonPid<T>>().SinePwm();
}>;


// The exact discrete plant of the dq model over one tick. Phi and Gamma are the series of exp(A Ts) and of its integral.
struct Plant {
	double resistance = 1.0;
	double inductance = 1e-3;
	double flux = 0.0;
	double omega = 0.0; // electrical speed, rad/s
	double phi[4] = {1, 0, 0, 1};
	double gamma[4] = {0, 0, 0, 0};

	void Discretize() {
		double a[4] = {-resistance / inductance, omega, -omega, -resistance / inductance};
		// Phi = sum A^n Ts^n / n!, Gamma = sum A^n Ts^(n+1) / (n+1)!, by the terms of the series in double.
		double term[4] = {1, 0, 0, 1};
		double sum[4] = {0, 0, 0, 0};
		double integral[4] = {0, 0, 0, 0};
		for (int n = 0; n < 30; n++) {
			for (int k = 0; k < 4; k++) {
				sum[k] += term[k];
				integral[k] += term[k] * sampleTime / static_cast<double>(n + 1);
			}
			double next[4];
			next[0] = (a[0] * term[0] + a[1] * term[2]) * sampleTime / static_cast<double>(n + 1);
			next[1] = (a[0] * term[1] + a[1] * term[3]) * sampleTime / static_cast<double>(n + 1);
			next[2] = (a[2] * term[0] + a[3] * term[2]) * sampleTime / static_cast<double>(n + 1);
			next[3] = (a[2] * term[1] + a[3] * term[3]) * sampleTime / static_cast<double>(n + 1);
			for (int k = 0; k < 4; k++) {
				term[k] = next[k];
			}
		}
		for (int k = 0; k < 4; k++) {
			phi[k] = sum[k];
			gamma[k] = integral[k];
		}
	}


	// One tick with the voltages vd, vq (per unit of the bus times Vbus, V); the state is (id, iq).
	void Step(double& id, double& iq, double vd, double vq) const {
		double ud = vd / inductance;
		double uq = vq / inductance - omega * flux / inductance;
		double nextId = phi[0] * id + phi[1] * iq + gamma[0] * ud + gamma[1] * uq;
		double nextIq = phi[2] * id + phi[3] * iq + gamma[2] * ud + gamma[3] * uq;
		id = nextId;
		iq = nextIq;
	}
};


// The stationary currents of the dq currents at the electrical angle theta, and the phases of the sensor: a = alpha, b = (sqrt3 beta
// - a) / 2. The loop's electrical angle is the mechanical angle times the pole pairs, so the mechanical angle is theta / pole pairs.
template<typename T, typename LoopType>
void FeedDq(LoopType& loop, double theta, double id, double iq) {
	double alpha = id * std::cos(2.0 * pi * theta) - iq * std::sin(2.0 * pi * theta);
	double beta = id * std::sin(2.0 * pi * theta) + iq * std::cos(2.0 * pi * theta);
	T phaseA = FOCCheck::FromDouble<T>(alpha);
	T phaseB = FOCCheck::FromDouble<T>((sqrt3 * beta - FOCCheck::ToDouble(phaseA)) / 2.0);
	loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(theta / polePairs)).SetPhaseCurrents(phaseA, phaseB).Resolve();
}


// The first-order current loop: the reference plant and the controller in double, the loop fed with the same measurements.
struct Scenario {
	double resistance;
	double inductance;
	double kp;
	double ki;
	double iqReference;
};


template<typename T, typename LoopType>
void FirstOrderChecks(const char* name, const Scenario& setup, double bound) {
	LoopType loop;
	Plant plant;
	plant.resistance = setup.resistance;
	plant.inductance = setup.inductance;
	plant.Discretize();

	double id = 0.0;
	double iq = 0.0;
	double integralD = 0.0;
	double integralQ = 0.0;
	double maxLoopError = 0.0;
	double maxContinuousError = 0.0;
	const double wc = setup.kp * busVolts / setup.inductance;

	loop.SetCurrentReference(FOCCheck::FromDouble<T>(0.0), FOCCheck::FromDouble<T>(setup.iqReference));
	for (int k = 0; k < ticks; k++) {
		double measuredD = FOCCheck::Quantized<T>(id);
		double measuredQ = FOCCheck::Quantized<T>(iq);
		FeedDq<T>(loop, 0.0, measuredD, measuredQ);
		FOC::LoopState<T>& state = FOC::LoopAccess::State(loop);

		double errorD = 0.0 - measuredD;
		double errorQ = setup.iqReference - measuredQ;
		integralD += setup.ki * sampleTime * errorD;
		integralQ += setup.ki * sampleTime * errorQ;
		double outD = setup.kp * errorD + integralD;
		double outQ = setup.kp * errorQ + integralQ;

		maxLoopError = std::fmax(maxLoopError, std::fabs(FOCCheck::ToDouble(state.vd) - outD));
		maxLoopError = std::fmax(maxLoopError, std::fabs(FOCCheck::ToDouble(state.vq) - outQ));

		plant.Step(id, iq, outD * busVolts, outQ * busVolts);
		double time = (k + 1) * sampleTime;
		double continuous = setup.iqReference * (1.0 - std::exp(-wc * time));
		maxContinuousError = std::fmax(maxContinuousError, std::fabs(iq - continuous));
	}

	char label[128];
	std::snprintf(label, sizeof label, "first-order current loop against the exact discrete model %s", name);
	FOCCheck::Report(label, maxLoopError, bound, __LINE__);
	std::snprintf(label, sizeof label, "exact discrete response against the continuous first-order response %s", name);
	FOCCheck::Report(label, maxContinuousError, 0.05 * setup.iqReference, __LINE__);

	// The steady state: the integral action holds the plant at the reference, so the voltage is R iq* / Vbus.
	double steadyVoltage = setup.resistance * setup.iqReference / busVolts;
	FOC::LoopState<T>& state = FOC::LoopAccess::State(loop);
	std::snprintf(label, sizeof label, "steady state voltage R iq / Vbus %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(state.vq) - steadyVoltage), bound, __LINE__);
	std::snprintf(label, sizeof label, "steady state current settles at the reference %s", name);
	FOCCheck::Report(label, std::fabs(iq - setup.iqReference), 0.05 * setup.iqReference, __LINE__);
}


// The decoupling identity: the loops see the same errors, so they differ only by the coupling terms.
template<typename T>
void DecouplingIdentity(const char* name, double bound) {
	DecoupledLoop<T> decoupled;
	PlainLoop<T> plain;
	decoupled.SetCurrentReference(FOCCheck::FromDouble<T>(0.0), FOCCheck::FromDouble<T>(0.3));
	plain.SetCurrentReference(FOCCheck::FromDouble<T>(0.0), FOCCheck::FromDouble<T>(0.3));

	const double speed = 0.005; // turns per tick
	const double crossD = 2.0 * pi * 16384.0 * 1e-3 / busVolts;
	const double crossQd = crossD;
	const double crossPsi = 2.0 * pi * 16384.0 * 0.01 / busVolts;
	double maxError = 0.0;
	double previousTheta = 0.0;

	for (int k = 0; k < ticks; k++) {
		double theta = std::fmod(k * speed, 1.0);
		// The measured currents are centred on the references, so the PI outputs stay small and the outputs stay inside the circle.
		double id = 0.1 * std::sin(0.1 * k);
		double iq = 0.3 + 0.1 * std::cos(0.013 * k);
		double measuredD = FOCCheck::Quantized<T>(id);
		double measuredQ = FOCCheck::Quantized<T>(iq);
		FeedDq<T>(decoupled, theta, measuredD, measuredQ);
		FeedDq<T>(plain, theta, measuredD, measuredQ);
		FOC::LoopState<T>& withTerms = FOC::LoopAccess::State(decoupled);
		FOC::LoopState<T>& without = FOC::LoopAccess::State(plain);

		// The loop sees the angle of the quantized mechanical angle times the pole pairs, so the speed of the tick is that difference.
		double quantized = std::fmod(polePairs * FOCCheck::Quantized<T>(theta / polePairs), 1.0);
		double perTick = quantized - previousTheta;
		if (perTick > 0.5) {
			perTick -= 1.0;
		} else if (perTick < -0.5) {
			perTick += 1.0;
		}
		previousTheta = quantized;
		double expectedD = -crossD * perTick * FOCCheck::ToDouble(FOCCheck::FromDouble<T>(measuredQ));
		double expectedQ = perTick * (crossQd * FOCCheck::ToDouble(FOCCheck::FromDouble<T>(measuredD)) + crossPsi);
		maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(withTerms.vd) - FOCCheck::ToDouble(without.vd) - expectedD));
		maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(withTerms.vq) - FOCCheck::ToDouble(without.vq) - expectedQ));
	}

	char label[128];
	std::snprintf(label, sizeof label, "decoupling adds -w Lq iq and w (Ld id + psi) to the plain loop %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);
}


// The circle limit in closed form: with the measured currents zero, the references set the PI outputs at the first tick.
template<typename T, typename LoopType>
void CircleChecks(const char* name, double limit, double bound) {
	LoopType loop;
	loop.SetCurrentReference(FOCCheck::FromDouble<T>(12.0), FOCCheck::FromDouble<T>(0.0));
	FeedDq<T>(loop, 0.0, 0.0, 0.0);
	FOC::LoopState<T>& clipped = FOC::LoopAccess::State(loop);

	char label[128];
	std::snprintf(label, sizeof label, "d axis beyond the limit is clipped to the radius, q axis zero %s", name);
	bool dFirst = std::fabs(FOCCheck::ToDouble(clipped.vd) - limit) <= bound && std::fabs(FOCCheck::ToDouble(clipped.vq)) <= bound;
	FOCCheck::Expect(dFirst, label, __LINE__);

	// The references of the d axis and the q axis give a point inside the circle for the d axis and beyond it for the q axis.
	LoopType radial;
	radial.SetCurrentReference(FOCCheck::FromDouble<T>(6.0), FOCCheck::FromDouble<T>(10.0));
	FeedDq<T>(radial, 0.0, 0.0, 0.0);
	FOC::LoopState<T>& state = FOC::LoopAccess::State(radial);
	double vd = FOCCheck::ToDouble(state.vd);
	double vq = FOCCheck::ToDouble(state.vq);
	double radius = std::sqrt(vd * vd + vq * vq);
	std::snprintf(label, sizeof label, "output on the circle of the limit, radius %s", name);
	FOCCheck::Report(label, std::fabs(radius - limit), bound, __LINE__);
	std::snprintf(label, sizeof label, "q axis takes the remaining radius %s", name);
	FOCCheck::Report(label, std::fabs(vq - std::sqrt(limit * limit - vd * vd)), bound, __LINE__);
}


// Steady state with decoupling and speed: the closed form of the voltages for the reference (0, iq*) at speed w.
template<typename T>
void DecoupledSteadyChecks(const char* name, double bound) {
	DecoupledLoop<T> loop;
	Plant plant;
	plant.resistance = 1.0;
	plant.inductance = 1e-3;
	plant.flux = 0.01;
	plant.omega = 2.0 * pi * 0.005 * 16384.0;
	plant.Discretize();

	const double referenceQ = 0.3;
	loop.SetCurrentReference(FOCCheck::FromDouble<T>(0.0), FOCCheck::FromDouble<T>(referenceQ));
	double id = 0.0;
	double iq = 0.0;
	for (int k = 0; k < ticks; k++) {
		double theta = std::fmod(k * 0.005, 1.0);
		FeedDq<T>(loop, theta, FOCCheck::Quantized<T>(id), FOCCheck::Quantized<T>(iq));
		FOC::LoopState<T>& state = FOC::LoopAccess::State(loop);
		plant.Step(id, iq, FOCCheck::ToDouble(state.vd) * busVolts, FOCCheck::ToDouble(state.vq) * busVolts);
	}

	// The closed form at the steady state: vd = -w L iq* / Vbus and vq = (R iq* + w psi) / Vbus, per unit.
	double w = plant.omega;
	double closedD = -w * 1e-3 * referenceQ / busVolts;
	double closedQ = (1.0 * referenceQ + w * 0.01) / busVolts;
	FOC::LoopState<T>& state = FOC::LoopAccess::State(loop);
	char label[128];
	std::snprintf(label, sizeof label, "decoupled steady state voltage d axis, closed form %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(state.vd) - closedD), bound, __LINE__);
	std::snprintf(label, sizeof label, "decoupled steady state voltage q axis, closed form %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(state.vq) - closedQ), bound, __LINE__);
	std::snprintf(label, sizeof label, "decoupled steady state current d axis is zero %s", name);
	FOCCheck::Report(label, std::fabs(id), 0.05 * referenceQ, __LINE__);
	std::snprintf(label, sizeof label, "decoupled steady state current q axis is the reference %s", name);
	FOCCheck::Report(label, std::fabs(iq - referenceQ), 0.05 * referenceQ, __LINE__);
}


// The float and IQ loops against the double loop, over the same inputs (quantized to each type).
template<typename T>
void PrecisionChecks(const char* name, double bound) {
	DecoupledLoop<double> referenceDecoupled;
	DecoupledLoop<T> loop;
	referenceDecoupled.SetCurrentReference(0.0, 0.3);
	loop.SetCurrentReference(FOCCheck::FromDouble<T>(0.0), FOCCheck::FromDouble<T>(0.3));

	double maxError = 0.0;
	for (int k = 0; k < ticks; k++) {
		double theta = std::fmod(k * 0.005, 1.0);
		double id = 0.3 * std::sin(0.01 * k);
		double iq = 0.3 * std::cos(0.013 * k) + 0.05;
		double measuredD = FOCCheck::Quantized<T>(id);
		double measuredQ = FOCCheck::Quantized<T>(iq);
		FeedDq<double>(referenceDecoupled, theta, measuredD, measuredQ);
		FeedDq<T>(loop, theta, measuredD, measuredQ);

		FOC::LoopState<double>& want = FOC::LoopAccess::State(referenceDecoupled);
		FOC::LoopState<T>& got = FOC::LoopAccess::State(loop);
		maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(got.vd) - want.vd));
		maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(got.vq) - want.vq));
	}

	char label[128];
	std::snprintf(label, sizeof label, "decoupled current loop against the double loop %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);
}


// A non-finite reference or phase current gives the zero vector for its tick (float and double), and the next finite tick resumes.
template<typename T>
void NonFiniteInputChecks(const char* name) {
	const T nan = std::numeric_limits<T>::quiet_NaN();
	const T infinite = std::numeric_limits<T>::infinity();
	PlainLoop<T> loop;
	char label[128];

	auto allHalf = [&]() {
		FOC::LoopOut<T> out = loop.Get();
		bool half = true;
		for (T duty : out.duty) {
			half = half && duty == T(0.5);
		}
		return half;
	};

	loop.SetCurrentReference(nan, T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	std::snprintf(label, sizeof label, "NaN current reference gives the zero vector %s", name);
	FOCCheck::Expect(allHalf(), label, __LINE__);

	loop.SetCurrentReference(T(0), infinite).SetPhaseCurrents(T(0), T(0)).Resolve();
	std::snprintf(label, sizeof label, "infinite current reference gives the zero vector %s", name);
	FOCCheck::Expect(allHalf(), label, __LINE__);

	loop.SetCurrentReference(T(0), T(0)).SetPhaseCurrents(nan, T(0)).Resolve();
	std::snprintf(label, sizeof label, "NaN phase current gives the zero vector %s", name);
	FOCCheck::Expect(allHalf(), label, __LINE__);

	loop.SetPhaseCurrents(T(0), -infinite).Resolve();
	std::snprintf(label, sizeof label, "infinite phase current gives the zero vector %s", name);
	FOCCheck::Expect(allHalf(), label, __LINE__);

	loop.SetCurrentReference(T(0.1), T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	std::snprintf(label, sizeof label, "finite tick after non-finite inputs resumes %s", name);
	FOCCheck::Expect(!allHalf(), label, __LINE__);
}


// The maxon set: the step of the first-order check, then the torque 1.5 p psi iq of the sourced values for the steady current.
void MaxonChecks() {
	namespace Maxon = Simulation::MaxonEc45Flat251601;
	const double resistance = Maxon::StatorResistance;
	const double inductance = Maxon::StatorInductance;
	const double currentAmplitude = 2.0;
	const double iqReference = 2.0 / std::sqrt(3.0) * currentAmplitude; // iq = (2 / sqrt3) I, the catalogue's block-commutation current

	Scenario setup{resistance, inductance, maxonKp, maxonKi, iqReference};
	FirstOrderChecks<float, MaxonLoop<float>>("float, maxon set", setup, 1e-4);
	FirstOrderChecks<IQ<24, 64>, MaxonLoop<IQ<24, 64>>>("IQ24 table 64, maxon set", setup, 2e-4);

	// The torque of the steady current on the rotor: 1.5 p psi iq, which is ke I for the sourced set.
	Simulation::Pmsm<double>::Parameters parameters;
	parameters.resistance = resistance;
	parameters.ld = inductance;
	parameters.lq = inductance;
	parameters.psi = Maxon::FluxLinkage;
	parameters.polePairs = Maxon::PolePairs;
	Simulation::Pmsm<double> machine(parameters);
	struct Bus {
		double voltageD = 0;
		double voltageQ = 0;
		double currentD = 0;
		double currentQ = 0;
		double thetaE = 0;
		double torque = 0;
	} bus;
	const double state[3] = {0.0, iqReference, 0.0};
	machine.Publish(state, bus);
	double catalogueTorque = Maxon::TorqueConstant * currentAmplitude;
	char label[128];
	std::snprintf(label, sizeof label, "torque 1.5 p psi iq of the sourced set is ke I for I = 2 A");
	FOCCheck::Report(label, std::fabs(bus.torque - catalogueTorque), 1e-9, __LINE__);
}

}


int main() {
	// Plant of the test: the exact discrete model against the double reference, with the zero-speed plant (no flux, no speed).
	FirstOrderChecks<float, PlainLoop<float>>("float", Scenario{1.0, 1e-3, testKp, testKi, 1.0}, 1e-4);
	FirstOrderChecks<IQ<24, 64>, PlainLoop<IQ<24, 64>>>("IQ24 table 64", Scenario{1.0, 1e-3, testKp, testKi, 1.0}, 2e-4);

	DecouplingIdentity<float>("float", 1e-6);
	DecouplingIdentity<IQ<24, 64>>("IQ24 table 64", 2e-5);
	DecoupledSteadyChecks<float>("float", 2e-5);
	DecoupledSteadyChecks<IQ<24, 64>>("IQ24 table 64", 2e-4);

	CircleChecks<float, PlainLoop<float>>("float, sine PWM", 0.5, 1e-6);
	CircleChecks<float, SpaceLoop<float>>("float, space vector", 0.5773502691896258, 1e-6);
	CircleChecks<IQ<24, 64>, PlainLoop<IQ<24, 64>>>("IQ24 table 64, sine PWM", 0.5, 1e-4);

	PrecisionChecks<float>("float", 5e-5);
	PrecisionChecks<IQ<24, 64>>("IQ24 table 64", 5e-4);

	NonFiniteInputChecks<float>("float");
	NonFiniteInputChecks<double>("double");

	MaxonChecks();

	return FOCCheck::Finish();
}
