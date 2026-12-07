#include <VHAL.h>
#include <Stm32G0FdcanSim.h>
#include <Adapter/Port/STM32/G0/CANAdapterG0.h>
#include <cstdio>
#include <vector>


// Host tests of the G0 FDCAN adapter's Deinitialization(). The register model of FDCAN1 and its message RAM is in
// shim/Stm32G0FdcanSim.h. The checks are: the controller leaves the bus and is held in INIT with CCE set, the interrupt enables and
// lines are cleared; the message RAM is not written; a failing before-hook changes nothing; the hooks run around the call; the
// operations return noInit until SetParameters(); a stopped bus clock refuses the call; and the destructor turns off only an
// initialized controller.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestCanAdapterG0.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestCanAdapterG0.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


const uint32 BusClockHz = 64000000U;


void ResetCase() {
	simFdcan1 = FDCAN_GlobalTypeDef();
	simFdcanClockEnabled = true;
	for (uint32 i = 0; i < sizeof(simMessageRam); i++) {
		simMessageRam[i] = 0;
	}
}


// A probe reads the state that the port keeps, which the public API does not show.
class CanProbe : public CANAdapterG0 {
public:
	CanProbe(): CANAdapterG0(FDCAN1, BusClockHz) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


// A configured controller: the default parameters, which SetParameters() applies and leaves the controller stopped.
void StartCan(CanProbe &can) {
	CANAdapterG0::Parameters parameters;
	EXPECT(can.SetParameters(parameters) == ResultStatus::ok);
}


// Deinitialization() on a running controller leaves the bus, holds INIT with CCE set, and clears the interrupt enables and lines.
void TestDeinitializationLocksTheController() {
	ResetCase();
	CanProbe can;
	StartCan(can);
	EXPECT(can.Start() == ResultStatus::ok);
	EXPECT((simFdcan1.CCCR & FDCAN_CCCR_INIT) == 0);
	EXPECT(simFdcan1.IE != 0);

	EXPECT(can.Deinitialization() == ResultStatus::ok);
	EXPECT(simFdcan1.CCCR & FDCAN_CCCR_INIT);
	EXPECT(simFdcan1.CCCR & FDCAN_CCCR_CCE);
	EXPECT_EQ(simFdcan1.IE, 0);
	EXPECT_EQ(simFdcan1.ILE, 0);
	EXPECT(can.State() == IAdapter::PeripheryState::deinitialized);
}


// The message RAM keeps every byte: the adapter writes no element and no filter in Deinitialization().
void TestMessageRamIsNotWritten() {
	ResetCase();
	CanProbe can;
	StartCan(can);
	for (uint32 i = 0; i < sizeof(simMessageRam); i++) {
		simMessageRam[i] = static_cast<uint8>(i * 7U + 3U);
	}
	std::vector<uint8> before(simMessageRam, simMessageRam + sizeof(simMessageRam));

	EXPECT(can.Deinitialization() == ResultStatus::ok);
	uint32 changed = 0;
	for (uint32 i = 0; i < sizeof(simMessageRam); i++) {
		if (simMessageRam[i] != before[i]) {
			changed++;
		}
	}
	EXPECT_EQ(changed, 0);
}


// A failing before-hook stops the call: the controller keeps its state, and the state stays initialized.
void TestFailingBeforeHookChangesNothing() {
	ResetCase();
	CanProbe can;
	StartCan(can);
	EXPECT(can.Start() == ResultStatus::ok);
	FDCAN_GlobalTypeDef before = simFdcan1;
	can.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};

	EXPECT(can.Deinitialization() == ResultStatus::busy);
	EXPECT_EQ(simFdcan1.CCCR, before.CCCR);
	EXPECT_EQ(simFdcan1.IE, before.IE);
	EXPECT(can.State() == IAdapter::PeripheryState::initialized);
}


// The before-hook sees the interrupts enabled, and the after-hook sees them cleared and the state deinitialized.
void TestHooksRunAroundTheController() {
	ResetCase();
	CanProbe can;
	StartCan(can);
	EXPECT(can.Start() == ResultStatus::ok);
	bool enabledSeenByBeforeHook = false;
	// The after hook writes two flags into one struct, and its lambda captures that struct and the adapter: two pointers, which a Callback::Function holds.
	struct AfterHookFlags {
		bool disabled = false;
		bool deinitialized = false;
	};
	AfterHookFlags afterFlags;
	bool& disabledSeenByAfterHook = afterFlags.disabled;
	bool& deinitializedSeenByAfterHook = afterFlags.deinitialized;
	can.beforePeripheryDeinitialization = [&]() -> ResultStatus {
		enabledSeenByBeforeHook = simFdcan1.IE != 0;
		return ResultStatus::ok;
	};
	can.afterPeripheryDeinitialization = [&afterFlags, &can]() -> ResultStatus {
		afterFlags.disabled = simFdcan1.IE == 0;
		afterFlags.deinitialized = can.State() == IAdapter::PeripheryState::deinitialized;
		return ResultStatus::ok;
	};

	EXPECT(can.Deinitialization() == ResultStatus::ok);
	EXPECT(enabledSeenByBeforeHook);
	EXPECT(disabledSeenByAfterHook);
	EXPECT(deinitializedSeenByAfterHook);
}


// After the call, the operations that return a status return noInit and write no register. SetParameters() makes them work again.
void TestOperationsReturnNoInitUntilSetParameters() {
	ResetCase();
	CanProbe can;
	StartCan(can);
	EXPECT(can.Deinitialization() == ResultStatus::ok);
	FDCAN_GlobalTypeDef after = simFdcan1;

	CANAdapterG0::Frame frame;
	CANAdapterG0::Filter filter;
	EXPECT(can.Start() == ResultStatus::noInit);
	EXPECT(can.Stop() == ResultStatus::noInit);
	EXPECT(can.SetFilter(0, filter) == ResultStatus::noInit);
	EXPECT(can.ClearFilter(0) == ResultStatus::noInit);
	EXPECT(can.Send(frame) == ResultStatus::noInit);
	EXPECT(can.Receive().Error() == ResultStatus::noInit);
	EXPECT(can.RecoverFromBusOff() == ResultStatus::noInit);
	EXPECT_EQ(simFdcan1.CCCR, after.CCCR);
	EXPECT_EQ(simFdcan1.IE, after.IE);

	StartCan(can);
	EXPECT(can.State() == IAdapter::PeripheryState::initialized);
	EXPECT(can.Start() == ResultStatus::ok);
}


// A bus clock that is off refuses the call before any register is written, and the state stays initialized.
void TestStoppedClockRefusesWithoutChange() {
	ResetCase();
	CanProbe can;
	StartCan(can);
	FDCAN_GlobalTypeDef before = simFdcan1;
	simFdcanClockEnabled = false;

	EXPECT(can.Deinitialization() == ResultStatus::notReady);
	EXPECT_EQ(simFdcan1.CCCR, before.CCCR);
	EXPECT(can.State() == IAdapter::PeripheryState::initialized);
	simFdcanClockEnabled = true;
}


// The destructor turns off only a controller that was initialized and is not deinitialized yet.
void TestDestructorTurnsOffOnlyAnInitializedController() {
	ResetCase();
	{
		CANAdapterG0 neverInitialized(FDCAN1, BusClockHz);
	}
	EXPECT_EQ(simFdcan1.CCCR, 0);

	{
		CANAdapterG0 initialized(FDCAN1, BusClockHz);
		CANAdapterG0::Parameters parameters;
		EXPECT(initialized.SetParameters(parameters) == ResultStatus::ok);
	}
	EXPECT(simFdcan1.CCCR & FDCAN_CCCR_INIT);
	EXPECT(simFdcan1.CCCR & FDCAN_CCCR_CCE);

	ResetCase();
	int afterHookCalls = 0;
	{
		CANAdapterG0 deinitialized(FDCAN1, BusClockHz);
		CANAdapterG0::Parameters parameters;
		deinitialized.SetParameters(parameters);
		deinitialized.afterPeripheryDeinitialization = [&]() -> ResultStatus {
			afterHookCalls++;
			return ResultStatus::ok;
		};
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
	}
	EXPECT_EQ(afterHookCalls, 1);
}


} // namespace


int main() {
	TestDeinitializationLocksTheController();
	TestMessageRamIsNotWritten();
	TestFailingBeforeHookChangesNothing();
	TestHooksRunAroundTheController();
	TestOperationsReturnNoInitUntilSetParameters();
	TestStoppedClockRefusesWithoutChange();
	TestDestructorTurnsOffOnlyAnInitializedController();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G0 FDCAN checks passed\n");
	return 0;
}
