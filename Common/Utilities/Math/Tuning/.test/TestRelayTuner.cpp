#include <VHAL.h>
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>
#include <VhalCheck.h>
#include <cmath>
#include <limits>
#include <numbers>


// Host tests of the relay tuner. The input is a sine of amplitude a, sampled at whole ticks with a period of 100 ticks, so each
// oscillation has an exact integer period, and the relay sees it as the oscillation of its loop. The expected values are the
// closed forms of the describing function: Ku = 4 d / (pi a) for the relay amplitude d (Astrom and Murray, Feedback Systems,
// Chapter 10, Describing Functions, eqs. (10.18) and (10.19), and Example 10.12, printed pages 10-26 and 10-27: the first harmonic of
// the relay output is 4 b / pi, and |N(a)| = 4 b / (pi a) for any hysteresis below a).
//
// Bounds, derived before the run:
// - The period is an integer count of ticks, so the mean of the cycles is exact in float. The result is in seconds at 1 kHz: one
//   rounding of 100 / 1000 = 0.1, at most 2^-24 * 0.1 = 6e-9 in float. The bound is 1e-8 seconds.
// - The gain: the sine's peak samples are exactly 2.0 and -2.0 after the rounding to float (the sine of pi / 2 is 1 in double), so the
//   amplitude is exact. The gain is (4 / pi) times the ratio 0.5, two roundings of 2^-24 on a value below 1: 1.2e-7. The bound is 1e-6.
// - The quality: the cycles repeat the same samples, so the spread of the periods and of the amplitudes is exactly zero. The bound is
//   1e-6.


namespace {


constexpr int samplePeriod = 100;
constexpr double sineAmplitude = 2.0;


// The tick rate of the loop is 1 kHz, so the period of 100 ticks is 0.1 s.
using Tuner = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(1.0f, 0.5f, 0.0f)
		.Measure(3, 1)
		.Timeout(10000)
		.FixedRate(1000.0f);
}>;

using ShortTuner = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(1.0f, 0.5f, 0.0f)
		.Measure(3, 1)
		.Timeout(50)
		.FixedRate(1000.0f);
}>;

using BiasTuner = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(1.0f, 0.5f, 0.25f)
		.Measure(3, 1)
		.Timeout(10000)
		.FixedRate(1000.0f);
}>;


float Sine(double amplitude, int tick) {
	return static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * tick / samplePeriod));
}


// The first tick at which the sine rises through +0.5 after it has fallen through -0.5: the first switch of the relay to high.
int FirstRise(double amplitude) {
	bool fell = false;
	for (int tick = 0;; ++tick) {
		float value = Sine(amplitude, tick);
		if (value < -0.5f) {
			fell = true;
		} else if (fell && value > 0.5f) {
			return tick;
		}
	}
}


// The first tick at which the sine falls through -0.5.
int FirstFall(double amplitude) {
	for (int tick = 0;; ++tick) {
		if (Sine(amplitude, tick) < -0.5f) {
			return tick;
		}
	}
}


// The gain of the tuner at the sine: Ku = 4 d / (pi a) with d = 1 and a = 2.
void CheckGainAndPeriod() {
	Tuner tuner;
	int doneTick = -1;
	for (int tick = 0; tick < 2000; ++tick) {
		Tuning::RelayOutput<float> out = tuner.Step(Sine(sineAmplitude, tick));
		if (out.state == Tuning::RelayState::done) {
			doneTick = tick;
			break;
		}
	}

	VHAL_CHECK(doneTick >= 0);
	Tuning::Ultimate<float> result = tuner.Result();
	VHAL_CHECK_NEAR(result.gain, 4.0 * 1.0 / (std::numbers::pi * sineAmplitude), 1e-6);
	VHAL_CHECK_NEAR(result.period, static_cast<double>(samplePeriod) / 1000.0, 1e-8);
	VHAL_CHECK_NEAR(result.quality, 0.0, 1e-6);
}


// Settle 1, cycles 3: the run is done at the fifth rising switch of the relay (the first cycle is dropped, the next three are
// averaged, and a cycle ends at the rising switch after it). The state is running on the tick before.
void CheckDoneAtFifthRise() {
	Tuner tuner;
	const int rise1 = FirstRise(sineAmplitude);
	const int doneTick = rise1 + 4 * samplePeriod;

	for (int tick = 0; tick < doneTick; ++tick) {
		tuner.Step(Sine(sineAmplitude, tick));
		VHAL_CHECK(tuner.State() == Tuning::RelayState::running);
	}

	tuner.Step(Sine(sineAmplitude, doneTick));
	VHAL_CHECK(tuner.State() == Tuning::RelayState::done);
}


// The output is b + d while the relay is high and b - d while it is low, and it holds between the switches.
void CheckOutputLevels() {
	BiasTuner tuner;
	const int fall = FirstFall(sineAmplitude);

	Tuning::RelayOutput<float> first = tuner.Step(Sine(sineAmplitude, 0));
	VHAL_CHECK_NEAR(first.command, 1.25, 1e-6);

	for (int tick = 1; tick < fall; ++tick) {
		Tuning::RelayOutput<float> out = tuner.Step(Sine(sineAmplitude, tick));
		VHAL_CHECK_NEAR(out.command, 1.25, 1e-6);
	}

	Tuning::RelayOutput<float> low = tuner.Step(Sine(sineAmplitude, fall));
	VHAL_CHECK_NEAR(low.command, -0.75, 1e-6);
}


// A sine of amplitude 0.2 never crosses the hysteresis, so the relay never switches and the run ends by the timeout at the fiftieth
// step, and not before.
void CheckTimeout() {
	ShortTuner tuner;
	for (int tick = 0; tick < 49; ++tick) {
		tuner.Step(Sine(0.2, tick));
		VHAL_CHECK(tuner.State() == Tuning::RelayState::running);
	}

	tuner.Step(Sine(0.2, 49));
	VHAL_CHECK(tuner.State() == Tuning::RelayState::timeout);
}


// Abort ends the run at once: the output is the bias, and the state stays aborted.
void CheckAbort() {
	Tuner tuner;
	tuner.Step(Sine(sineAmplitude, 0));
	tuner.Abort();
	VHAL_CHECK(tuner.State() == Tuning::RelayState::aborted);

	Tuning::RelayOutput<float> out = tuner.Step(Sine(sineAmplitude, 1));
	VHAL_CHECK(out.state == Tuning::RelayState::aborted);
	VHAL_CHECK_NEAR(out.command, 0.0, 1e-6);
}


// A NaN measurement ends the run as aborted, and the output goes to the bias.
void CheckNanAborts() {
	Tuner tuner;
	Tuning::RelayOutput<float> out = tuner.Step(std::numeric_limits<float>::quiet_NaN());
	VHAL_CHECK(tuner.State() == Tuning::RelayState::aborted);
	VHAL_CHECK_NEAR(out.command, 0.0, 1e-6);
}


// An infinite measurement, positive or negative, mid-run ends the run as aborted, like a NaN: the cycle would otherwise take the
// infinity as its extreme, and the result would be a zero gain and a NaN quality.
void CheckInfinityAborts() {
	const float infinity = std::numeric_limits<float>::infinity();
	const float values[2] = {infinity, -infinity};
	for (float value : values) {
		Tuner tuner;
		for (int tick = 0; tick < 150; ++tick) {
			tuner.Step(Sine(sineAmplitude, tick));
		}
		Tuning::RelayOutput<float> out = tuner.Step(value);
		VHAL_CHECK(tuner.State() == Tuning::RelayState::aborted);
		VHAL_CHECK(out.state == Tuning::RelayState::aborted);
		VHAL_CHECK_NEAR(out.command, 0.0, 1e-6);
	}
}


}


int main() {
	CheckGainAndPeriod();
	CheckDoneAtFifthRise();
	CheckOutputLevels();
	CheckTimeout();
	CheckAbort();
	CheckNanAborts();
	CheckInfinityAborts();
	return VhalCheck::Finish("TestRelayTuner");
}
