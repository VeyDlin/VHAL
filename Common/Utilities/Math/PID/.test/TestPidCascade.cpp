#include <Utilities/Math/PID/Cascade.h>
#include <VhalCheck.h>
#include <type_traits>
#include <utility>


// Host tests of the cascade: the levels are numbered from the outside, the outer level runs once every Ratio calls and the inner one at
// every call, and a variable-rate tick sets the rate of each level. The reference values are analytic: a proportional outer level
// passes its output to the inner reference, and an integral level adds Ki e Ts per run.


namespace {


using Position = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(100);
}>;

using Inner = PID::Controller<+[] {
	return PID::Builder<float>().Integral(1.0f).FixedRate(1000);
}>;

using Drive = PID::Cascade<Position, Inner, 10>;


using VariablePosition = PID::Controller<+[] {
	return PID::Builder<float>().Integral(1.0f).VariableRate();
}>;

using VariableInner = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).VariableRate();
}>;

using VariableDrive = PID::Cascade<VariablePosition, VariableInner, 10>;


using Speed = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(1000);
}>;

using Current = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(4000);
}>;

using Outer3 = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(400);
}>;

using Drive3 = PID::Cascade<Outer3, PID::Cascade<Speed, Current, 4>, 10>;


void CheckLevelsAreNumberedFromOutside() {
	static_assert(std::is_same_v<decltype(std::declval<Drive&>().Level<0>()), Position&>);
	static_assert(std::is_same_v<decltype(std::declval<Drive&>().Level<1>()), Inner&>);
	static_assert(std::is_same_v<decltype(std::declval<Drive3&>().Level<0>()), Outer3&>);
	static_assert(std::is_same_v<decltype(std::declval<Drive3&>().Level<1>()), Speed&>);
	static_assert(std::is_same_v<decltype(std::declval<Drive3&>().Level<2>()), Current&>);
}


// The outer level runs at calls 0, 10, 20 and so on. Its output at call 0 is 1 - 0 = 1, and the inner reference becomes 1, so the inner
// integrator gains 0.001 per call. The outer feedback changes at call 1; the outer output holds until call 10, where it becomes
// 1 - 0.5 = 0.5 and the inner reference follows.
void CheckOuterRunsEveryRatioCalls() {
	Drive drive;
	drive.Level<0>().SetFeedback(0.0f);
	drive.SetReference(1.0f).Resolve();
	VHAL_CHECK_NEAR(drive.Level<0>().Get(), 1.0, 1e-6);
	VHAL_CHECK_NEAR(drive.Get(), 0.001, 1e-6);

	drive.Level<0>().SetFeedback(0.5f);
	for (int call = 1; call < 10; ++call) {
		drive.Resolve();
	}
	VHAL_CHECK_NEAR(drive.Level<0>().Get(), 1.0, 1e-6);
	VHAL_CHECK_NEAR(drive.Get(), 0.01, 1e-5);

	drive.Resolve();
	VHAL_CHECK_NEAR(drive.Level<0>().Get(), 0.5, 1e-6);
	VHAL_CHECK_NEAR(drive.Get(), 0.0105, 1e-5);
}


// The levels of a variable-rate cascade: the tick of 1000 Hz gives the inner level 1000 Hz and the outer 100 Hz. The outer integral
// gains 0.01 per outer run, so after the runs at calls 0, 10 and 20 it holds 0.03.
void CheckVariableTickSetsEachLevel() {
	VariableDrive drive;
	drive.SetTickFrequency(1000);
	drive.Level<1>().SetFeedback(0.0f);
	drive.Level<0>().SetFeedback(0.0f);
	drive.SetReference(1.0f);
	for (int call = 0; call <= 20; ++call) {
		drive.Resolve();
	}
	VHAL_CHECK_NEAR(drive.Level<0>().Get(), 0.03, 1e-5);
}


// Three levels: all outputs are one at the first call, when every level runs (phase zero), and the inner reference chain is 1 -> 1 -> 1.
void CheckThreeLevelsFirstCall() {
	Drive3 drive;
	drive.Level<0>().SetFeedback(0.0f);
	drive.Level<1>().SetFeedback(0.0f);
	drive.Level<2>().SetFeedback(0.0f);
	drive.SetReference(1.0f).Resolve();
	VHAL_CHECK_NEAR(drive.Level<0>().Get(), 1.0, 1e-6);
	VHAL_CHECK_NEAR(drive.Level<1>().Get(), 1.0, 1e-6);
	VHAL_CHECK_NEAR(drive.Get(), 1.0, 1e-6);
}


void CheckResetRestartsThePhase() {
	Drive drive;
	drive.Level<0>().SetFeedback(0.0f);
	drive.SetReference(1.0f).Resolve();
	for (int call = 1; call < 5; ++call) {
		drive.Resolve();
	}
	drive.Reset();
	drive.Level<0>().SetFeedback(0.5f);
	drive.SetReference(1.0f).Resolve();
	VHAL_CHECK_NEAR(drive.Level<0>().Get(), 0.5, 1e-6);
}


}


// A tick that the levels refuse applies nothing: a tick of 5 gives the outer level 5 / 10 = 0 (invalidParameter), and a tick of zero is
// refused by both levels. Two cascades that take the same accepted tick, one of which then takes the refused ones, step identically.
void CheckRefusedTickAppliesNothing() {
	VariableDrive refused;
	VariableDrive accepted;
	VHAL_CHECK(refused.SetTickFrequency(1000) == ResultStatus::ok);
	VHAL_CHECK(accepted.SetTickFrequency(1000) == ResultStatus::ok);

	VHAL_CHECK(refused.SetTickFrequency(5) == ResultStatus::invalidParameter);
	VHAL_CHECK(refused.SetTickFrequency(0) == ResultStatus::invalidParameter);
	VHAL_CHECK(refused.CheckTickFrequency(5) == ResultStatus::invalidParameter);

	refused.SetReference(1.0f).Resolve();
	accepted.SetReference(1.0f).Resolve();
	VHAL_CHECK(refused.Get() == accepted.Get());
	VHAL_CHECK(refused.Get() != 0.0f);
}


int main() {
	CheckLevelsAreNumberedFromOutside();
	CheckOuterRunsEveryRatioCalls();
	CheckVariableTickSetsEachLevel();
	CheckThreeLevelsFirstCall();
	CheckResetRestartsThePhase();
	CheckRefusedTickAppliesNothing();
	return VhalCheck::Finish("TestPidCascade");
}
