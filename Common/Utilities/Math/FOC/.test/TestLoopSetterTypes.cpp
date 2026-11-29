#include "ClosedLoopHarness.h"
#include <Utilities/Result/ResultStatus.h>


// The run-time setters of the loops take the types of their number type (PID::SetterValue): an IQ loop takes a float, a float or double
// loop takes a float and a double. This test checks that the calls which the rule allows compile and return ok, on the field-weakening
// limit (SetVoltageLimit) and the speed reference (SetSpeedReference) of each number type. The refused call (a double on an IQ loop) is
// a compile-fail snippet in .test/CompileFail.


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

	return FOCCheck::Finish();
}
