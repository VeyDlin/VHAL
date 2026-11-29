#include "ClosedLoopHarness.h"
#include <Utilities/Result/ResultStatus.h>


// The run-time setters of the loops take the types of their number type (PID::SetterValue): an IQ loop takes a float, a float or double
// loop takes a float and a double. This test checks that the calls which the rule allows compile and return ok, on the field-weakening
// limit (SetVoltageLimit), the speed reference (SetSpeedReference) and the position reference (SetPositionReference) of each number
// type, and that each call stores its value: the position as given, the speed per period of its controller. The refused call (a double
// on an IQ loop) is a compile-fail snippet in .test/CompileFail.


namespace {


// The stored position reference of a position loop of the number type T, read from the position module's data.
template<typename T, typename Loop>
double StoredPosition(const Loop& loop) {
	return FOCCheck::ToDouble(FOC::LoopAccess::ConstDataOf<FOC::Tag::PositionOf<ClosedLoop::PositionPid<T>>>(loop).reference);
}


// The stored speed reference, in turns per period, of a speed loop of the number type T.
template<typename T, typename Loop>
double StoredSpeed(const Loop& loop) {
	return FOCCheck::ToDouble(FOC::LoopAccess::ConstDataOf<FOC::Tag::SpeedLoopOf<ClosedLoop::SpeedPid<T>>>(loop).reference);
}


}


int main() {
	ClosedLoop::FieldLoopOf<IQ<24, 64>> iqField;
	FOCCheck::Expect(iqField.SetVoltageLimit(0.4f) == ResultStatus::ok, "IQ loop: SetVoltageLimit takes a float", __LINE__);
	FOCCheck::Expect(iqField.SetSpeedReference(ClosedLoop::ElectricalTurnsPerSecond<IQ<24, 64>>(40.0)) == ResultStatus::ok,
		"IQ loop: SetSpeedReference takes the float of the harness", __LINE__);

	ClosedLoop::FieldLoopOf<double> doubleField;
	FOCCheck::Expect(doubleField.SetVoltageLimit(0.4) == ResultStatus::ok, "double loop: SetVoltageLimit takes a double", __LINE__);
	FOCCheck::Expect(doubleField.SetVoltageLimit(0.4f) == ResultStatus::ok, "double loop: SetVoltageLimit takes a float", __LINE__);

	ClosedLoop::FieldLoopOf<float> floatField;
	FOCCheck::Expect(floatField.SetVoltageLimit(0.4f) == ResultStatus::ok, "float loop: SetVoltageLimit takes a float", __LINE__);
	FOCCheck::Expect(floatField.SetVoltageLimit(0.4) == ResultStatus::ok, "float loop: SetVoltageLimit takes a double", __LINE__);

	ClosedLoop::SpeedLoopOf<IQ<24, 64>> iqSpeed;
	FOCCheck::Expect(iqSpeed.SetSpeedReference(10.0f) == ResultStatus::ok, "IQ speed loop: SetSpeedReference takes a float", __LINE__);

	ClosedLoop::SpeedLoopOf<double> doubleSpeed;
	FOCCheck::Expect(doubleSpeed.SetSpeedReference(10.0) == ResultStatus::ok, "double speed loop: SetSpeedReference takes a double", __LINE__);

	ClosedLoop::SpeedLoopOf<float> floatSpeed;
	FOCCheck::Expect(floatSpeed.SetSpeedReference(10.0) == ResultStatus::ok, "float speed loop: SetSpeedReference takes a double", __LINE__);

	// SpeedRuntime::SetSpeedReference (SpeedLoop.h) delegates to the free FOC::SetSpeedReference (SpeedState.h), which divides the value by
	// the controller's rate. The speed controller runs at 500 Hz, so 125 turns per second is 0.25 turn per period.
	FOCCheck::Expect(iqSpeed.SetSpeedReference(125.0f) == ResultStatus::ok, "IQ speed loop: SetSpeedReference stores a float", __LINE__);
	FOCCheck::Expect(StoredSpeed<IQ<24, 64>>(iqSpeed) == 0.25, "IQ speed loop: a float reference is stored as 0.25 per period", __LINE__);
	FOCCheck::Expect(iqSpeed.SetSpeedReference(IQ<24, 64>::FromFloat(125.0f)) == ResultStatus::ok,
		"IQ speed loop: SetSpeedReference takes the IQ value", __LINE__);
	FOCCheck::Expect(StoredSpeed<IQ<24, 64>>(iqSpeed) == 0.25, "IQ speed loop: the IQ reference is stored as 0.25 per period", __LINE__);

	FOCCheck::Expect(doubleSpeed.SetSpeedReference(125.0) == ResultStatus::ok, "double speed loop: SetSpeedReference stores a double", __LINE__);
	FOCCheck::Expect(StoredSpeed<double>(doubleSpeed) == 0.25, "double speed loop: a double reference is stored as 0.25 per period", __LINE__);

	FOCCheck::Expect(floatSpeed.SetSpeedReference(125.0) == ResultStatus::ok, "float speed loop: SetSpeedReference stores a double", __LINE__);
	FOCCheck::Expect(StoredSpeed<float>(floatSpeed) == 0.25, "float speed loop: a double reference is stored as 0.25 per period", __LINE__);

	ClosedLoop::PositionLoopOf<IQ<24, 64>> iqPosition;
	FOCCheck::Expect(iqPosition.SetPositionReference(0.25f) == ResultStatus::ok, "IQ position loop: SetPositionReference takes a float", __LINE__);
	FOCCheck::Expect(StoredPosition<IQ<24, 64>>(iqPosition) == 0.25, "IQ position loop: a float reference is stored as 0.25 turn", __LINE__);
	FOCCheck::Expect(iqPosition.SetPositionReference(IQ<24, 64>::FromFloat(0.5f)) == ResultStatus::ok,
		"IQ position loop: SetPositionReference takes the IQ value", __LINE__);
	FOCCheck::Expect(StoredPosition<IQ<24, 64>>(iqPosition) == 0.5, "IQ position loop: the IQ reference is stored as 0.5 turn", __LINE__);

	ClosedLoop::PositionLoopOf<double> doublePosition;
	FOCCheck::Expect(doublePosition.SetPositionReference(0.25) == ResultStatus::ok, "double position loop: SetPositionReference takes a double", __LINE__);
	FOCCheck::Expect(StoredPosition<double>(doublePosition) == 0.25, "double position loop: a double reference is stored as 0.25 turn", __LINE__);

	ClosedLoop::PositionLoopOf<float> floatPosition;
	FOCCheck::Expect(floatPosition.SetPositionReference(0.25) == ResultStatus::ok, "float position loop: SetPositionReference takes a double", __LINE__);
	FOCCheck::Expect(StoredPosition<float>(floatPosition) == 0.25, "float position loop: a double reference is stored as 0.25 turn", __LINE__);

	return FOCCheck::Finish();
}
