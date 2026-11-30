#include <VHAL.h>
#include "SimOtgFsAdapter.h"
#include <cstdio>


// Register-level cases of the F4 USB OTG FS port on the register model of SimOtgFsController.h. Each case starts from a power-up of
// the model and a new adapter. The cases here cover the initialization sequence, the clock and the reset polls, the soft connect,
// the bus reset and the enumeration speed.


namespace {


int failureCount = 0;
uint32 busResetCount = 0;
USBSpeed lastBusResetSpeed = USBSpeed::Low;
uint32 errorCount = 0;
USBDeviceAdapter::Error lastError = USBDeviceAdapter::Error::Crc;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestOtgFsPort.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestOtgFsPort.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


void OnBusResetFree(USBSpeed speed) {
	busResetCount++;
	lastBusResetSpeed = speed;
}


void OnErrorFree(USBDeviceAdapter::Error error) {
	errorCount++;
	lastError = error;
}


// Serves the port's interrupt while the model has a flag its mask lets through, as the vector would.
void ServeInterrupts(SimOtgFsAdapter& adapter) {
	SimOtgFsController& sim = SimOtgFsController::Current();
	for (uint32 i = 0; i < 8 && sim.InterruptPending(); i++) {
		adapter.IrqHandler();
	}
}


void BindEvents(SimOtgFsAdapter& adapter) {
	adapter.onBusReset = Callback::Delegate<void(USBSpeed)>::Bind<&OnBusResetFree>();
	adapter.onError = Callback::Delegate<void(USBDeviceAdapter::Error)>::Bind<&OnErrorFree>();
}


void ResetCounts() {
	busResetCount = 0;
	lastBusResetSpeed = USBSpeed::Low;
	errorCount = 0;
	lastError = USBDeviceAdapter::Error::Crc;
}


void TestInitializationSequence() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	SimOtgFsAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT_EQ(sim.errorCount, 0);
	EXPECT(sim.Peek(SimOtgFsRegister::Gusbcfg) & SimOtgFsBit::GusbcfgFdmod);
	EXPECT_EQ((sim.Peek(SimOtgFsRegister::Gusbcfg) >> 10) & 0xFU, 6);
	EXPECT_EQ(sim.Peek(SimOtgFsRegister::Dcfg) & 0x3U, 3);
	EXPECT(sim.Peek(SimOtgFsRegister::Dctl) & SimOtgFsBit::DctlSdis);
	EXPECT(sim.Peek(SimOtgFsRegister::Gahbcfg) & SimOtgFsBit::GahbcfgGint);
	EXPECT_EQ(sim.Peek(SimOtgFsRegister::Gintmsk), SimOtgFsBit::GintstsUsbrst | SimOtgFsBit::GintstsEnumdne);
	EXPECT(!adapter.IsConnected());
}


void TestClockOffIsNotReady() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	SimOtgFsFamily::clockEnabled = false;
	SimOtgFsAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::notReady);
	SimOtgFsFamily::clockEnabled = true;
}


void TestAhbIdleStuckIsNotReady() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	sim.ahbIdleStuck = true;
	SimOtgFsAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::notReady);
	sim.ahbIdleStuck = false;
}


void TestEndpointCountRange() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	for (uint32 count : {0U, 5U}) {
		sim.Reset();
		SimOtgFsAdapter adapter;
		USBDeviceAdapter::Parameters parameters;
		parameters.endpointCount = static_cast<uint8>(count);
		EXPECT(adapter.SetParameters(parameters) == ResultStatus::invalidParameter);
	}
	sim.Reset();
	SimOtgFsAdapter adapter;
	USBDeviceAdapter::Parameters parameters;
	parameters.endpointCount = 4;
	EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestSoftConnect() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	SimOtgFsAdapter adapter;
	EXPECT(adapter.Connect() == ResultStatus::notReady);
	EXPECT(adapter.Disconnect() == ResultStatus::notReady);
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	EXPECT((sim.Peek(SimOtgFsRegister::Dctl) & SimOtgFsBit::DctlSdis) == 0);
	EXPECT(adapter.IsConnected());
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::busy);
	EXPECT(adapter.Disconnect() == ResultStatus::ok);
	EXPECT(sim.Peek(SimOtgFsRegister::Dctl) & SimOtgFsBit::DctlSdis);
	EXPECT(!adapter.IsConnected());
	EXPECT_EQ(sim.errorCount, 0);
}


void TestBusResetCallsOnBusResetEachTime() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	ResetCounts();
	SimOtgFsAdapter adapter;
	BindEvents(adapter);
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	sim.HostBusReset();
	ServeInterrupts(adapter);
	EXPECT_EQ(busResetCount, 1);
	EXPECT(lastBusResetSpeed == USBSpeed::Full);
	sim.HostBusReset();
	ServeInterrupts(adapter);
	EXPECT_EQ(busResetCount, 2);
	EXPECT((sim.Peek(SimOtgFsRegister::Gintsts) & SimOtgFsBit::GintstsUsbrst) == 0);
	EXPECT(sim.Peek(SimOtgFsRegister::InBase + SimOtgFsRegister::Ctl) & SimOtgFsBit::EpUsbaep);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestBusResetClearsTheAddress() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	SimOtgFsAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	sim.WriteRegister(SimOtgFsRegister::Dcfg, (sim.Peek(SimOtgFsRegister::Dcfg) & ~SimOtgFsBit::DcfgDad) | (9U << 4));
	sim.HostBusReset();
	EXPECT((sim.Peek(SimOtgFsRegister::Dcfg) & SimOtgFsBit::DcfgDad) == 0);
}


void TestEnumerationSpeedMustBeFullSpeed() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	ResetCounts();
	SimOtgFsAdapter adapter;
	BindEvents(adapter);
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	sim.HostEnumerationDone(3);
	ServeInterrupts(adapter);
	EXPECT_EQ(errorCount, 0);
	sim.HostEnumerationDone(0);
	ServeInterrupts(adapter);
	EXPECT_EQ(errorCount, 1);
	EXPECT(lastError == USBDeviceAdapter::Error::Unknown);
}


uint32 startOfFrameCount = 0;
uint16 lastFrameNumber = 0;


void OnStartOfFrameFree(uint16 frameNumber) {
	startOfFrameCount++;
	lastFrameNumber = frameNumber;
}


void TestStartOfFrameEvents() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	startOfFrameCount = 0;
	SimOtgFsAdapter adapter;
	adapter.onStartOfFrame = Callback::Delegate<void(uint16)>::Bind<&OnStartOfFrameFree>();
	USBDeviceAdapter::Parameters parameters;
	parameters.startOfFrameEvents = true;
	EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(sim.HostSof());
	ServeInterrupts(adapter);
	EXPECT(sim.HostSof());
	ServeInterrupts(adapter);
	EXPECT_EQ(startOfFrameCount, 2);
	EXPECT_EQ(lastFrameNumber, 2);
	EXPECT_EQ(adapter.GetFrameNumber(), 2);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestStartOfFrameEventsAreOffByDefault() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	startOfFrameCount = 0;
	SimOtgFsAdapter adapter;
	adapter.onStartOfFrame = Callback::Delegate<void(uint16)>::Bind<&OnStartOfFrameFree>();
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(sim.HostSof());
	EXPECT((sim.Peek(SimOtgFsRegister::Gintmsk) & SimOtgFsBit::GintstsSof) == 0);
	EXPECT_EQ(startOfFrameCount, 0);
}


void TestSetHighestEndpointNumber() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	SimOtgFsAdapter adapter;
	EXPECT(adapter.SetHighestEndpointNumber(3) == ResultStatus::ok);
	EXPECT(adapter.SetHighestEndpointNumber(4) == ResultStatus::invalidParameter);
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	EXPECT(adapter.SetHighestEndpointNumber(1) == ResultStatus::busy);
}


void RunCase(void (*testCase)(), const char* name) {
	const int before = failureCount;
	testCase();
	if (failureCount != before) {
		std::fprintf(stderr, "case failed: %s\n", name);
	}
}


}


int main() {
	RunCase(TestInitializationSequence, "TestInitializationSequence");
	RunCase(TestClockOffIsNotReady, "TestClockOffIsNotReady");
	RunCase(TestAhbIdleStuckIsNotReady, "TestAhbIdleStuckIsNotReady");
	RunCase(TestEndpointCountRange, "TestEndpointCountRange");
	RunCase(TestSoftConnect, "TestSoftConnect");
	RunCase(TestBusResetCallsOnBusResetEachTime, "TestBusResetCallsOnBusResetEachTime");
	RunCase(TestBusResetClearsTheAddress, "TestBusResetClearsTheAddress");
	RunCase(TestEnumerationSpeedMustBeFullSpeed, "TestEnumerationSpeedMustBeFullSpeed");
	RunCase(TestSetHighestEndpointNumber, "TestSetHighestEndpointNumber");
	RunCase(TestStartOfFrameEvents, "TestStartOfFrameEvents");
	RunCase(TestStartOfFrameEventsAreOffByDefault, "TestStartOfFrameEventsAreOffByDefault");
	return failureCount == 0 ? 0 : 1;
}
