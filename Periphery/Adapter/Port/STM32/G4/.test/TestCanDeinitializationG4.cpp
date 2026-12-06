#include <VHAL.h>
#include <Stm32G4CanSim.h>
#include <Adapter/Port/STM32/G4/CANAdapterG4.h>
#include <cstdio>
#include <cstring>
#include <vector>


// Host tests of the G4 FDCAN adapter's Deinitialization(): the controller is stopped and left in initialization mode with CCE
// set, the instance's interrupts and interrupt lines are disabled, and the message RAM is left byte for byte as it was. The
// other instance keeps its registers and its block of the RAM. The register model is in shim/Stm32G4CanSim.h.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestCanDeinitializationG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


constexpr uint32 KernelClockHz = 40000000U;
constexpr uint32 RamBlockSize = FDCAN_SIM_RAM_INSTANCE_SIZE;
constexpr uint32 TxBufferAll = 0x7U;


// The state is readable by a test only through this probe, as the adapter keeps it protected.
class CanStateProbe: public CANAdapterG4 {
public:
	CanStateProbe(FDCAN_GlobalTypeDef *can): CANAdapterG4(can, KernelClockHz) { }

	IAdapter::PeripheryState State() const {
		return peripheryState;
	}
};


CANAdapterG4::Parameters ConfiguredParameters() {
	CANAdapterG4::Parameters parameters;
	parameters.nominalBitrate = 500000;
	return parameters;
}


// Both controllers are clocked and reset, the message RAM holds a known pattern, and the interrupt mask is clear.
void ResetCase() {
	simFdcan1.Reset();
	simFdcan2.Reset();
	simRccApb1Enr1 = LL_APB1_GRP1_PERIPH_FDCAN;
	simPrimask = 0;
	for (uint32 i = 0; i < FDCAN_SIM_RAM_SIZE; i++) {
		simFdcanMessageRam[i] = static_cast<uint8>(i * 7U + 3U);
	}
}


// Copies the RAM block of one instance, so a test can compare it after a call.
void CopyRamBlock(uint32 instance, uint8 (&block)[RamBlockSize]) {
	std::memcpy(block, &simFdcanMessageRam[instance * RamBlockSize], RamBlockSize);
}


bool SameRamBlock(uint32 instance, const uint8 (&block)[RamBlockSize]) {
	return std::memcmp(block, &simFdcanMessageRam[instance * RamBlockSize], RamBlockSize) == 0;
}


bool SameRegisters(const FDCAN_GlobalTypeDef &left, const FDCAN_GlobalTypeDef &right) {
	return std::memcmp(&left, &right, sizeof(FDCAN_GlobalTypeDef)) == 0;
}


// Every operation that returns a status, as the caller reaches it, is refused with noInit.
void ExpectAllOperationsRefused(CANAdapterG4& can) {
	CANAdapterG4::Filter filter;
	CANAdapterG4::Frame frame;

	EXPECT(can.Start() == ResultStatus::noInit);
	EXPECT(can.Stop() == ResultStatus::noInit);
	EXPECT(can.SetFilter(0, filter) == ResultStatus::noInit);
	EXPECT(can.ClearFilter(0) == ResultStatus::noInit);
	EXPECT(can.Send(frame) == ResultStatus::noInit);
	EXPECT(can.Receive().IsErr());
	EXPECT(can.Receive().Error() == ResultStatus::noInit);
	EXPECT(can.RecoverFromBusOff() == ResultStatus::noInit);
}


// The call stops the controller, leaves it in initialization mode with CCE set, and disables the interrupts and the interrupt
// lines of the instance. The queued frames are cancelled on the way.
void TestDeinitializationStopsAndDisablesInterrupts() {
	ResetCase();
	CanStateProbe can(FDCAN1);
	EXPECT(can.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(can.Start() == ResultStatus::ok);
	EXPECT(simFdcan1.IE != 0);
	EXPECT((simFdcan1.CCCR & FDCAN_CCCR_INIT) == 0);

	EXPECT(can.Deinitialization() == ResultStatus::ok);
	EXPECT((simFdcan1.CCCR & FDCAN_CCCR_INIT) != 0);
	EXPECT((simFdcan1.CCCR & FDCAN_CCCR_CCE) != 0);
	EXPECT(simFdcan1.IE == 0);
	EXPECT(simFdcan1.ILE == 0);
	EXPECT(simFdcan1.TXBCR == TxBufferAll);
	EXPECT(can.State() == IAdapter::PeripheryState::deinitialized);
	EXPECT(can.GetBusState() == CANAdapterG4::BusState::Stopped);
}


// The reset of the instance leaves the message RAM byte for byte as it was, including the filters the adapter wrote before.
void TestMessageRamIsUnchanged() {
	ResetCase();
	CanStateProbe can(FDCAN1);
	EXPECT(can.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	CANAdapterG4::Filter standard;
	standard.id = 0x123;
	standard.mask = 0x7FF;
	EXPECT(can.SetFilter(0, standard) == ResultStatus::ok);
	CANAdapterG4::Filter extended;
	extended.id = 0x1ABCDEF;
	extended.mask = 0x1FFFFFFF;
	extended.extended = true;
	EXPECT(can.SetFilter(0, extended) == ResultStatus::ok);
	EXPECT(can.Start() == ResultStatus::ok);

	uint8 before[RamBlockSize];
	CopyRamBlock(0, before);
	uint8 neighbourBefore[RamBlockSize];
	CopyRamBlock(1, neighbourBefore);

	EXPECT(can.Deinitialization() == ResultStatus::ok);
	EXPECT(SameRamBlock(0, before));
	EXPECT(SameRamBlock(1, neighbourBefore));
}


// The call on FDCAN1 leaves FDCAN2 running: its registers and its block of the message RAM keep their values.
void TestOtherInstanceIsUntouched() {
	ResetCase();
	CanStateProbe can1(FDCAN1);
	CanStateProbe can2(FDCAN2);
	EXPECT(can1.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(can2.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(can2.Start() == ResultStatus::ok);
	EXPECT(can1.Start() == ResultStatus::ok);

	FDCAN_GlobalTypeDef otherRegisters = simFdcan2;
	uint8 otherRam[RamBlockSize];
	CopyRamBlock(1, otherRam);

	EXPECT(can1.Deinitialization() == ResultStatus::ok);
	EXPECT(SameRegisters(simFdcan2, otherRegisters));
	EXPECT(SameRamBlock(1, otherRam));
	EXPECT(can2.State() == IAdapter::PeripheryState::initialized);
	EXPECT(can2.GetBusState() == CANAdapterG4::BusState::ErrorActive);
}


// The hooks run in order: the before-hook first, then the port part, then the after-hook, which sees the interrupts off.
void TestHooksRunInOrderAroundThePortPart() {
	ResetCase();
	CanStateProbe can(FDCAN1);
	EXPECT(can.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(can.Start() == ResultStatus::ok);

	std::vector<int> order;
	uint32 interruptsAtAfter = 1;
	can.beforePeripheryDeinitialization = [&order]() -> ResultStatus {
		order.push_back(1);
		return ResultStatus::ok;
	};
	can.afterPeripheryDeinitialization = [&order, &interruptsAtAfter]() -> ResultStatus {
		order.push_back(3);
		interruptsAtAfter = simFdcan1.IE;
		return ResultStatus::ok;
	};

	EXPECT(can.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);
	EXPECT(interruptsAtAfter == 0);
}


// A failing before-hook changes nothing: the controller keeps its interrupts, and the after-hook does not run.
void TestFailingBeforeHookChangesNothing() {
	ResetCase();
	CanStateProbe can(FDCAN1);
	EXPECT(can.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(can.Start() == ResultStatus::ok);
	FDCAN_GlobalTypeDef before = simFdcan1;
	int afterCalls = 0;

	can.beforePeripheryDeinitialization = []() -> ResultStatus { return ResultStatus::error; };
	can.afterPeripheryDeinitialization = [&afterCalls]() -> ResultStatus {
		afterCalls++;
		return ResultStatus::ok;
	};

	EXPECT(can.Deinitialization() == ResultStatus::error);
	EXPECT(SameRegisters(simFdcan1, before));
	EXPECT(afterCalls == 0);
	EXPECT(can.State() == IAdapter::PeripheryState::initialized);
	EXPECT(can.Stop() != ResultStatus::noInit);
}


// A clock that is off makes the call return notReady, with the registers and the state left as they were.
void TestClockOffReturnsNotReadyAndKeepsState() {
	ResetCase();
	CanStateProbe can(FDCAN1);
	EXPECT(can.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	FDCAN_GlobalTypeDef before = simFdcan1;
	simRccApb1Enr1 = 0;

	EXPECT(can.Deinitialization() == ResultStatus::notReady);
	EXPECT(SameRegisters(simFdcan1, before));
	EXPECT(can.State() == IAdapter::PeripheryState::initialized);
	simRccApb1Enr1 = LL_APB1_GRP1_PERIPH_FDCAN;
	EXPECT(can.Stop() != ResultStatus::noInit);
}


// After Deinitialization() every operation that returns a status is refused, and none of them writes the registers or the RAM.
void TestOperationsRefusedAfterDeinitialization() {
	ResetCase();
	CanStateProbe can(FDCAN1);
	EXPECT(can.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(can.Deinitialization() == ResultStatus::ok);
	FDCAN_GlobalTypeDef before = simFdcan1;
	uint8 ramBefore[RamBlockSize];
	CopyRamBlock(0, ramBefore);

	ExpectAllOperationsRefused(can);
	EXPECT(SameRegisters(simFdcan1, before));
	EXPECT(SameRamBlock(0, ramBefore));
}


// SetParameters() after the deinitialization brings the controller back, and the controller starts again with its filters.
void TestSetParametersAfterDeinitializationWorksAgain() {
	ResetCase();
	CanStateProbe can(FDCAN1);
	EXPECT(can.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(can.Deinitialization() == ResultStatus::ok);

	EXPECT(can.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(can.State() == IAdapter::PeripheryState::initialized);
	CANAdapterG4::Filter filter;
	filter.id = 0x123;
	filter.mask = 0x7FF;
	EXPECT(can.SetFilter(0, filter) == ResultStatus::ok);
	EXPECT(can.Start() == ResultStatus::ok);
	EXPECT((simFdcan1.CCCR & FDCAN_CCCR_INIT) == 0);
	EXPECT(simFdcan1.IE != 0);
}


// A never-initialized adapter's destructor leaves the registers alone. An initialized adapter's destructor turns its controller off.
void TestNeverInitializedDestructorDoesNothing() {
	ResetCase();
	simFdcan1.IE = FDCAN_IE_RF0NE;
	FDCAN_GlobalTypeDef before = simFdcan1;
	{
		CanStateProbe can(FDCAN1);
	}
	EXPECT(SameRegisters(simFdcan1, before));
}


void TestInitializedDestructorTurnsControllerOff() {
	ResetCase();
	{
		CanStateProbe can(FDCAN1);
		EXPECT(can.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
		EXPECT(can.Start() == ResultStatus::ok);
	}
	EXPECT((simFdcan1.CCCR & FDCAN_CCCR_INIT) != 0);
	EXPECT(simFdcan1.IE == 0);
	EXPECT(simFdcan1.ILE == 0);
}


}


int main() {
	TestDeinitializationStopsAndDisablesInterrupts();
	TestMessageRamIsUnchanged();
	TestOtherInstanceIsUntouched();
	TestHooksRunInOrderAroundThePortPart();
	TestFailingBeforeHookChangesNothing();
	TestClockOffReturnsNotReadyAndKeepsState();
	TestOperationsRefusedAfterDeinitialization();
	TestSetParametersAfterDeinitializationWorksAgain();
	TestNeverInitializedDestructorDoesNothing();
	TestInitializedDestructorTurnsControllerOff();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestCanDeinitializationG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestCanDeinitializationG4: all checks passed\n");
	return 0;
}
