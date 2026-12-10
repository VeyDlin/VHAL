#include <VHAL.h>
#include "ScriptedF1Adapter.h"
#include <Protocols/USB/.test/AdapterHelpers.h>


// The F1 behaviour the shared rules do not cover: the word stride of the packet memory, the refusals for the clocks and the shared
// packet memory, the Connect() and Disconnect() of a fixed pull-up, and the two ES096 workarounds (2.12.1 and 2.12.2).


// WaitMicroseconds() of the port multiplies SystemCoreClock. Zero makes its delay loops empty on the PC.
uint32 SystemCoreClock = 0;


namespace {


// Counts the bus resets the port reports to the core.
struct BusResetLog {
	uint32 count = 0;


	void OnBusReset(USBSpeed) {
		count++;
	}
};


// The BSP's state of the clocks before each test: the USB clock on, the CAN1 clock off.
void ResetClocks() {
	SimFsdevF1Family::usbClockEnabled = true;
	SimFsdevF1Family::canClockEnabled = false;
}


// A set-up adapter with a bus reset, the endpoints 0x81 (IN) and 0x01 (OUT) open, and the bus reset log attached.
void OpenBulkPair(ScriptedF1Adapter& sim, BusResetLog& log) {
	USBDeviceAdapter::Parameters parameters;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
	AdapterRules::ExpectConnected(sim);
	sim.InjectBusReset();
	sim.SetOnBusReset(Callback::Delegate<void(USBSpeed)>::Bind<BusResetLog, &BusResetLog::OnBusReset>(&log));
	SIM_EXPECT_EQ(sim.OpenEndpoint(AdapterRules::Bulk(0x81, 64)), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.OpenEndpoint(AdapterRules::Bulk(0x01, 64)), ResultStatus::ok);
}


// The packet memory is 512 bytes on a 32-bit stride. The TX buffer of an endpoint is written at its CPU address, and each byte lands
// where the stride puts it.
void TestPacketMemoryWordStride() {
	ResetClocks();
	ScriptedF1Adapter sim;
	BusResetLog log;
	OpenBulkPair(sim, log);

	// The packet bytes 0 to 3 of the TX buffer: byte 0 and 1 are the low and high byte of halfword 0 of the buffer, and bytes 2 and 3
	// the halfword one 4 bytes further, since the CPU sees the halfwords on a 32-bit stride.
	const uint8 payload[4] = {0xA1, 0xA2, 0xA3, 0xA4};
	SIM_EXPECT_EQ(sim.StartInTransfer(0x81, std::span<const uint8>(payload, 4), false), ResultStatus::ok);
	uint16 address = simFsdevF1.TxBufferAddress(1);
	SIM_EXPECT(address % 2U == 0);
	SIM_EXPECT(address + 4U <= SimFsdevF1Family::PmaSize);
	uint32 halfword = (address / 2U) * 4U;
	const uint8* memory = simFsdevF1.packetMemory;
	SIM_EXPECT_EQ(memory[halfword], 0xA1);
	SIM_EXPECT_EQ(memory[halfword + 1U], 0xA2);
	SIM_EXPECT_EQ(memory[halfword + 4U], 0xA3);
	SIM_EXPECT_EQ(memory[halfword + 5U], 0xA4);
	// The byte 2 of a 16-bit stride would be here. It is not written.
	SIM_EXPECT_EQ(memory[halfword + 2U], 0);
	SIM_EXPECT_EQ(memory[halfword + 3U], 0);
}


// The packet memory budget of the 512 bytes. The buffer table of the eight numbers takes 64 bytes, and endpoint 0 two 64-byte buffers,
// which leaves 512 - 192 = 320. A double-buffered 64-byte IN endpoint takes 2 * 64 = 128, so two of them fit (448 used) and a third
// needs 128 with 64 left: it is outOfMemory, and the endpoint is not opened.
void TestPacketMemoryBudget() {
	ResetClocks();
	ScriptedF1Adapter sim;
	USBDeviceAdapter::Parameters parameters;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
	AdapterRules::ExpectConnected(sim);
	sim.InjectBusReset();

	// Each double-buffered endpoint is a number of its own, since the two buffers of one number share its EPnR with the other direction.
	USBDeviceAdapter::EndpointConfig first = AdapterRules::Bulk(0x81, 64);
	first.doubleBuffer = true;
	SIM_EXPECT_EQ(sim.OpenEndpoint(first), ResultStatus::ok);
	USBDeviceAdapter::EndpointConfig second = AdapterRules::Bulk(0x82, 64);
	second.doubleBuffer = true;
	SIM_EXPECT_EQ(sim.OpenEndpoint(second), ResultStatus::ok);
	USBDeviceAdapter::EndpointConfig third = AdapterRules::Bulk(0x83, 64);
	third.doubleBuffer = true;
	SIM_EXPECT_EQ(sim.OpenEndpoint(third), ResultStatus::outOfMemory);
	SIM_EXPECT(sim.FindEndpoint(0x83) == nullptr);
}


// The isochronous budget of the 512 bytes, derived from the limits header as TestPacketMemoryBudget does. The buffer table of the eight
// numbers and endpoint 0 (two 64-byte buffers) leave 512 - 64 - 128 = 320 bytes. An isochronous IN endpoint takes two blocks of its even
// packet size, so 160 bytes fill the pool exactly (at 192 and 352, ending at 512), and 162 does not: the second block would start at 356
// and end at 518. An isochronous OUT endpoint takes two blocks of its size rounded to 32 bytes above 62, so 160 fits and 161 (a 192-byte
// block) does not.
void TestIsochronousBudget() {
	constexpr uint16 tableBytes = static_cast<uint16>(USBFsdevF1Limits::HardwareEndpointCount * USBFsdevBuffer::EntrySize);
	constexpr uint16 endpointZeroBytes = 2U * 64U;
	constexpr uint16 freeBytes = static_cast<uint16>(USBFsdevF1Limits::PmaSize - tableBytes - endpointZeroBytes);
	constexpr uint16 blockLimit = static_cast<uint16>(freeBytes / 2U);
	static_assert(blockLimit == 160U);

	ResetClocks();
	{
		ScriptedF1Adapter sim;
		USBDeviceAdapter::Parameters parameters;
		SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
		AdapterRules::ExpectConnected(sim);
		sim.InjectBusReset();
		SIM_EXPECT_EQ(sim.OpenEndpoint(AdapterRules::IsoEndpoint(0x81, blockLimit)), ResultStatus::ok);
	}
	{
		ScriptedF1Adapter sim;
		USBDeviceAdapter::Parameters parameters;
		SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
		AdapterRules::ExpectConnected(sim);
		sim.InjectBusReset();
		SIM_EXPECT_EQ(sim.OpenEndpoint(AdapterRules::IsoEndpoint(0x81, static_cast<uint16>(blockLimit + 2U))), ResultStatus::outOfMemory);
		SIM_EXPECT(sim.FindEndpoint(0x81) == nullptr);
	}
	{
		ScriptedF1Adapter sim;
		USBDeviceAdapter::Parameters parameters;
		SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
		AdapterRules::ExpectConnected(sim);
		sim.InjectBusReset();
		SIM_EXPECT_EQ(sim.OpenEndpoint(AdapterRules::IsoEndpoint(0x02, blockLimit)), ResultStatus::ok);
	}
	{
		ScriptedF1Adapter sim;
		USBDeviceAdapter::Parameters parameters;
		SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
		AdapterRules::ExpectConnected(sim);
		sim.InjectBusReset();
		SIM_EXPECT_EQ(sim.OpenEndpoint(AdapterRules::IsoEndpoint(0x02, static_cast<uint16>(blockLimit + 1U))), ResultStatus::outOfMemory);
		SIM_EXPECT(sim.FindEndpoint(0x02) == nullptr);
	}
}


// The USB clock and the shared packet memory: Initialization() refuses while the clock is off (notReady), and while the CAN1 clock
// is on (busy). It starts once both are off.
void TestClockAndSharedMemoryRefusals() {
	ResetClocks();
	ScriptedF1Adapter sim;
	USBDeviceAdapter::Parameters parameters;

	SimFsdevF1Family::usbClockEnabled = false;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::notReady);

	SimFsdevF1Family::usbClockEnabled = true;
	SimFsdevF1Family::canClockEnabled = true;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::busy);
	SIM_EXPECT(!sim.IsConnected());

	SimFsdevF1Family::canClockEnabled = false;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
}


// A fixed pull-up: Connect() marks the bus attached and reports notSupported; Disconnect() abandons the transfers, marks the bus
// detached and reports notSupported. Nothing is written to a pull-up register (the F1 has none), so every register the port touches
// is one the F1 block has.
void TestFixedPullUpConnection() {
	ResetClocks();
	ScriptedF1Adapter sim;
	BusResetLog log;
	OpenBulkPair(sim, log);
	SIM_EXPECT(sim.IsConnected());

	const uint8 payload[2] = {0x5A, 0x5B};
	SIM_EXPECT_EQ(sim.StartInTransfer(0x81, std::span<const uint8>(payload, 2), false), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.Disconnect(), ResultStatus::notSupported);
	SIM_EXPECT(!sim.IsConnected());
	SIM_EXPECT_EQ(sim.StartInTransfer(0x81, std::span<const uint8>(payload, 2), false), ResultStatus::notReady);

	// The detached adapter takes parameters again, and attaches once more.
	USBDeviceAdapter::Parameters parameters;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.Connect(), ResultStatus::notSupported);
	SIM_EXPECT(sim.IsConnected());

	SIM_EXPECT_EQ(simFsdevF1.unknownRegisterAccesses, 0);
}


// ES096 2.12.1 (ES0340 2.15.1): the port resets the peripheral with FRES before it sets FSUSP. The reset clears the endpoint registers
// and the function address, so both come back, and the reset does not reach the core as a bus reset.
void TestSuspendClearsPendingResume() {
	ResetClocks();
	ScriptedF1Adapter sim;
	BusResetLog log;
	OpenBulkPair(sim, log);
	simFsdevF1.WriteRegister(USBFsdevRegister::Daddr, static_cast<uint16>(USBFsdevDaddr::Ef | 5U));

	uint16 endpointBefore = simFsdevF1.ReadRegister(USBFsdevRegister::EpBase + 4U);
	uint16 addressBefore = simFsdevF1.ReadRegister(USBFsdevRegister::Daddr);
	uint32 busResetsBefore = log.count;
	uint32 forcedBefore = simFsdevF1.forcedResets;

	sim.InjectSuspend();
	SIM_EXPECT_EQ(simFsdevF1.forcedResets, forcedBefore + 1U);
	SIM_EXPECT_EQ(simFsdevF1.ReadRegister(USBFsdevRegister::Daddr), addressBefore);
	SIM_EXPECT_EQ(simFsdevF1.ReadRegister(USBFsdevRegister::EpBase + 4U), endpointBefore);
	SIM_EXPECT((simFsdevF1.ReadRegister(USBFsdevRegister::Cntr) & USBFsdevCntr::FSusp) != 0);
	SIM_EXPECT((simFsdevF1.ReadRegister(USBFsdevRegister::Istr) & USBFsdevIstr::Reset) == 0);
	SIM_EXPECT_EQ(log.count, busResetsBefore);
	SIM_EXPECT(sim.IsConnected());
}


// ES096 2.12.2 (ES0340 2.15.2): the SUSP interrupt is kept off for three ESOF ticks of a remote wakeup, and then it is enabled again.
// The SUSPM bit of CNTR enables the interrupt when set (RM0008 USB_CNTR bit 11), so the mask clears it.
void TestRemoteWakeupMasksSuspend() {
	ResetClocks();
	ScriptedF1Adapter sim;
	BusResetLog log;
	OpenBulkPair(sim, log);
	sim.InjectSuspend();

	SIM_EXPECT_EQ(sim.RemoteWakeup(), ResultStatus::ok);
	SIM_EXPECT((simFsdevF1.ReadRegister(USBFsdevRegister::Cntr) & USBFsdevCntr::SuspM) == 0);
	for (uint32 tick = 0; tick < 2; tick++) {
		simFsdevF1.RaiseIstrFlags(USBFsdevIstr::Esof);
		sim.IrqHandler();
	}

	SIM_EXPECT((simFsdevF1.ReadRegister(USBFsdevRegister::Cntr) & USBFsdevCntr::SuspM) == 0);
	simFsdevF1.RaiseIstrFlags(USBFsdevIstr::Esof);
	sim.IrqHandler();
	SIM_EXPECT((simFsdevF1.ReadRegister(USBFsdevRegister::Cntr) & USBFsdevCntr::SuspM) != 0);
	SIM_EXPECT(sim.FinishResume() == ResultStatus::ok);
	SIM_EXPECT((simFsdevF1.ReadRegister(USBFsdevRegister::Cntr) & USBFsdevCntr::SuspM) != 0);
	SIM_EXPECT((simFsdevF1.ReadRegister(USBFsdevRegister::Cntr) & USBFsdevCntr::Resume) == 0);
}


// The host ends a remote wakeup early with its own resume (WKUP): the SUSP mask ends with it, and the interrupt is enabled again.
void TestHostResumeEndsSuspendMask() {
	ResetClocks();
	ScriptedF1Adapter sim;
	BusResetLog log;
	OpenBulkPair(sim, log);
	sim.InjectSuspend();

	SIM_EXPECT_EQ(sim.RemoteWakeup(), ResultStatus::ok);
	SIM_EXPECT((simFsdevF1.ReadRegister(USBFsdevRegister::Cntr) & USBFsdevCntr::SuspM) == 0);
	sim.InjectResume();
	SIM_EXPECT((simFsdevF1.ReadRegister(USBFsdevRegister::Cntr) & USBFsdevCntr::SuspM) != 0);
}


// The F1 has no high-speed PHY: highSpeed is refused with notSupported before anything is stored or applied, so the parameters keep
// their default and the port is not connected, and the default parameters still initialize it.
void TestHighSpeedIsNotSupported() {
	ResetClocks();
	ScriptedF1Adapter sim;
	USBDeviceAdapter::Parameters parameters;
	parameters.highSpeed = true;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::notSupported);
	SIM_EXPECT(!sim.GetParameters().highSpeed);
	SIM_EXPECT(!sim.IsConnected());
	SIM_EXPECT_EQ(sim.SetParameters(USBDeviceAdapter::Parameters{}), ResultStatus::ok);
}


}


int main() {
	TestHighSpeedIsNotSupported();
	TestPacketMemoryWordStride();
	TestPacketMemoryBudget();
	TestIsochronousBudget();
	TestClockAndSharedMemoryRefusals();
	TestFixedPullUpConnection();
	TestSuspendClearsPendingResume();
	TestRemoteWakeupMasksSuspend();
	TestHostResumeEndsSuspendMask();
	return SimTest::Finish("TestUsbF1Port");
}
