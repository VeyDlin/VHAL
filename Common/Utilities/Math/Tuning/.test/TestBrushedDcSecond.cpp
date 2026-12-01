#include <VHAL.h>
#include <Utilities/Math/Simulation/Motors/MaxonEc45Flat251601.h>
#include <Utilities/Math/Tuning/Model/StepFitter.h>
#include <Utilities/Math/Tuning/Rule.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the autotuner on a second identification target: the brushed DC speed response to a voltage step. The plant is the
// maxon EC 45 flat set (25 C, 24 V) in the brushed-equivalent form of the PID closed-loop test: the terminal circuit R = 1.03 ohm,
// L = 0.572 mH, the torque constant Kt = 33.5 mN m/A and the rotor inertia J = 1.35e-5 kg m^2 (catalogue lines 10 to 16, as read in
// Simulation/Motors/MaxonEc45Flat251601.h). With no load,
//
//   L di/dt = u - R i - Kt w,   J dw/dt = Kt i,
//
// so the speed from the voltage is w = Kt u / (a2 s^2 + a1 s + a0) with a2 = L J, a1 = R J and a0 = Kt^2. The poles are real: the
// mechanical pole is about -85 rad/s and the electrical pole about -1716 rad/s. The response is second order, not first order, so the
// first-order plus dead-time model of the step fit is an approximation, and its residual is reported.
//
// The step response, derived by partial fractions of Kt u / (s (a2 s^2 + a1 s + a0)) with a step u = V: with the poles p1 and p2 of
// a2 s^2 + a1 s + a0,
//
//   w(t) = (Kt V / a0) (1 + (p2 exp(p1 t) - p1 exp(p2 t)) / (p1 - p2)),
//
// which is zero at t = 0 and tends to Kt V / a0 = V / Kt. The record is 200 samples at 1 kHz after the step of 6 V.
//
// The fit, measured. The least-squares fit of the StepFitter (grid 16 by 16) gives a gain of 29.89 rad/s per volt against the exact DC
// gain 1 / Kt = 29.85 rad/s per volt (0.12 percent), a time constant of 12.5 samples and a dead time of zero samples. The residual is
// reported as the root mean square of the record minus the fitted response, in the fitter's own convention (backward-Euler first order,
// dead time in whole samples): 2.77 rad/s, which is 1.5 percent of the step's final value. The requirement is 5 percent of the final
// value; it is a requirement, and the fit's error is not derived.
//
// SIMC, the PI rule of Skogestad (2003) on the fitted model in seconds. The dead time is zero, so the closed-loop time constant tauc is
// one sample, the smallest the fit resolves; any positive tauc gives a valid rule, and this choice is stated, not sourced.
//
// Stability of the SIMC loop on the second-order plant, derived. The PI law u = Kp e + Ki integral(e) on the speed error closes the loop
// with the denominator a2 s^3 + a1 s^2 + (a0 + Kt Kp) s + Kt Ki. Routh's conditions for a cubic are that all coefficients are positive and
// a1 (a0 + Kt Kp) > a2 Kt Ki. The check is made on the sourced set, not on the fitted model. The loop is also simulated, with Euler steps
// of 1 microsecond, for 0.3 s after a step of 20 rad/s: the command stays within the 24 V supply, and the speed settles within 2 percent.


namespace {


constexpr double resistance = Simulation::MaxonEc45Flat251601::TerminalResistance;
constexpr double inductance = Simulation::MaxonEc45Flat251601::TerminalInductance;
constexpr double torqueConstant = Simulation::MaxonEc45Flat251601::TorqueConstant;
constexpr double inertia = Simulation::MaxonEc45Flat251601::RotorInertia;
constexpr double nominalVoltage = Simulation::MaxonEc45Flat251601::NominalVoltage;
constexpr double stepVolts = 6.0;
constexpr double sampleTime = 1e-3;
constexpr int sampleCount = 200;
constexpr double residualRequirement = 0.05;
constexpr double simulationStep = 1e-6;
constexpr int simulationSteps = 300000;
constexpr double reference = 20.0;


const double a2 = inductance * inertia;
const double a1 = resistance * inertia;
const double a0 = torqueConstant * torqueConstant;


// The fit at 1 kHz, so the model it returns is in seconds.
using Fit = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<double>().Step(6.0).Samples(200).Grid(16, 16).FixedRate(1000);
}>;


// The speed of the step response at time t, from the partial fractions above.
double SpeedStep(double time) {
	const double discriminant = std::sqrt(a1 * a1 - 4.0 * a2 * a0);
	const double p1 = (-a1 + discriminant) / (2.0 * a2);
	const double p2 = (-a1 - discriminant) / (2.0 * a2);
	return (torqueConstant * stepVolts / a0) * (1.0 + (p2 * std::exp(p1 * time) - p1 * std::exp(p2 * time)) / (p1 - p2));
}


// The residual's model: backward-Euler first order with the fit's gain, and its time constant and dead time in whole samples. The model is
// in seconds, so the samples are the seconds over the sample time.
double ResidualRms(const Tuning::Fopdt<double>& model, const double* record) {
	const double timeConstantSamples = model.timeConstant / sampleTime;
	const double pole = timeConstantSamples / (timeConstantSamples + 1.0);
	const int dead = static_cast<int>(std::lround(model.deadTime / sampleTime));
	double squares = 0.0;
	double response = 0.0;
	for (int n = 0; n < sampleCount; n = n + 1) {
		if (n < dead) {
			response = 0.0;
		} else {
			response = pole * response + (1.0 - pole) * model.gain * stepVolts;
		}
		const double difference = record[n] - response;
		squares = squares + difference * difference;
	}
	return std::sqrt(squares / static_cast<double>(sampleCount));
}


}


int main() {
	double record[sampleCount];
	for (int n = 0; n < sampleCount; n = n + 1) {
		record[n] = SpeedStep(static_cast<double>(n) * sampleTime);
	}

	Fit fit;
	for (int n = 0; n < sampleCount; n = n + 1) {
		fit.Step(record[n]);
	}
	int guard = 0;
	while (fit.State() == Tuning::StepFitState::fitting && guard < 100000) {
		fit.Step(0.0);
		guard = guard + 1;
	}
	VHAL_CHECK(fit.State() == Tuning::StepFitState::done);

	const Tuning::Fopdt<double> model = fit.Model();
	const double dcGain = 1.0 / torqueConstant;
	// The bound is one percent of the DC gain, a requirement with a margin of about eight times the measured 0.12 percent. It is not derived.
	VHAL_CHECK(std::fabs(model.gain - dcGain) <= 0.01 * dcGain);

	const double finalValue = torqueConstant * stepVolts / a0;
	const double residualRelative = ResidualRms(model, record) / finalValue;
	VHAL_CHECK(residualRelative <= residualRequirement);

	// SIMC on the model in seconds. The dead time is zero, so tauc is one sample.
	const double deadTime = model.deadTime;
	const double closedLoopTime = deadTime > 0.0 ? deadTime : sampleTime;
	const Tuning::Gains<double, Tuning::Form::PI> gains = Tuning::Rule::Simc<double, Tuning::Form::PI>(model, closedLoopTime);
	const double expectedProportional = model.timeConstant / (model.gain * closedLoopTime);
	const double expectedIntegral = expectedProportional / std::fmin(model.timeConstant, 4.0 * (closedLoopTime + deadTime));
	VHAL_CHECK(std::fabs(gains.proportional - expectedProportional) <= 1e-9 * expectedProportional);
	VHAL_CHECK(std::fabs(gains.integral - expectedIntegral) <= 1e-9 * expectedIntegral);

	// Routh on the sourced plant, with the PI gains of the rule.
	const double c1 = a0 + torqueConstant * gains.proportional;
	const double c0 = torqueConstant * gains.integral;
	VHAL_CHECK(c1 > 0.0 && c0 > 0.0);
	VHAL_CHECK(a1 * c1 > a2 * c0);

	// The loop, simulated on the plant with the same gains.
	double current = 0.0;
	double speed = 0.0;
	double integral = 0.0;
	double maxCommand = 0.0;
	for (int k = 0; k < simulationSteps; k = k + 1) {
		const double error = reference - speed;
		const double command = gains.proportional * error + gains.integral * integral;
		if (std::fabs(command) > maxCommand) {
			maxCommand = std::fabs(command);
		}
		integral = integral + error * simulationStep;
		current = current + simulationStep * (command - resistance * current - torqueConstant * speed) / inductance;
		speed = speed + simulationStep * torqueConstant * current / inertia;
	}
	// The command stays within the supply, and the speed settles within 2 percent after 0.3 s: a requirement of the header, not derived.
	VHAL_CHECK(maxCommand <= nominalVoltage);
	VHAL_CHECK(std::fabs(speed - reference) <= 0.02 * reference);

	return VhalCheck::Finish("TestBrushedDcSecond");
}
