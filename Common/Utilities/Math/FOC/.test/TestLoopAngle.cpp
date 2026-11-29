#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <cmath>
#include <limits>
#include <numbers>
#include <type_traits>


// Host checks for the angle sources of the loop: AbsoluteSensor (with the smallest configuration: AbsoluteSensor, VoltageMode,
// SinePwm) and ResolverAngle.
// The duties at three mechanical angles are closed forms, derived here from the definitions:
//   theta = wrap((mechanical - zero) * pole pairs), with 4 pole pairs and zero 0.1 turns;
//   the duties are a = 0.5 + alpha, b = 0.5 - alpha/2 + sqrt3/2 beta, c = 0.5 - alpha/2 - sqrt3/2 beta, with
//   alpha = -u sin(2 pi theta) and beta = u cos(2 pi theta) for the command u (VoltageMode with vd = 0).
// The three angles are zero (duties 0.5, 0.5 + sqrt3/2 u, 0.5 - sqrt3/2 u), 0.75 (wrapped from -0.25: duties 0.5 + u,
// 0.5 - u/2, 0.5 - u/2) and 0.5 (duties 0.5, 0.5 - sqrt3/2 u, 0.5 + sqrt3/2 u). The command is 0.25.
// Bounds, counted. Float: the angles 0, 0.5 and 0.75 turn are exact multiples of 2^-3, their radians are rounded once in float
// (2 pi times 0.75 is 4.7, half an ulp 2.4e-7), and the sine of that is multiplied by the command 0.25 (6e-8); the sums and products
// of the duty each round by half an ulp of a value below 1 (3e-8). Total about 1e-7, and the bound is 1e-7. IQ<24, 64>: the table is
// within one LSB (6e-8), and the four roundings of the duty arithmetic add up to two LSB; three LSB (1.8e-7) is the count, and the
// bound is 5e-7, under four times it.


namespace {

constexpr double pi = std::numbers::pi;
constexpr double sqrt3Half = std::numbers::sqrt3 / 2;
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


// Multi-turn mechanical angles, with 4 pole pairs and the zero 0.1 turn. The electrical angle is the fraction of 4 * (mechanical -
// zero), which the reference takes in double from the quantized inputs. Inputs of 1.3, 40.3 and -7.7 turns are checked, and an
// input of -1e-9 turn, whose float fraction rounds to 1, must give the duties of electrical angle 0.
// Bound, float: the subtraction of the zero from a value up to 40.3 rounds by at most half an ulp of 40 (2^-19 = 1.9e-6 turn);
// times 4 pole pairs that is 7.6e-6 turn of electrical angle. The duty moves by 2 pi times the command (0.25) times that angle,
// 1.2e-5, and the float sine and rounding add about 1e-7. The bound is 2e-5. IQ<24, 64>: the subtraction and the product are
// exact in the raw value, so the error is the table (1 LSB) and the four roundings of the duty arithmetic, about 3 LSB of Q24
// (1.8e-7); the bound is 5e-7.
template<typename T>
void MultiTurnChecks(const char* name, double bound) {
	using Smallest = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(4).Zero(0.1f).VoltageMode().SinePwm();
	}>;

	using NoZero = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(4).VoltageMode().SinePwm();
	}>;

	double zeroQ = FOCCheck::Quantized<T>(0.1);
	double maxError = 0;

	double inputs[3] = {1.3, 40.3, -7.7};
	for (int k = 0; k < 3; k++) {
		double mechanicalQ = FOCCheck::Quantized<T>(inputs[k]);
		double scaled = 4 * (mechanicalQ - zeroQ);
		double theta = scaled - std::floor(scaled);
		double alpha = -command * std::sin(2 * pi * theta);
		double beta = command * std::cos(2 * pi * theta);
		double reference[3] = {0.5 + alpha, 0.5 - alpha / 2 + sqrt3Half * beta, 0.5 - alpha / 2 - sqrt3Half * beta};

		Smallest loop;
		loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(mechanicalQ)).SetCommand(FOCCheck::FromDouble<T>(command)).Resolve();
		FOC::LoopOut<T> out = loop.Get();
		for (int phase = 0; phase < 3; phase++) {
			maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(out.duty[phase]) - reference[phase]));
		}
	}

	// -1e-9 turn without a zero: the fraction of -4e-9 rounds to 1 in float and must come out as 0, the duties of angle 0.
	NoZero wrapLoop;
	wrapLoop.SetMechanicalAngle(FOCCheck::FromDouble<T>(-1e-9)).SetCommand(FOCCheck::FromDouble<T>(command)).Resolve();
	FOC::LoopOut<T> wrapOut = wrapLoop.Get();
	double angleZero[3] = {0.5, 0.5 + sqrt3Half * command, 0.5 - sqrt3Half * command};
	for (int phase = 0; phase < 3; phase++) {
		maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(wrapOut.duty[phase]) - angleZero[phase]));
	}

	char label[96];
	std::snprintf(label, sizeof label, "AbsoluteSensor multi-turn angles and the float wrap %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);
}


// Bounds: the same count as the closed forms above, at 0.4 turn (2 pi 0.4 rounds by 2.4e-7 rad in float, times the command 0.25, and
// the duty roundings): float 1e-7, IQ24 5e-7.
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


// The duty error of a loop output against the closed form at electrical angle theta (turns), with the command.
template<typename T>
double DutyError(const FOC::LoopOut<T>& out, double theta) {
	double alpha = -command * std::sin(2 * pi * theta);
	double beta = command * std::cos(2 * pi * theta);
	double reference[3] = {0.5 + alpha, 0.5 - alpha / 2 + sqrt3Half * beta, 0.5 - alpha / 2 - sqrt3Half * beta};
	double error = 0;
	for (int phase = 0; phase < 3; phase++) {
		error = std::fmax(error, std::fabs(FOCCheck::ToDouble(out.duty[phase]) - reference[phase]));
	}
	return error;
}


// ResolverAngle with 4096 steps per turn and 4 pole pairs. The resolver scale 2^30 / 4096 is exact, so the mechanical angle of a count
// c is (c mod 4096) / 4096 turn with no error, and the electrical angle is frac(4 * mechanical), exact in double. The counts are the
// zero turn, a quarter, a half and a full turn, counts above 32767 (32768, 37888, 43008 and 65537, which a 16-bit count would wrap),
// and negative counts (-1, -512, -1024).
// Bounds, counted before the run. The angle is exact in both types (a multiple of 2^-12 turn), so the error is the duties only.
// Float: the argument 2 pi theta rounds by half an ulp of at most 8 (2.4e-7 rad), times the command 0.25 (6e-8); the libm sine
// adds about 6e-8 times 0.25, and the three duty roundings (half an ulp of a duty below 1, 3e-8 each). Total about 1.6e-7; the
// bound is 2e-7. IQ<24, 64>: the table is within 1 LSB (6e-8) and the duty arithmetic within 3 LSB (1.8e-7); the bound is 5e-7.
// The zero offset: a raw count of 1536 is 0.375 turn. With the builder zero 0.25 the angle is 4 * 0.125 = 0.5 turn; SetZeroOffset(0.125)
// then gives 4 * 0.25 = 1 turn, which is electrical zero. A NaN is refused with invalidParameter and keeps the zero 0.125.
template<typename T>
void ResolverChecks(const char* name, double bound) {
	using Resolved = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().ResolverAngle(4, 4096).VoltageMode().SinePwm();
	}>;

	int32 counts[] = {0, 512, 1024, 2048, 4096, 5000, 32767, 32768, 37888, 43008, 65537, -1, -512, -1024};
	double maxError = 0;
	for (int32 count : counts) {
		double mechanical = static_cast<double>(((count % 4096) + 4096) % 4096) / 4096.0;
		double theta = 4 * mechanical - std::floor(4 * mechanical);

		Resolved loop;
		loop.SetRaw(count).SetCommand(FOCCheck::FromDouble<T>(command)).Resolve();
		maxError = std::fmax(maxError, DutyError<T>(loop.Get(), theta));
	}

	char label[96];
	std::snprintf(label, sizeof label, "ResolverAngle raw counts, quarter to full turns and wraps %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);

	using Zeroed = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().ResolverAngle(4, 4096).Zero(0.25f).VoltageMode().SinePwm();
	}>;

	Zeroed zeroed;
	zeroed.SetRaw(1536).SetCommand(FOCCheck::FromDouble<T>(command)).Resolve();
	FOC::LoopOut<T> before = zeroed.Get();
	std::snprintf(label, sizeof label, "ResolverAngle with the builder zero 0.25 turn moves theta to 0.5 turn %s", name);
	FOCCheck::Report(label, DutyError<T>(before, 0.5), bound, __LINE__);

	FOCCheck::Expect(zeroed.SetZeroOffset(FOCCheck::FromDouble<T>(0.125)) == ResultStatus::ok, "ResolverAngle SetZeroOffset accepts a number",
		__LINE__);
	zeroed.Resolve();
	std::snprintf(label, sizeof label, "ResolverAngle SetZeroOffset 0.125 turn moves theta to 0 %s", name);
	FOCCheck::Report(label, DutyError<T>(zeroed.Get(), 0.0), bound, __LINE__);
	before = zeroed.Get();

	// A float has NaN and infinity; an IQ has no NaN, so the refusal is checked for float only.
	if constexpr (std::is_floating_point_v<T>) {
		FOCCheck::Expect(zeroed.SetZeroOffset(std::nan("")) == ResultStatus::invalidParameter,
			"ResolverAngle SetZeroOffset refuses NaN with invalidParameter", __LINE__);
		zeroed.Resolve();
		bool kept = true;
		for (int phase = 0; phase < 3; phase++) {
			kept = kept && zeroed.Get().duty[phase] == before.duty[phase];
		}
		FOCCheck::Expect(kept, "ResolverAngle SetZeroOffset keeps the previous zero after a refusal", __LINE__);
	}
}


// OpenLoop at 20 kHz, with the phase accumulator: the increment is round(f / fs * 2^32) units of 2^-32 turn, formed in SetupReal, and
// the phase is its sum modulo 2^32. The reference is frac(N f / fs), exact in double. An angle error e gives a duty error of at most
// 2 pi u e = 1.571 e (u = 0.25); the duty roundings are about 1e-7 for float and 2.4e-7 for IQ.
// Errors, derived before the run. (1) The increment: the rounding to an integer is at most 0.5 unit, and the test value (2.15e7 units,
// above 2^24) is an integer-valued float that rounds to itself, so the rounding adds nothing here; the division in float (relative
// error 2^-24) adds at most 1.28 units for an increment of 2.15e7 units. So the increment is within 1.78 units of f / fs * 2^32, that
// is 4.1e-10 turn per tick, and 4.1e-7 turn over 1000 ticks (no drift: the phase adds are exact). (2) The conversion: float rounds the
// phase to 24 bits, at most 2^-25 = 3.0e-8 turn; IQ<24> keeps the top 24 bits, an error in [0, 2^-24) = [0, 6.0e-8) turn.
// Positive, f = 100.3 Hz, 1000 ticks. Float: angle 4.1e-7 + 3.0e-8 = 4.4e-7, duty 1.571 x 4.4e-7 + 1e-7 = 8.0e-7; bound 1e-6.
// IQ: angle 4.1e-7 + 6.0e-8 = 4.7e-7, duty 1.571 x 4.7e-7 + 2.4e-7 = 9.8e-7; bound 1.5e-6.
// Negative, f = -100.3 Hz: the increment has the same magnitude, and the 32-bit two's complement is exact, so the same bounds.
template<typename T>
void OpenLoopRun(const char* name, double hertz, int ticks, double bound) {
	using Open = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().OpenLoop(20000).VoltageMode().SinePwm();
	}>;

	Open loop;
	FOCCheck::Expect(loop.SetFrequency(FOCCheck::FromDouble<T>(hertz)) == ResultStatus::ok, "OpenLoop SetFrequency accepts a number", __LINE__);
	loop.SetCommand(FOCCheck::FromDouble<T>(command));
	for (int tick = 0; tick < ticks; tick++) {
		loop.Resolve();
	}

	// The loop reads the frequency in the number type (100.3 is 100.300003 in float), so the reference takes that value. Test-side
	// correction: the first version used 100.3 exactly; the difference is 3e-6 Hz, 1.5e-7 turn over 1000 ticks, inside the bound but
	// outside the derivation above, so the reference now uses the quantized frequency and the derivation holds as written.
	double scaled = ticks * FOCCheck::Quantized<T>(hertz) / 20000.0;
	double theta = scaled - std::floor(scaled);
	char label[96];
	std::snprintf(label, sizeof label, "OpenLoop angle after %d ticks at %g Hz %s", ticks, hertz, name);
	FOCCheck::Report(label, DutyError<T>(loop.Get(), theta), bound, __LINE__);
}


// A frequency change takes effect on the next tick: 100.3 Hz for ten ticks, then 37.5 Hz on the eleventh. Derived bounds: the eleven
// increments are each within 1.78 units (4.6e-9 turn in all), the conversion is 3.0e-8 (float) or 6.0e-8 (IQ) turn, so the duty error is
// 1.571 x (3.0e-8 + 4.6e-9) + 9e-8 roundings = 1.5e-7 for float, bound 2e-7; for IQ 1.571 x (6.0e-8 + 4.6e-9) + 2.4e-7 = 3.4e-7, bound 5e-7.
// A change one tick late would move the duty by 5e-3 and fails either bound. A NaN refused with invalidParameter keeps 37.5 Hz, so the
// twelfth tick follows that frequency too (float only: an IQ has no NaN).
template<typename T>
void OpenLoopChangeChecks(const char* name, double bound) {
	using Open = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().OpenLoop(20000).VoltageMode().SinePwm();
	}>;

	double first = 100.3 / 20000.0;
	double second = 37.5 / 20000.0;
	Open loop;
	loop.SetFrequency(FOCCheck::FromDouble<T>(100.3));
	loop.SetCommand(FOCCheck::FromDouble<T>(command));
	for (int tick = 0; tick < 10; tick++) {
		loop.Resolve();
	}
	FOCCheck::Expect(loop.SetFrequency(FOCCheck::FromDouble<T>(37.5)) == ResultStatus::ok, "OpenLoop accepts a second frequency", __LINE__);
	loop.Resolve();
	double scaled = 10 * first + second;
	char label[96];
	std::snprintf(label, sizeof label, "OpenLoop frequency change at the eleventh tick %s", name);
	FOCCheck::Report(label, DutyError<T>(loop.Get(), scaled - std::floor(scaled)), bound, __LINE__);

	if constexpr (std::is_floating_point_v<T>) {
		FOCCheck::Expect(loop.SetFrequency(std::nan("")) == ResultStatus::invalidParameter,
			"OpenLoop SetFrequency refuses NaN with invalidParameter", __LINE__);
	}
	loop.Resolve();
	scaled = 10 * first + 2 * second;
	std::snprintf(label, sizeof label, "OpenLoop keeps the frequency after a refusal, twelfth tick %s", name);
	FOCCheck::Report(label, DutyError<T>(loop.Get(), scaled - std::floor(scaled)), bound, __LINE__);
}


// Float only: a frequency whose increment per tick is beyond the range of float is refused with outOfRange, and an infinity with
// invalidParameter; both keep the zero frequency, so the angle stays at zero and the duties are those of the zero angle (exact to the
// constant sqrt3, 1e-7).
void OpenLoopRangeChecks() {
	using Open = FOC::Loop<+[] {
		return FOC::LoopBuilder<float>().OpenLoop(1).VoltageMode().SinePwm();
	}>;

	Open loop;
	FOCCheck::Expect(loop.SetFrequency(std::numeric_limits<float>::max()) == ResultStatus::outOfRange,
		"OpenLoop refuses a frequency beyond the range of float with outOfRange", __LINE__);
	FOCCheck::Expect(loop.SetFrequency(std::numeric_limits<float>::infinity()) == ResultStatus::invalidParameter,
		"OpenLoop refuses an infinite frequency with invalidParameter", __LINE__);
	loop.SetCommand(FOCCheck::FromDouble<float>(command)).Resolve();
	FOCCheck::Report("OpenLoop keeps the zero frequency after the refusals (float)", DutyError<float>(loop.Get(), 0.0), 1e-7, __LINE__);
}


// The duties of the held vector: the voltage vector at electrical angle zero with the amplitude of the command, which the sine PWM
// gives as 0.5 + u, 0.5 - u / 2, 0.5 - u / 2.
template<typename T>
double HeldError(const FOC::LoopOut<T>& out) {
	double reference[3] = {0.5 + command, 0.5 - command / 2, 0.5 - command / 2};
	double error = 0;
	for (int phase = 0; phase < 3; phase++) {
		error = std::fmax(error, std::fabs(FOCCheck::ToDouble(out.duty[phase]) - reference[phase]));
	}
	return error;
}


// Alignment with three ticks on AbsoluteSensor(4). The held mechanical angle is 0.3 turn (quantized); the shaft moves on the first two
// ticks, and the third tick reads 0.3 turn, which becomes the zero. The angles after the procedure are computed from the quantized
// inputs, so the reference is exact in double.
// Bounds, derived before the run. The held vector is at the electrical angle 0.75 turn, where the sine has its extremum, so the float
// argument rounding (2.4e-7 rad) moves the sine by nothing to first order and the cosine by 2.4e-7: beta moves by 0.25 x 2.4e-7 and the
// duties b and c by sqrt3/2 of that (5e-8), and the duty roundings add 3e-8 each: float bound 1e-7. IQ: the table is within 1 LSB and the
// duty arithmetic within 3 LSB, the bound 5e-7 as in AngleChecks. The closed forms at 0 and 0.25 turn have the bounds of AngleChecks.
// StartAlignment: the shaft is at 0.3625 turn (held + 1/16) on its three ticks, so that becomes the zero; 0.3 turn is then
// electrical angle 4 * (0.3 - 0.3625) = -0.25 turn, which the duties give as 0.75 turn.
template<typename T>
void AlignmentChecks(const char* name, double bound) {
	using Aligned = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(4).Alignment(3).VoltageMode().SinePwm();
	}>;

	double held = FOCCheck::Quantized<T>(0.3);
	double shifted = FOCCheck::Quantized<T>(held + 0.0625);
	double maxError = 0;

	Aligned loop;
	FOCCheck::Expect(!loop.IsAligned(), "Alignment is not done before its first tick", __LINE__);
	loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(FOCCheck::Quantized<T>(held + 0.1))).SetCommand(FOCCheck::FromDouble<T>(command)).Resolve();
	maxError = std::fmax(maxError, HeldError(loop.Get()));
	FOCCheck::Expect(!loop.IsAligned(), "Alignment is not done after one of its three ticks", __LINE__);
	loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(FOCCheck::Quantized<T>(held + 0.2))).Resolve();
	maxError = std::fmax(maxError, HeldError(loop.Get()));
	FOCCheck::Expect(!loop.IsAligned(), "Alignment is not done after two of its three ticks", __LINE__);
	loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(held)).Resolve();
	maxError = std::fmax(maxError, HeldError(loop.Get()));
	FOCCheck::Expect(loop.IsAligned(), "Alignment is done after its three ticks", __LINE__);
	char label[96];
	std::snprintf(label, sizeof label, "Alignment holds the vector at electrical angle zero for three ticks %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);

	// The zero is the held angle: at 0.3 turn the electrical angle is zero, at 0.3625 turn it is 0.25 turn.
	double after = 0;
	loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(held)).Resolve();
	after = std::fmax(after, DutyError<T>(loop.Get(), 0.0));
	loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(shifted)).Resolve();
	after = std::fmax(after, DutyError<T>(loop.Get(), 4 * (shifted - held)));
	std::snprintf(label, sizeof label, "Alignment sets the zero: the loop runs at 0 and 0.25 turn after it %s", name);
	FOCCheck::Report(label, after, bound, __LINE__);

	// StartAlignment runs the procedure again: the shaft at 0.3625 turn on its three ticks becomes the zero, and the shaft at 0.3 turn
	// then reads 4 * (0.3 - 0.3625) = -0.25, which is 0.75 turn.
	loop.StartAlignment();
	FOCCheck::Expect(!loop.IsAligned(), "StartAlignment makes the procedure not done", __LINE__);
	double again = 0;
	for (int tick = 0; tick < 3; tick++) {
		loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(shifted)).Resolve();
		again = std::fmax(again, HeldError(loop.Get()));
	}
	FOCCheck::Expect(loop.IsAligned(), "StartAlignment is done after its three ticks", __LINE__);
	loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(shifted)).Resolve();
	again = std::fmax(again, DutyError<T>(loop.Get(), 0.0));
	loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(held)).Resolve();
	again = std::fmax(again, DutyError<T>(loop.Get(), 4 * (held - shifted)));
	std::snprintf(label, sizeof label, "StartAlignment holds again and sets the zero to the new angle %s", name);
	FOCCheck::Report(label, again, bound, __LINE__);
}


// Alignment on ResolverAngle(4, 4096) with two ticks: the count 1000 is read on the first tick, and the count 1536 (0.375 turn) on the
// second, which sets the zero to 0.375 turn. Both ticks hold the vector at electrical angle zero (HeldError); after the procedure the
// count 1536 is electrical angle zero (DutyError at 0). The counts are exact in both types, so the bounds are those of the checks above.
template<typename T>
void AlignmentResolverChecks(const char* name, double bound) {
	using Aligned = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().ResolverAngle(4, 4096).Alignment(2).VoltageMode().SinePwm();
	}>;

	Aligned loop;
	double maxError = 0;
	loop.SetRaw(1000).SetCommand(FOCCheck::FromDouble<T>(command)).Resolve();
	maxError = std::fmax(maxError, HeldError(loop.Get()));
	FOCCheck::Expect(!loop.IsAligned(), "ResolverAngle Alignment is not done after one of its two ticks", __LINE__);
	loop.SetRaw(1536).Resolve();
	maxError = std::fmax(maxError, HeldError(loop.Get()));
	FOCCheck::Expect(loop.IsAligned(), "ResolverAngle Alignment is done after its two ticks", __LINE__);
	char label[96];
	std::snprintf(label, sizeof label, "ResolverAngle Alignment holds the vector and sets the zero to 0.375 turn %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);

	loop.SetRaw(1536).Resolve();
	std::snprintf(label, sizeof label, "ResolverAngle Alignment: the count of the zero is electrical angle zero %s", name);
	FOCCheck::Report(label, DutyError<T>(loop.Get(), 0.0), bound, __LINE__);
}

}


int main() {
	AngleChecks<float>("float", 1e-7);
	AngleChecks<IQ<24, 64>>("IQ24 table 64", 5e-7);
	MultiTurnChecks<float>("float", 2e-5);
	MultiTurnChecks<IQ<24, 64>>("IQ24 table 64", 5e-7);
	ZeroSetterChecks<float>("float", 1e-7);
	ZeroSetterChecks<IQ<24, 64>>("IQ24 table 64", 5e-7);
	ResolverChecks<float>("float", 2e-7);
	ResolverChecks<IQ<24, 64>>("IQ24 table 64", 5e-7);
	OpenLoopRun<float>("float", 100.3, 1000, 1e-6);
	OpenLoopRun<IQ<24, 64>>("IQ24 table 64", 100.3, 1000, 1.5e-6);
	OpenLoopRun<float>("float", -100.3, 1000, 1e-6);
	OpenLoopRun<IQ<24, 64>>("IQ24 table 64", -100.3, 1000, 1.5e-6);
	OpenLoopChangeChecks<float>("float", 2e-7);
	OpenLoopChangeChecks<IQ<24, 64>>("IQ24 table 64", 5e-7);
	OpenLoopRangeChecks();
	AlignmentChecks<float>("float", 1e-7);
	AlignmentChecks<IQ<24, 64>>("IQ24 table 64", 5e-7);
	AlignmentResolverChecks<float>("float", 1e-7);
	AlignmentResolverChecks<IQ<24, 64>>("IQ24 table 64", 5e-7);
	return FOCCheck::Finish();
}
