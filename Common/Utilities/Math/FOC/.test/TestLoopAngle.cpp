#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <cmath>
#include <limits>
#include <type_traits>


// Host checks for the absolute angle source of the loop, with the smallest configuration (AbsoluteSensor, VoltageMode, SinePwm).
// The duties at three mechanical angles are closed forms, derived here from the definitions:
//   theta = wrap((mechanical - zero) * pole pairs), with 4 pole pairs and zero 0.1 turns;
//   the duties are a = 0.5 + alpha, b = 0.5 - alpha/2 + sqrt3/2 beta, c = 0.5 - alpha/2 - sqrt3/2 beta, with
//   alpha = -u sin(2 pi theta) and beta = u cos(2 pi theta) for the command u (VoltageMode with vd = 0).
// The three angles are zero (duties 0.5, 0.5 + sqrt3/2 u, 0.5 - sqrt3/2 u), 0.75 (wrapped from -0.25: duties 0.5 + u,
// 0.5 - u/2, 0.5 - u/2) and 0.5 (duties 0.5, 0.5 - sqrt3/2 u, 0.5 + sqrt3/2 u). The command is 0.25.
// Bounds: float 1e-6 and IQ<24> 5e-7, the bounds of the transform tests for the same arithmetic.


namespace {

constexpr double pi = 3.14159265358979323846;
constexpr double sqrt3Half = 0.86602540378443864676;
constexpr double command = 0.25;


template<typename T>
void AngleChecks(const char* name, double bound) {
	using Smallest = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(4).Zero(0.1f).VoltageMode().SinePwm();
	}>;

	double zeroQ = FOCCheck::Quantized<T>(0.1);
	double maxError = 0;

	// Theta 0: the mechanical angle is the zero offset itself.
	Smallest zeroLoop;
	zeroLoop.SetMechanicalAngle(FOCCheck::FromDouble<T>(zeroQ)).SetCommand(FOCCheck::FromDouble<T>(command)).Resolve();
	FOC::LoopOut<T> out = zeroLoop.Get();
	maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(out.duty[0]) - 0.5));
	maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(out.duty[1]) - (0.5 + sqrt3Half * command)));
	maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(out.duty[2]) - (0.5 - sqrt3Half * command)));

	// Theta 0.75: the mechanical angle is the zero minus 1/16 turn, which is -0.25 turn of electrical angle.
	Smallest wrapLoop;
	wrapLoop.SetMechanicalAngle(FOCCheck::FromDouble<T>(zeroQ - 0.0625)).SetCommand(FOCCheck::FromDouble<T>(command)).Resolve();
	out = wrapLoop.Get();
	maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(out.duty[0]) - (0.5 + command)));
	maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(out.duty[1]) - (0.5 - command / 2)));
	maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(out.duty[2]) - (0.5 - command / 2)));

	// Theta 0.5: the mechanical angle is the zero plus 1/8 turn.
	Smallest halfLoop;
	halfLoop.SetMechanicalAngle(FOCCheck::FromDouble<T>(zeroQ + 0.125)).SetCommand(FOCCheck::FromDouble<T>(command)).Resolve();
	out = halfLoop.Get();
	maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(out.duty[0]) - 0.5));
	maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(out.duty[1]) - (0.5 - sqrt3Half * command)));
	maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(out.duty[2]) - (0.5 + sqrt3Half * command)));

	char label[96];
	std::snprintf(label, sizeof label, "AbsoluteSensor closed-form duties at theta 0, 0.75, 0.5 %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);
}


// SetZeroOffset at run time: the zero given to the builder is 0.1 turn, the mechanical angle is 0.1 turn, so theta is 0. After
// SetZeroOffset(0) theta is 4 * 0.1 = 0.4 turn, and the duties are the closed form at 0.4 turn. A NaN is refused with
// invalidParameter and keeps the zero of the last accepted value, so the duties then stay at 0.4 turn.
template<typename T>
void ZeroSetterChecks(const char* name, double bound) {
	using Smallest = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(4).Zero(0.1f).VoltageMode().SinePwm();
	}>;

	double zeroQ = FOCCheck::Quantized<T>(0.1);
	Smallest loop;
	loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(zeroQ)).SetCommand(FOCCheck::FromDouble<T>(command)).Resolve();

	FOCCheck::Expect(loop.SetZeroOffset(FOCCheck::FromDouble<T>(0.0)) == ResultStatus::ok, "SetZeroOffset accepts a number", __LINE__);
	loop.Resolve();
	FOC::LoopOut<T> out = loop.Get();

	double theta = 4 * zeroQ;
	double alpha = -command * std::sin(2 * pi * theta);
	double beta = command * std::cos(2 * pi * theta);
	double reference[3] = {0.5 + alpha, 0.5 - alpha / 2 + sqrt3Half * beta, 0.5 - alpha / 2 - sqrt3Half * beta};
	double maxError = 0;
	for (int phase = 0; phase < 3; phase++) {
		maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(out.duty[phase]) - reference[phase]));
	}
	char label[96];
	std::snprintf(label, sizeof label, "SetZeroOffset moves theta to 0.4 turn %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);

	// A float has NaN and infinity; an IQ has no NaN, so the refusal is checked for float only.
	if constexpr (std::is_floating_point_v<T>) {
		FOC::LoopOut<T> before = loop.Get();
		FOCCheck::Expect(loop.SetZeroOffset(std::nan("")) == ResultStatus::invalidParameter,
			"SetZeroOffset refuses NaN with invalidParameter", __LINE__);
		FOCCheck::Expect(loop.SetZeroOffset(std::numeric_limits<T>::infinity()) == ResultStatus::invalidParameter,
			"SetZeroOffset refuses infinity with invalidParameter", __LINE__);
		loop.Resolve();
		bool kept = true;
		for (int phase = 0; phase < 3; phase++) {
			kept = kept && loop.Get().duty[phase] == before.duty[phase];
		}
		FOCCheck::Expect(kept, "SetZeroOffset keeps the previous zero after a refusal", __LINE__);
	}
}

}


int main() {
	AngleChecks<float>("float", 1e-6);
	AngleChecks<IQ<24, 64>>("IQ24 table 64", 5e-7);
	ZeroSetterChecks<float>("float", 1e-6);
	ZeroSetterChecks<IQ<24, 64>>("IQ24 table 64", 5e-7);
	return FOCCheck::Finish();
}
