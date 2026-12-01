#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>


// The run-time setters take the types of their number type (PID::SetterValue): a float, or the number type itself, on every controller,
// and a double only on a float or double controller. This test checks that the calls which the rule allows compile and return ok. The
// refused calls (a double on an IQ controller) are compile-fail snippets in .test/compile.


namespace {


using FloatPid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).Integral(1.0f).Derivative(0.1f).BackCalculation(5.0f)
		.OutputLimits(-1.0f, 1.0f).FixedRate(1000);
}>;

using DoublePid = PID::Controller<+[] {
	return PID::Builder<double>().Proportional(1.0f).Integral(1.0f).Derivative(0.1f).BackCalculation(5.0f)
		.OutputLimits(-1.0f, 1.0f).FixedRate(1000);
}>;

using IqPid = PID::Controller<+[] {
	return PID::Builder<iq24>().Proportional(1.0f).Integral(1.0f).Derivative(0.1f).BackCalculation(5.0f)
		.OutputLimits(-1.0f, 1.0f).FixedRate(1000);
}>;

using FloatSchedule = PID::Controller<+[] {
	return PID::Builder<float>().GainSchedule(PID::Table<float, 2>{ { { 0.0f, 1.0f, 0.0f, 0.0f }, { 10.0f, 2.0f, 0.0f, 0.0f } } })
		.FixedRate(1000);
}>;

using IqSchedule = PID::Controller<+[] {
	return PID::Builder<iq24>().GainSchedule(PID::Table<float, 2>{ { { 0.0f, 1.0f, 0.0f, 0.0f }, { 10.0f, 2.0f, 0.0f, 0.0f } } })
		.FixedRate(1000);
}>;

using IqProportional = PID::Controller<+[] {
	return PID::Builder<iq24>().Proportional(1.0f).FixedRate(1000);
}>;


// A float or double controller takes a float and a double; an IQ controller takes a float and the IQ value.
template<typename Controller>
void CheckFloatAndNumberType(Controller& controller) {
	VHAL_CHECK(controller.SetIntegral(0.5f) == ResultStatus::ok);
	VHAL_CHECK(controller.CheckIntegral(0.5f) == ResultStatus::ok);
	VHAL_CHECK(controller.SetDerivative(0.05f) == ResultStatus::ok);
	VHAL_CHECK(controller.CheckDerivative(0.05f) == ResultStatus::ok);
	VHAL_CHECK(controller.SetBackCalculation(4.0f) == ResultStatus::ok);
}


}


int main() {
	FloatPid floatPid;
	DoublePid doublePid;
	IqPid iqPid;
	CheckFloatAndNumberType(floatPid);
	CheckFloatAndNumberType(doublePid);
	CheckFloatAndNumberType(iqPid);

	// A double is taken by the float and double controllers, and the value is refused only by its range (the controller's own rule).
	VHAL_CHECK(floatPid.SetIntegral(0.5) == ResultStatus::ok);
	VHAL_CHECK(doublePid.SetIntegral(0.5) == ResultStatus::ok);
	VHAL_CHECK(doublePid.SetDerivative(0.05) == ResultStatus::ok);
	VHAL_CHECK(floatPid.SetBackCalculation(4.0) == ResultStatus::ok);

	// The IQ value itself is taken by an IQ controller.
	VHAL_CHECK(iqPid.SetIntegral(iq24(0.5f)) == ResultStatus::ok);

	FloatSchedule floatSchedule;
	IqSchedule iqSchedule;
	VHAL_CHECK(floatSchedule.SetScheduleValue(5.0f) == ResultStatus::ok);
	VHAL_CHECK(floatSchedule.SetScheduleValue(5.0) == ResultStatus::ok);
	VHAL_CHECK(iqSchedule.SetScheduleValue(5.0f) == ResultStatus::ok);

	// A proportional gain computed at run time: an IQ controller refuses a value its number type cannot hold (iq24 holds up to just
	// below 128) with outOfRange, and the gain stays at 1, so the output is the error. A value that fits is taken.
	IqProportional proportionalLoop;
	proportionalLoop.SetReference(iq24::FromFloat(0.5f));
	proportionalLoop.SetFeedback(iq24::FromFloat(0.0f));
	proportionalLoop.Resolve();
	VHAL_CHECK(proportionalLoop.Get() == iq24::FromFloat(0.5f));

	VHAL_CHECK(proportionalLoop.CheckProportional(500.0f) == ResultStatus::outOfRange);
	VHAL_CHECK(proportionalLoop.SetProportional(500.0f) == ResultStatus::outOfRange);
	proportionalLoop.Resolve();
	VHAL_CHECK(proportionalLoop.Get() == iq24::FromFloat(0.5f));

	// 128 is the first magnitude iq24 cannot hold: its largest raw value is 127.99999994, and 128 would saturate to it silently.
	VHAL_CHECK(proportionalLoop.CheckProportional(128.0f) == ResultStatus::outOfRange);
	VHAL_CHECK(proportionalLoop.SetProportional(128.0f) == ResultStatus::outOfRange);
	proportionalLoop.Resolve();
	VHAL_CHECK(proportionalLoop.Get() == iq24::FromFloat(0.5f));

	VHAL_CHECK(proportionalLoop.SetProportional(2.0f) == ResultStatus::ok);
	proportionalLoop.Resolve();
	VHAL_CHECK(proportionalLoop.Get() == iq24::FromFloat(1.0f));

	return VhalCheck::Finish("TestPidSetterTypes");
}
