#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <cmath>
#include <cstdint>
#include <type_traits>


// Host checks of the resolver angle source (ResolverAngle) on its count: the mechanical angle is the count modulo the steps per turn,
// over the steps, and the electrical angle is that times 4 pole pairs, wrapped.
//
// Reference: the count modulo the steps is taken in 64-bit integers (non-negative), and the angle is that over the steps, in double.
// Bounds, counted, for the arithmetic of the module alone (the reference is exact):
//   float: the quotient rounds once to 24 bits, half an ulp of a value below 1 (2^-25 = 3.0e-8 turn); the electrical product by 4 is
//     exact, and the wrap is exact, so the error is at most 4 x 3.0e-8 = 1.2e-7 turn; bound 2e-7.
//   IQ<24, 64>: the quotient rounds to the nearest raw value, half an LSB (3.0e-8 turn); the product by 4 is exact; bound 2e-7.
//   double: half an ulp of a value below 1 is 2^-54 (5.6e-17), so the bound is 1e-15.
// The resolution is 1 / steps of a turn: a count of 1 is 4 / steps of electrical turn, which is 0.004 at 1000 steps.
//
// The zero field is present only in a loop with Zero (or Alignment), as for AbsoluteSensor: checked on the data type.


namespace {

constexpr int polePairs = 4;


// The electrical angle in turns of a count, by 64-bit integers and double: the count modulo the steps over the steps, times the pole pairs.
double ReferenceTheta(std::int64_t count, std::int64_t steps) {
	std::int64_t wrapped = count % steps;
	if (wrapped < 0) {
		wrapped += steps;
	}
	double mechanical = static_cast<double>(wrapped) / static_cast<double>(steps);
	double electrical = mechanical * polePairs;
	return electrical - std::floor(electrical);
}


template<typename T, std::uint32_t Steps>
using Resolver = FOC::Loop<+[] {
	return FOC::LoopBuilder<T>().ResolverAngle(polePairs, Steps).VoltageMode().SinePwm();
}>;


template<typename T, std::uint32_t Steps>
void CountChecks(const char* name, double bound) {
	using LoopType = Resolver<T, Steps>;
	LoopType loop;
	const std::int64_t steps = Steps;
	const std::int64_t counts[] = {
		0,
		1,
		steps,
		steps + 1,
		steps - 1,
		2 * steps,
		3 * steps + 250,
		-1,
		-steps,
		-(2 * steps) - 3,
		2147483647,
		-2147483647 - 1
	};

	for (std::int64_t count : counts) {
		loop.SetRaw(static_cast<std::int32_t>(count)).Resolve();
		FOC::LoopState<T>& state = FOC::LoopAccess::State(loop);
		double theta = FOCCheck::ToDouble(state.theta);
		double reference = ReferenceTheta(count, steps);
		char label[160];
		std::snprintf(label, sizeof label, "ResolverAngle count %lld at %u steps, electrical angle %s",
			static_cast<long long>(count), static_cast<unsigned int>(Steps), name);
		FOCCheck::Report(label, FOCCheck::CircularError(theta, reference), bound, __LINE__);
	}

	// The count of one step moves the electrical angle by pole pairs / steps of a turn.
	loop.SetRaw(1).Resolve();
	double oneStep = FOCCheck::ToDouble(FOC::LoopAccess::State(loop).theta);
	char label[160];
	std::snprintf(label, sizeof label, "ResolverAngle one step is 4 / steps of a turn at %u steps %s", static_cast<unsigned int>(Steps), name);
	FOCCheck::Report(label, std::fabs(oneStep - 4.0 / static_cast<double>(steps)), bound, __LINE__);
}


// The data has a zero field exactly when the loop has Zero: the field is a base of the data only then.
template<typename T>
void ZeroFieldChecks() {
	using Plain = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().ResolverAngle(polePairs, 1000).VoltageMode().SinePwm();
	}>;
	using Zeroed = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().ResolverAngle(polePairs, 1000).Zero(0.25f).VoltageMode().SinePwm();
	}>;
	using PlainData = FOC::Tag::ResolverAngle::Data<T, typename Plain::Config>;
	using ZeroedData = FOC::Tag::ResolverAngle::Data<T, typename Zeroed::Config>;

	FOCCheck::Expect(!std::is_base_of_v<FOC::ZeroField<T, true>, PlainData>,
		"ResolverAngle without Zero has no zero field", __LINE__);
	FOCCheck::Expect(std::is_base_of_v<FOC::ZeroField<T, true>, ZeroedData>,
		"ResolverAngle with Zero has the zero field", __LINE__);

	Zeroed loop;
	loop.SetRaw(1000 / 8).Resolve();
	double theta = FOCCheck::ToDouble(FOC::LoopAccess::State(loop).theta);
	double reference = ReferenceTheta(1000 / 8, 1000) - 0.25 * polePairs;
	reference -= std::floor(reference);
	FOCCheck::Report("ResolverAngle with Zero 0.25 turn, count 125 at 1000 steps, electrical angle", FOCCheck::CircularError(theta, reference),
		2e-7, __LINE__);
}

}


int main() {
	CountChecks<float, 1000>("float", 2e-7);
	CountChecks<float, 4096>("float", 2e-7);
	CountChecks<IQ<24, 64>, 1000>("IQ24 table 64", 2e-7);
	CountChecks<IQ<24, 64>, 4096>("IQ24 table 64", 2e-7);
	CountChecks<double, 1000>("double", 1e-15);
	CountChecks<double, 4096>("double", 1e-15);

	ZeroFieldChecks<float>();

	return FOCCheck::Finish();
}
