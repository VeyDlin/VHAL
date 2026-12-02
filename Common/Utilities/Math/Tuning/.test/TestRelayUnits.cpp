#include <VHAL.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/Tuning/Apply.h>
#include <Utilities/Math/Tuning/Gains.h>
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>
#include <Utilities/Math/Tuning/Rule.h>
#include <Utilities/Math/Tuning/Ultimate.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <numbers>


// Host test of the units from the relay tuner to the PID controller. The relay tuner runs at 1 kHz on a sine of amplitude 2 with a period
// of 100 ticks, so its period is 0.1 s and its gain is Ku = 4 / (pi 2) (TestRelayTuner has the derivation). The Ziegler-Nichols PID rule
// gives Kp = Ku / 1.7, Ti = Pu / 2 and Td = Pu / 8 (Rule.h). The PID controller stores its integral and derivative gains per second, so
// the controller's integral gain is Ki = Kp / Ti = 2 Kp / Pu and its derivative gain is Kd = Kp Td = Kp Pu / 8, both in the units of the
// seconds of Pu.
//
// Expected first output, derived. With a reference of 3 and a feedback of zero, the first output is Kp 3 + Ki Ts 3 + Kd 3 / Ts with
// Ts = 1 / 1000 s. The closed forms are Kp = 0.374482, Ki = 7.48964 per second and Kd = 0.00468102 s, so the output is
// 1.123446 + 0.0224689 + 14.04306 = 15.18898. A period taken in ticks would make the integral term 1000 times smaller and the derivative
// term 1000 times larger, which the bound catches.
//
// Bounds, derived before the run. The gains are float: the relay's gain and period carry one rounding each of 2^-24 relative, and the
// rule and the controller a few more. The output is a sum of three terms of at most 14.1, so each float operation adds at most
// 2^-24 * 15.2 = 9.1e-7, and there are at most six of them. The bound is 1e-5, with a margin for the relay's own rounding of 2^-24 on the
// gain.


namespace {


constexpr int samplePeriod = 100;
constexpr double sineAmplitude = 2.0;
constexpr double pi = std::numbers::pi;


// The tuner at 1 kHz: a relay of amplitude 1, hysteresis 0.5, no bias, three cycles after one settled cycle.
using Tuner = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(1.0f, 0.5f, 0.0f)
		.Measure(3, 1)
		.Timeout(10000)
		.FixedRate(1000.0f);
}>;


// A PID controller with the three modules and all gains zero, at 1 kHz.
using Tuned = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(0.0f)
		.Derivative(0.0f)
		.FixedRate(1000);
}>;


float Sine(int tick) {
	return static_cast<float>(sineAmplitude * std::sin(2.0 * pi * tick / samplePeriod));
}


// The first output for a reference of three and a feedback of zero.
float FirstOutput(Tuned& controller) {
	controller.SetReference(3.0f).SetFeedback(0.0f).Resolve();
	return controller.Get();
}


void CheckZieglerNicholsPidReachesTheController() {
	Tuner tuner;
	for (int tick = 0; tuner.State() == Tuning::RelayState::running && tick < 2000; ++tick) {
		tuner.Step(Sine(tick));
	}
	VHAL_CHECK(tuner.State() == Tuning::RelayState::done);

	const Tuning::Ultimate<float> ultimate = tuner.Result();
	VHAL_CHECK_NEAR(ultimate.period, 0.1, 1e-8);

	const Tuning::Gains<float, Tuning::Form::PID> gains = Tuning::Rule::ZieglerNichols<float, Tuning::Form::PID>(ultimate.gain, ultimate.period);
	const double ku = 4.0 / (pi * sineAmplitude);
	const double kp = ku / 1.7;
	VHAL_CHECK_NEAR(gains.proportional, kp, 1e-6 * kp);
	VHAL_CHECK_NEAR(gains.integral, 2.0 * kp / 0.1, 1e-6 * 2.0 * kp / 0.1);
	VHAL_CHECK_NEAR(gains.derivative, kp * 0.1 / 8.0, 1e-6 * kp * 0.1 / 8.0);

	Tuned tuned;
	VHAL_CHECK(Tuning::ApplyGains(tuned, gains) == ResultStatus::ok);
	const double expectedOutput = 3.0 * kp + 3.0 * (2.0 * kp / 0.1) * 0.001 + 3.0 * 1000.0 * (kp * 0.1 / 8.0);
	VHAL_CHECK_NEAR(FirstOutput(tuned), expectedOutput, 1e-5);
}


}


int main() {
	CheckZieglerNicholsPidReachesTheController();
	return VhalCheck::Finish("TestRelayUnits");
}
