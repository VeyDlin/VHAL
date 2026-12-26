#include <VHAL.h>
#include <VhalCheck.h>
#include "FakeBleAdapter.h"
#include <cstring>


// Host tests of SetParameters() in the base class: a call that is refused changes nothing, on every port.


namespace {


// A port whose start fails or succeeds as the test says.
class StartingAdapter : public FakeBleAdapter {
public:
	ResultStatus nextStart = ResultStatus::ok;
	uint32 starts = 0U;


protected:
	ResultStatus Initialization() override {
		starts++;
		if (nextStart != ResultStatus::ok) {
			return nextStart;
		}

		return FakeBleAdapter::Initialization();
	}
};


void TestStartedRadioKeepsItsParameters() {
	StartingAdapter ble;
	VHAL_CHECK(ble.SetParameters({ .deviceName = "First", .appearance = 1U }) == ResultStatus::ok);
	VHAL_CHECK(ble.IsStarted());

	VHAL_CHECK(ble.SetParameters({ .deviceName = "Second", .appearance = 2U }) == ResultStatus::busy);
	VHAL_CHECK_EQ(std::strcmp(ble.GetParameters().deviceName, "First"), 0);
	VHAL_CHECK_EQ(ble.GetParameters().appearance, uint16(1U));
	VHAL_CHECK_EQ(ble.starts, uint32(1U));
}


void TestFailedStartKeepsTheParameters() {
	StartingAdapter ble;
	ble.nextStart = ResultStatus::timeout;
	VHAL_CHECK(ble.SetParameters({ .deviceName = "Failed", .appearance = 7U }) == ResultStatus::timeout);
	VHAL_CHECK_EQ(ble.GetParameters().appearance, BleAdapter::Parameters().appearance);

	ble.nextStart = ResultStatus::ok;
	VHAL_CHECK(ble.SetParameters({ .deviceName = "Works", .appearance = 8U }) == ResultStatus::ok);
	VHAL_CHECK_EQ(std::strcmp(ble.GetParameters().deviceName, "Works"), 0);
	VHAL_CHECK_EQ(ble.GetParameters().appearance, uint16(8U));
}


void TestRefusedProtectionKeepsTheParameters() {
	StartingAdapter ble;
	VHAL_CHECK(ble.SetParameters({ .deviceName = "Open", .mitm = true, .ioCapability = BleAdapter::IoCapability::None }) == ResultStatus::invalidParameter);
	VHAL_CHECK(!ble.GetParameters().mitm);
	VHAL_CHECK_EQ(ble.starts, uint32(0U));
}


}


int main() {
	TestStartedRadioKeepsItsParameters();
	TestFailedStartKeepsTheParameters();
	TestRefusedProtectionKeepsTheParameters();
	return VhalCheck::Finish("TestBleParameters");
}
