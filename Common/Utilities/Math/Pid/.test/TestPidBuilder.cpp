#include <Utilities/Math/Pid/Controller.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the builder: the modules of a chain may come in any order, and the gain schedule interpolates between its rows. The
// refused configurations are compile-fail snippets in the compile folder, each with the message the builder prints.


namespace {


// The same modules given in two orders run the same arithmetic: the output sequences agree at every step.
void CheckOrderIndependence() {
	using Forward = Pid::Controller<+[] {
		return Pid::Builder<float>()
			.Proportional(2.0f)
			.Integral(0.5f)
			.Derivative(0.1f)
			.OutputLimits(-10.0f, 10.0f)
			.IntegratorLimits(-5.0f, 5.0f)
			.BackCalculation(0.5f)
			.FixedRate(1000);
	}>;
	using Backward = Pid::Controller<+[] {
		return Pid::Builder<float>()
			.FixedRate(1000)
			.BackCalculation(0.5f)
			.IntegratorLimits(-5.0f, 5.0f)
			.OutputLimits(-10.0f, 10.0f)
			.Derivative(0.1f)
			.Integral(0.5f)
			.Proportional(2.0f);
	}>;

	Forward forward;
	Backward backward;
	for (int step = 0; step < 200; ++step) {
		float reference = 3.0f * static_cast<float>((step * 11) % 13) - 18.0f;
		float feedback = 2.0f * static_cast<float>((step * 5) % 7) - 6.0f;
		forward.SetReference(reference).SetFeedback(feedback).Resolve();
		backward.SetReference(reference).SetFeedback(feedback).Resolve();
		VHAL_CHECK_NEAR(backward.Get(), forward.Get(), 0.0);
	}
}


// The module set is the set of the chain: the order of the calls does not change it.
void CheckModuleSetIsOrderFree() {
	using Chain = Pid::Controller<+[] {
		return Pid::Builder<float>().Integral(1.0f).Proportional(1.0f).FixedRate(1000);
	}>;
	static_assert(Chain::Has<Pid::Tag::Integral>);
	static_assert(Chain::Has<Pid::Tag::Proportional>);
	static_assert(!Chain::Has<Pid::Tag::Derivative>);
	static_assert(!Chain::Has<Pid::Tag::Velocity>);
}


// The schedule: exact at the rows, the midpoint of two rows gives the mean of their gains, and the gain is flat outside the table.
void CheckScheduleInterpolation() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>()
			.GainSchedule(Pid::Table<float, 3>{{
				{0.0f, 1.0f, 0.0f, 0.0f},
				{50.0f, 2.0f, 0.0f, 0.0f},
				{100.0f, 4.0f, 0.0f, 0.0f}
			}})
			.FixedRate(1000);
	}>;

	PidController pid;
	VHAL_CHECK(pid.SetScheduleValue(0.0f) == ResultStatus::ok);
	pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 1.0, 1e-6);

	VHAL_CHECK(pid.SetScheduleValue(50.0f) == ResultStatus::ok);
	pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 2.0, 1e-6);

	VHAL_CHECK(pid.SetScheduleValue(25.0f) == ResultStatus::ok);
	pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 1.5, 1e-6);

	VHAL_CHECK(pid.SetScheduleValue(75.0f) == ResultStatus::ok);
	pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 3.0, 1e-6);

	VHAL_CHECK(pid.SetScheduleValue(-40.0f) == ResultStatus::ok);
	pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 1.0, 1e-6);

	VHAL_CHECK(pid.SetScheduleValue(500.0f) == ResultStatus::ok);
	pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 4.0, 1e-6);
}


}


int main() {
	CheckOrderIndependence();
	CheckModuleSetIsOrderFree();
	CheckScheduleInterpolation();
	return VhalCheck::Finish("TestPidBuilder");
}
