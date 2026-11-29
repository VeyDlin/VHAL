#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <cstdint>
#include <limits>


// Host checks of the limits of the open loop (OpenLoop) at a sample rate of 20 kHz.
//
// (a) The angle of the largest phase. A float rounds the phase 0xFFFFFFFF to 2^32 (its mantissa has 24 bits), which is the turn 1.0;
//     the module gives the angle 0 there, the same angle. A double holds it exactly: 1 - 2^-32 turn.
// (b) The increment at the half-sample-rate limit, in double. f = fs (0.5 - 2^-35) is exact in double, and its increment is
//     2^32 (0.5 - 2^-35) = 2^31 - 0.125 units: the rounding gives 2^31, which is the half turn of both signs (uint32 0x80000000).
//     The rounding of this value was an int32 conversion of 2^31 + 0.375, which overflows; the rounding is now int64.
// (c) A frequency of exactly 0.5 turn per tick (f = fs / 2) is refused with outOfRange, for both signs, and keeps the increment.
// (d) A float just below the limit: fs/2 (1 - 2^-24) = 10000 - 6e-4 rounds to the float 10000 - 2^-10 (the nearer float), so the
//     exact increment is (10000 - 2^-10) / 20000 x 2^32 = 2^31 - 209.7 units. The float division in SetupReal rounds to 24 bits, a
//     half ulp of 0.5 turn per tick (2^-25), that is 2^32 x 2^-25 = 128 units; the bound is 256 units. Both signs.
// The increment of a frequency is read from the loop's run-time data, so the value checked is the one the ticks use.


namespace {

constexpr double sampleRate = 20000.0;


template<typename T>
using Open = FOC::Loop<+[] {
	return FOC::LoopBuilder<T>().OpenLoop(20000).VoltageMode().SinePwm();
}>;


template<typename T>
std::uint32_t Increment(Open<T>& loop) {
	FOC::Tag::OpenLoop::Data<T, typename Open<T>::Config>& data = FOC::LoopAccess::template DataOf<FOC::Tag::OpenLoop>(loop);
	return data.increment;
}


// The angle of the largest phase: a float turns it to 0, a double keeps 1 - 2^-32.
void LargestPhaseChecks() {
	float floatTurn = FOC::Tag::OpenLoop::Turns<float>(0xFFFFFFFFu);
	FOCCheck::Expect(floatTurn < 1.0f, "OpenLoop angle of the largest phase is below 1 (float)", __LINE__);
	FOCCheck::Report("OpenLoop angle of the largest phase is turn 0 (float)", std::fabs(static_cast<double>(floatTurn)), 0.0, __LINE__);

	double doubleTurn = FOC::Tag::OpenLoop::Turns<double>(0xFFFFFFFFu);
	FOCCheck::Report("OpenLoop angle of the largest phase is 1 - 2^-32 (double)",
		std::fabs(doubleTurn - (1.0 - 1.0 / 4294967296.0)), 0.0, __LINE__);
}


// The double frequencies at the limit, both signs, and the refusal of the limit itself.
void DoubleLimitChecks() {
	Open<double> loop;
	const double justBelow = sampleRate * (0.5 - 1.0 / 34359738368.0); // fs (0.5 - 2^-35)

	FOCCheck::Expect(loop.SetFrequency(justBelow) == ResultStatus::ok, "OpenLoop accepts a frequency just below half the rate (double)",
		__LINE__);
	FOCCheck::Expect(Increment<double>(loop) == 0x80000000u, "OpenLoop increment just below half the rate is the half turn (double)",
		__LINE__);

	FOCCheck::Expect(loop.SetFrequency(-justBelow) == ResultStatus::ok, "OpenLoop accepts a frequency just above minus half the rate (double)",
		__LINE__);
	FOCCheck::Expect(Increment<double>(loop) == 0x80000000u, "OpenLoop increment just above minus half the rate is the half turn (double)",
		__LINE__);

	FOCCheck::Expect(loop.SetFrequency(sampleRate / 2.0) == ResultStatus::outOfRange,
		"OpenLoop refuses exactly half the rate with outOfRange (double)", __LINE__);
	FOCCheck::Expect(loop.SetFrequency(-sampleRate / 2.0) == ResultStatus::outOfRange,
		"OpenLoop refuses exactly minus half the rate with outOfRange (double)", __LINE__);
	FOCCheck::Expect(Increment<double>(loop) == 0x80000000u, "OpenLoop keeps the increment after the refusals (double)", __LINE__);
}


// A float just below the limit, both signs: within 256 units of the exact increment.
void FloatBelowLimitChecks() {
	Open<float> loop;
	const float below = static_cast<float>(sampleRate / 2.0 * (1.0 - 1.0 / 16777216.0));
	const double exact = static_cast<double>(below) / sampleRate * 4294967296.0;

	FOCCheck::Expect(loop.SetFrequency(below) == ResultStatus::ok, "OpenLoop accepts a float frequency just below half the rate", __LINE__);
	double positive = static_cast<double>(static_cast<std::int64_t>(Increment<float>(loop)));
	FOCCheck::Report("OpenLoop increment just below half the rate, 256 units (float)", std::fabs(positive - exact), 256.0, __LINE__);

	FOCCheck::Expect(loop.SetFrequency(-below) == ResultStatus::ok, "OpenLoop accepts a float frequency just above minus half the rate",
		__LINE__);
	double negative = static_cast<double>(static_cast<std::int32_t>(Increment<float>(loop)));
	FOCCheck::Report("OpenLoop increment just above minus half the rate, 256 units (float)", std::fabs(negative + exact), 256.0, __LINE__);

	FOCCheck::Expect(loop.SetFrequency(static_cast<float>(sampleRate / 2.0)) == ResultStatus::outOfRange,
		"OpenLoop refuses exactly half the rate with outOfRange (float)", __LINE__);
}

}


int main() {
	LargestPhaseChecks();
	DoubleLimitChecks();
	FloatBelowLimitChecks();
	return FOCCheck::Finish();
}
