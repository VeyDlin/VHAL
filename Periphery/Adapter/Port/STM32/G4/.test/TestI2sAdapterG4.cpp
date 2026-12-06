#include <VHAL.h>
#include <Stm32G4I2sSim.h>
#include <Adapter/Port/STM32/G4/I2SAdapterG4.h>
#include <cstdio>


// Host tests of the G4 I2S adapter's Deinitialization(): the instance is reset alone, a refused reset keeps the adapter
// initialized, a pending transfer is aborted, the hooks run in order, the transfer operations refuse with noInit until the next
// SetParameters(), and the destructor resets an initialized instance only.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2sAdapterG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestI2sAdapterG4.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


// Master mode needs the bus clock of the instance, so the probe gives one.
constexpr uint32 BusClockHz = 48000000;


// The state is readable by a test only through this probe, as the adapter keeps it protected.
class I2sStateProbe: public I2SAdapterG4 {
public:
	I2sStateProbe(SPI_TypeDef *i2s): I2SAdapterG4(i2s, BusClockHz) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


void ResetSimulation() {
	SimI2sResetInstance(&simI2s2);
	SimI2sResetInstance(&simI2s3);
	SimI2sResetInstance(&simUnknownI2s);
	simClockSpi2Enabled = true;
	simClockSpi3Enabled = true;
	simI2sDeInitCalls.clear();
	simI2sDeInitFails = false;
}


I2SAdapterG4::Parameters DefaultParameters() {
	return I2SAdapterG4::Parameters();
}


// The reset clears the instance it was given, and no other instance. The neighbour keeps its configuration.
void TestDeinitializationResetsOnlyOwnInstance() {
	ResetSimulation();
	I2sStateProbe i2s(SPI2);
	I2sStateProbe neighbour(SPI3);
	EXPECT(neighbour.SetParameters(DefaultParameters()) == ResultStatus::ok);
	EXPECT(i2s.SetParameters(DefaultParameters()) == ResultStatus::ok);
	uint32 neighbourCfgr = simI2s3.I2SCFGR;
	simI2sDeInitCalls.clear();

	EXPECT(i2s.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simI2s2.I2SCFGR, 0);
	EXPECT_EQ(simI2s2.I2SPR, 0x00000002U);
	EXPECT_EQ(simI2s3.I2SCFGR, neighbourCfgr);
	EXPECT_EQ(simI2sDeInitCalls.size(), 1);
	EXPECT(simI2sDeInitCalls.size() == 1 && simI2sDeInitCalls[0] == SPI2);
	EXPECT(i2s.State() == IAdapter::PeripheryState::deinitialized);
}


// The port keeps the adapter initialized when its reset is refused: the call returns error and the after-hook does not run.
void TestRefusedResetReturnsErrorAndKeepsState() {
	ResetSimulation();
	I2sStateProbe i2s(SPI2);
	EXPECT(i2s.SetParameters(DefaultParameters()) == ResultStatus::ok);
	int afterCount = 0;
	i2s.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};
	simI2sDeInitFails = true;

	EXPECT(i2s.Deinitialization() == ResultStatus::error);
	EXPECT_EQ(afterCount, 0);
	EXPECT(i2s.State() == IAdapter::PeripheryState::initialized);
	EXPECT(simI2s2.I2SCFGR & SPI_I2SCFGR_I2SE);
	simI2sDeInitFails = false;
}


// After Deinitialization() the transfer operations refuse with noInit, and SetParameters() brings the instance back.
void TestOperationsRefuseThenWorkAfterSetParameters() {
	ResetSimulation();
	I2sStateProbe i2s(SPI2);
	EXPECT(i2s.SetParameters(DefaultParameters()) == ResultStatus::ok);
	EXPECT(i2s.Deinitialization() == ResultStatus::ok);

	uint16 buffer[2] = {};
	EXPECT(i2s.Transmit(buffer, 2) == ResultStatus::noInit);
	EXPECT(i2s.TransmitAsync(buffer, 2) == ResultStatus::noInit);
	EXPECT(i2s.StopTransmit() == ResultStatus::noInit);
	EXPECT(i2s.StopReceive() == ResultStatus::noInit);
	EXPECT(simI2s2.I2SCFGR == 0);

	EXPECT(i2s.SetParameters(DefaultParameters()) == ResultStatus::ok);
	EXPECT(i2s.State() == IAdapter::PeripheryState::initialized);
	EXPECT(i2s.Transmit(buffer, 2) != ResultStatus::noInit);
}


// A failing before-hook stops the call with its status, and nothing is changed. A failing after-hook returns its status, runs
// last, and sees the state already deinitialized.
void TestHookOrderAndFailingHooks() {
	ResetSimulation();
	I2sStateProbe i2s(SPI2);
	EXPECT(i2s.SetParameters(DefaultParameters()) == ResultStatus::ok);
	uint32 configuredCfgr = simI2s2.I2SCFGR;
	simI2sDeInitCalls.clear();
	int afterCount = 0;
	i2s.beforePeripheryDeinitialization = [] () -> ResultStatus { return ResultStatus::busy; };
	i2s.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	EXPECT(i2s.Deinitialization() == ResultStatus::busy);
	EXPECT(simI2sDeInitCalls.empty());
	EXPECT_EQ(simI2s2.I2SCFGR, configuredCfgr);
	EXPECT_EQ(afterCount, 0);
	EXPECT(i2s.State() == IAdapter::PeripheryState::initialized);

	i2s.beforePeripheryDeinitialization = nullptr;
	IAdapter::PeripheryState stateInAfterHook = IAdapter::PeripheryState::notInitialized;
	i2s.afterPeripheryDeinitialization = [&i2s, &stateInAfterHook] () -> ResultStatus {
		stateInAfterHook = i2s.State();
		return ResultStatus::error;
	};
	EXPECT(i2s.Deinitialization() == ResultStatus::error);
	EXPECT(stateInAfterHook == IAdapter::PeripheryState::deinitialized);
	EXPECT(i2s.State() == IAdapter::PeripheryState::deinitialized);
}


// A transfer that is pending when the port is deinitialized is aborted: after SetParameters() the next asynchronous transmit is
// accepted, not refused busy.
void TestDeinitializationAbortsPendingTransfer() {
	ResetSimulation();
	I2sStateProbe i2s(SPI2);
	EXPECT(i2s.SetParameters(DefaultParameters()) == ResultStatus::ok);
	uint16 buffer[2] = { 1, 2 };
	// Size is in bytes: one 16-bit stereo frame is four bytes.
	EXPECT(i2s.TransmitAsync(buffer, 4) == ResultStatus::ok);
	// The first transfer is pending, so a second one is refused busy. This is the premise of the test.
	EXPECT(i2s.TransmitAsync(buffer, 4) == ResultStatus::busy);

	EXPECT(i2s.Deinitialization() == ResultStatus::ok);
	EXPECT(i2s.SetParameters(DefaultParameters()) == ResultStatus::ok);
	EXPECT(i2s.TransmitAsync(buffer, 4) == ResultStatus::ok);
}


// The destructor of an initialized adapter resets its instance, and the destructor of a never-initialized one resets nothing.
void TestDestructorResetsOnlyInitializedInstance() {
	ResetSimulation();
	{
		I2SAdapterG4 i2s(SPI2, BusClockHz);
		EXPECT(i2s.SetParameters(DefaultParameters()) == ResultStatus::ok);
		simI2sDeInitCalls.clear();
	}
	EXPECT_EQ(simI2sDeInitCalls.size(), 1);
	EXPECT_EQ(simI2s2.I2SCFGR, 0);

	simI2sDeInitCalls.clear();
	{
		I2SAdapterG4 never(SPI3, BusClockHz);
	}
	EXPECT(simI2sDeInitCalls.empty());
}


}


int main() {
	TestDeinitializationResetsOnlyOwnInstance();
	TestRefusedResetReturnsErrorAndKeepsState();
	TestOperationsRefuseThenWorkAfterSetParameters();
	TestHookOrderAndFailingHooks();
	TestDeinitializationAbortsPendingTransfer();
	TestDestructorResetsOnlyInitializedInstance();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestI2sAdapterG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestI2sAdapterG4: all checks passed\n");
	return 0;
}
