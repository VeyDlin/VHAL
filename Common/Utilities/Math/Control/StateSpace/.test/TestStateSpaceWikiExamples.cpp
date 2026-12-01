#include <Utilities/Math/Control/StateSpace/StateSpace.h>
#include <VhalCheck.h>
#include <limits>


// The examples of the StateSpace wiki page, as the page writes them: each configuration, the use functions and every public member.
// The values of the checks are the ones the page's text states (the hand recurrences of TestStateSpace).


namespace {


constexpr Matrix<4, 4, float> a4{{0.9f, 0.1f, 0.0f, 0.0f, 0.0f, 0.9f, 0.1f, 0.0f, 0.0f, 0.0f, 0.8f, 0.1f, 0.0f, 0.0f, 0.0f, 0.8f}};
constexpr Matrix<4, 2, float> b4{{0.1f, 0.0f, 0.0f, 0.1f, 0.0f, 0.1f, 0.1f, 0.0f}};
constexpr Matrix<2, 4, float> c4{{1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f}};
constexpr Matrix<2, 2, float> d4{{0.0f, 0.0f, 0.0f, 0.0f}};
constexpr Matrix<2, 4, float> k4{{0.2f, 0.1f, 0.0f, 0.0f, 0.0f, 0.0f, 0.2f, 0.1f}};
constexpr Matrix<2, 2, float> nbar4{{0.5f, 0.0f, 0.0f, 0.5f}};


using Smallest = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(Matrix<1, 1, float>{{0.9f}}, Matrix<1, 1, float>{{0.1f}}, Matrix<1, 1, float>{{1.0f}}, Matrix<1, 1, float>{{0.0f}})
		.FixedRate(1000);
}>;


using Largest = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(a4, b4, c4, d4)
		.StateFeedback(k4)
		.Reference(nbar4)
		.FixedRate(1000);
}>;


using Plant = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(Matrix<2, 2, float>{{1.0f, 1.0f, 0.0f, 1.0f}}, Matrix<2, 1, float>{{0.0f, 1.0f}}, Matrix<1, 2, float>{{1.0f, 0.0f}},
			Matrix<1, 1, float>{{1.0f}})
		.FixedRate(1000);
}>;


using Loop = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(Matrix<2, 2, float>{{0.5f, 0.1f, 0.0f, 0.8f}}, Matrix<2, 1, float>{{0.0f, 1.0f}}, Matrix<1, 2, float>{{1.0f, 0.0f}},
			Matrix<1, 1, float>{{0.0f}})
		.StateFeedback(Matrix<1, 2, float>{{0.2f, 0.5f}})
		.Reference(Matrix<1, 1, float>{{0.3f}})
		.FixedRate(1000);
}>;


using Feedback = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(Matrix<2, 2, float>{{0.5f, 0.1f, 0.0f, 0.8f}}, Matrix<2, 1, float>{{0.0f, 1.0f}}, Matrix<1, 2, float>{{1.0f, 0.0f}},
			Matrix<1, 1, float>{{0.0f}})
		.StateFeedback(Matrix<1, 2, float>{{0.2f, 0.5f}})
		.FixedRate(1000);
}>;


float Step(float input) {
	static Smallest plant;
	return plant.Update(input);
}


ColumnVector<1, float> StepColumn(const ColumnVector<1, float>& input) {
	static Plant plant;
	return plant.Update(input);
}


float StepLoop(float reference, const ColumnVector<2, float>& estimate) {
	static Loop loop;
	ColumnVector<1, float> target{};
	target(0, 0) = reference;
	ColumnVector<1, float> command = loop.Control(target, estimate);
	return loop.Update(command)(0, 0);
}


ColumnVector<2, float> StepLargest(const ColumnVector<2, float>& reference) {
	static Largest loop;
	ColumnVector<4, float> estimate{};
	ColumnVector<2, float> command = loop.Control(reference, estimate);
	return loop.Update(command);
}


ResultStatus Retune(Loop& loop) {
	return loop.SetGains(Matrix<1, 2, float>{{0.1f, 0.4f}});
}


ResultStatus RetuneReference(Loop& loop) {
	return loop.SetReferenceGain(Matrix<1, 1, float>{{0.5f}});
}


float FeedbackControl(const Loop& loop, float reference, const ColumnVector<2, float>& estimate) {
	ColumnVector<1, float> target{};
	target(0, 0) = reference;
	return loop.Control(target, estimate)(0, 0);
}


float Command(const Feedback& loop, const ColumnVector<2, float>& estimate) {
	return loop.Control(estimate)(0, 0);
}


}


int main() {
	// The one-state system from rest with a unit input: the output of the state before each step, 0, then 0.1.
	VHAL_CHECK_NEAR(Step(1.0f), 0.0f, 5e-6f);
	VHAL_CHECK_NEAR(Step(1.0f), 0.1f, 5e-6f);

	// The double integrator with a feedthrough from rest: the output is D u = 1 at the first step, and C x = 0 + 1 at the second.
	ColumnVector<1, float> unit{};
	unit(0, 0) = 1.0f;
	VHAL_CHECK_NEAR(StepColumn(unit)(0, 0), 1.0f, 5e-6f);
	VHAL_CHECK_NEAR(StepColumn(unit)(0, 0), 1.0f, 5e-6f);

	// The closed loop from rest with r = 1: u = 0.3, and the output of the state before the step, 0.
	ColumnVector<2, float> rest{};
	VHAL_CHECK_NEAR(StepLoop(1.0f, rest), 0.0f, 5e-6f);

	// The four-state block with r = (1, 0) from rest: u = Nbar r = (0.5, 0). The first output is C x0 + D u = 0, and the state
	// becomes x = B u = (0.05, 0, 0, 0.05). The second step, with the same u, outputs C x = (0.05, 0).
	ColumnVector<2, float> reference{};
	reference(0, 0) = 1.0f;
	ColumnVector<2, float> first = StepLargest(reference);
	VHAL_CHECK_NEAR(first(0, 0), 0.0f, 5e-6f);
	VHAL_CHECK_NEAR(first(1, 0), 0.0f, 5e-6f);
	ColumnVector<2, float> output = StepLargest(reference);
	VHAL_CHECK_NEAR(output(0, 0), 0.05f, 5e-6f);
	VHAL_CHECK_NEAR(output(1, 0), 0.0f, 5e-6f);

	Loop loop;
	VHAL_CHECK(Retune(loop) == ResultStatus::ok);
	VHAL_CHECK(RetuneReference(loop) == ResultStatus::ok);
	VHAL_CHECK(loop.SetGains(Matrix<1, 2, float>{{std::numeric_limits<float>::quiet_NaN(), 0.4f}}) == ResultStatus::invalidParameter);
	VHAL_CHECK_NEAR(FeedbackControl(loop, 1.0f, rest), 0.5f, 5e-6f);

	// Feedback alone: u = -K xhat = -(0.2 * 0.03 + 0.5 * 0.39) for the estimate (0.03, 0.39), with the wiki's K of 0.2 and 0.5.
	ColumnVector<2, float> estimate{};
	estimate(0, 0) = 0.03f;
	estimate(1, 0) = 0.39f;
	VHAL_CHECK_NEAR(Command(Feedback{}, estimate), -0.201f, 5e-6f);

	return VhalCheck::Finish("TestStateSpaceWikiExamples");
}
