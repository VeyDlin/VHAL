#include <VHAL.h>
#include <esp_adc/adc_oneshot.h>
#include <esp_adc/adc_cali.h>
#include <esp_adc/adc_cali_scheme.h>
#include <Adapter/Port/ESP32/Common/ADCAdapterESP.h>
#include <cstdio>
#include <string>
#include <vector>

// Host tests for Deinitialization() on the ESP32 ADC adapter, against the oneshot and calibration model in shim/esp_adc/. The
// adapter deletes its calibration handles first, then the oneshot unit. A failed unit delete returns error and keeps the unit, so
// a second call finishes the work. After a successful call the transfer and read operations return noInit until the next
// successful SetParameters().

namespace {


int failureCount = 0;
std::vector<std::string> hookLog;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestADCDeinitialization.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define ADC_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void ResetDriver() {
	adcStubRegistry.unitInUse[0] = false;
	adcStubRegistry.unitInUse[1] = false;
	adcStubRegistry.calls.clear();
	adcStubRegistry.failCall = nullptr;
	adcCaliLiveCount = 0;
	hookLog.clear();
}


void ClearCalls() {
	adcStubRegistry.calls.clear();
}


bool CallsAre(const std::vector<std::string>& expected) {
	if (adcStubRegistry.calls.size() != expected.size()) {
		return false;
	}

	for (std::size_t i = 0; i < expected.size(); i++) {
		if (expected[i] != adcStubRegistry.calls[i]) {
			return false;
		}
	}

	return true;
}


// Exposes the state the adapter keeps for its own checks.
class ADCProbe : public ADCAdapterESP {
public:
	ADCProbe(adc_unit_t adcUnit) : ADCAdapterESP(adcUnit) { }

	IAdapter::PeripheryState State() const {
		return peripheryState;
	}
};


// Initializes the unit with one regular channel and creates its calibration.
void SetUpCalibrated(ADCProbe& adc) {
	ADC_TRUE(adc.SetParameters(ADCAdapterESP::Parameters{}) == ResultStatus::ok);
	ADC_TRUE(adc.ConfigRegularGroup(ADCAdapterESP::RegularParameters{}, { ADCAdapterESP::RegularChannel{ 0, 0 } }) == ResultStatus::ok);
	ADC_TRUE(adc.Calibration() == ResultStatus::ok);
}


// The calibration handle is deleted first, then the unit. The unit is free again and no calibration handle is live.
void TestDeinitializationDeletesCalibrationThenUnit() {
	ResetDriver();
	ADCProbe adc(ADC_UNIT_1);
	SetUpCalibrated(adc);
	ADC_TRUE(adcCaliLiveCount == 1);
	ClearCalls();

	ADC_TRUE(adc.Deinitialization() == ResultStatus::ok);
	ADC_TRUE(CallsAre({ "adc_cali_delete", "adc_oneshot_del_unit" }));
	ADC_TRUE(!adcStubRegistry.unitInUse[ADC_UNIT_1]);
	ADC_TRUE(adcCaliLiveCount == 0);
	ADC_TRUE(adc.State() == IAdapter::PeripheryState::deinitialized);
}


// A failed unit delete returns error and keeps the unit in use and the state initialized. The calibration is already gone. A
// second call deletes the unit, and it deletes no calibration again.
void TestFailedUnitDeleteKeepsUnitAndState() {
	ResetDriver();
	ADCProbe adc(ADC_UNIT_1);
	SetUpCalibrated(adc);
	bool afterRan = false;
	adc.afterPeripheryDeinitialization = [&afterRan]() -> ResultStatus {
		afterRan = true;
		return ResultStatus::ok;
	};
	adcStubRegistry.failCall = "adc_oneshot_del_unit";

	ADC_TRUE(adc.Deinitialization() == ResultStatus::error);
	ADC_TRUE(adcStubRegistry.unitInUse[ADC_UNIT_1]);
	ADC_TRUE(adc.State() == IAdapter::PeripheryState::initialized);
	ADC_TRUE(!afterRan);

	ClearCalls();
	ADC_TRUE(adc.Deinitialization() == ResultStatus::ok);
	ADC_TRUE(CallsAre({ "adc_oneshot_del_unit" }));
	ADC_TRUE(!adcStubRegistry.unitInUse[ADC_UNIT_1]);
	ADC_TRUE(adc.State() == IAdapter::PeripheryState::deinitialized);
	ADC_TRUE(afterRan);
}


// After deinitialization the reads and the calibration refuse with noInit, and nothing reaches the driver.
void TestOperationsRefuseAfterDeinitialization() {
	ResetDriver();
	ADCProbe adc(ADC_UNIT_1);
	SetUpCalibrated(adc);
	ADC_TRUE(adc.Deinitialization() == ResultStatus::ok);
	ClearCalls();

	ADC_TRUE(adc.ReadVoltage(1).IsErr());
	ADC_TRUE(adc.ReadVoltage(1).Error() == ResultStatus::noInit);
	ADC_TRUE(adc.RawToVoltage(100, 1).IsErr());
	ADC_TRUE(adc.RawToVoltage(100, 1).Error() == ResultStatus::noInit);
	ADC_TRUE(adc.Calibration() == ResultStatus::noInit);
	ADC_TRUE(adc.ConfigRegularGroup(ADCAdapterESP::RegularParameters{}, { ADCAdapterESP::RegularChannel{ 0, 0 } }) == ResultStatus::noInit);
	ADC_TRUE(adcStubRegistry.calls.empty());
}


// SetParameters() after deinitialization creates the unit again, and the reads work once a channel is configured again.
void TestReinitializationAfterDeinitialization() {
	ResetDriver();
	ADCProbe adc(ADC_UNIT_1);
	SetUpCalibrated(adc);
	ADC_TRUE(adc.Deinitialization() == ResultStatus::ok);

	SetUpCalibrated(adc);
	ADC_TRUE(adc.State() == IAdapter::PeripheryState::initialized);
	ADC_TRUE(adcStubRegistry.unitInUse[ADC_UNIT_1]);
	ADC_TRUE(adc.ReadVoltage(1).IsOk());
}


// The before-hook sees the unit still in use. The after-hook sees it released and the state deinitialized.
void TestHooksRunInOrder() {
	ResetDriver();
	ADCProbe adc(ADC_UNIT_1);
	SetUpCalibrated(adc);

	adc.beforePeripheryDeinitialization = [&adc]() -> ResultStatus {
		hookLog.push_back(adcStubRegistry.unitInUse[ADC_UNIT_1] ? "before:held" : "before:released");
		ADC_TRUE(adc.State() == IAdapter::PeripheryState::initialized);
		return ResultStatus::ok;
	};
	adc.afterPeripheryDeinitialization = [&adc]() -> ResultStatus {
		hookLog.push_back(!adcStubRegistry.unitInUse[ADC_UNIT_1] ? "after:released" : "after:held");
		ADC_TRUE(adc.State() == IAdapter::PeripheryState::deinitialized);
		return ResultStatus::ok;
	};

	ADC_TRUE(adc.Deinitialization() == ResultStatus::ok);
	ADC_TRUE(hookLog.size() == 2);
	ADC_TRUE(hookLog.size() == 2 && hookLog[0] == "before:held");
	ADC_TRUE(hookLog.size() == 2 && hookLog[1] == "after:released");
}


// A failing before-hook returns its status with the driver untouched and the state initialized. Once the hook passes, a second call
// releases the calibration and the unit, so the adapter's destructor has nothing left to leak.
void TestBeforeHookFailureChangesNothing() {
	ResetDriver();
	ADCProbe adc(ADC_UNIT_1);
	SetUpCalibrated(adc);
	adc.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};
	ClearCalls();

	ADC_TRUE(adc.Deinitialization() == ResultStatus::error);
	ADC_TRUE(adcStubRegistry.calls.empty());
	ADC_TRUE(adcStubRegistry.unitInUse[ADC_UNIT_1]);
	ADC_TRUE(adcCaliLiveCount == 1);
	ADC_TRUE(adc.State() == IAdapter::PeripheryState::initialized);

	adc.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::ok;
	};
	ADC_TRUE(adc.Deinitialization() == ResultStatus::ok);
	ADC_TRUE(!adcStubRegistry.unitInUse[ADC_UNIT_1]);
	ADC_TRUE(adcCaliLiveCount == 0);
	ADC_TRUE(adc.State() == IAdapter::PeripheryState::deinitialized);
}


// A never-initialized adapter's destructor calls nothing. An initialized one releases its calibration and its unit.
void TestDestructorReleasesOnlyAnInitializedAdapter() {
	ResetDriver();
	{
		ADCProbe neverInitialized(ADC_UNIT_1);
		ClearCalls();
	}
	ADC_TRUE(adcStubRegistry.calls.empty());

	ResetDriver();
	{
		ADCProbe initialized(ADC_UNIT_1);
		SetUpCalibrated(initialized);
	}
	ADC_TRUE(!adcStubRegistry.unitInUse[ADC_UNIT_1]);
	ADC_TRUE(adcCaliLiveCount == 0);
}


}


int main() {
	TestDeinitializationDeletesCalibrationThenUnit();
	TestFailedUnitDeleteKeepsUnitAndState();
	TestOperationsRefuseAfterDeinitialization();
	TestReinitializationAfterDeinitialization();
	TestHooksRunInOrder();
	TestBeforeHookFailureChangesNothing();
	TestDestructorReleasesOnlyAnInitializedAdapter();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestADCDeinitialization: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestADCDeinitialization: all checks passed\n");
	return 0;
}
