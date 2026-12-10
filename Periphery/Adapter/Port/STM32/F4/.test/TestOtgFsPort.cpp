#include <VHAL.h>
#include "SimOtgFsAdapter.h"
#include <VhalCheck.h>
#include <cstdio>


static_assert(SimOtgFsFamily::EndpointCount == USBDwc2F4Limits::EndpointCount, "the simulator endpoint count differs from the F4 limits");
static_assert(SimOtgFsFamily::FifoWords == USBDwc2F4Limits::FifoWords, "the simulator FIFO size differs from the F4 limits");
static_assert(SimOtgFsFamily::RxFifoWords == USBDwc2F4Limits::RxFifoWords, "the simulator receive FIFO size differs from the F4 limits");


// Register-level cases of the F4 USB OTG FS port on the register model of SimOtgFsController.h. Each case starts from a power-up of
// the model and a new adapter. The cases here cover the initialization sequence, the clock and the reset, the soft connect,
// the bus reset and the enumeration speed.


namespace {


uint32 busResetCount = 0;
USBSpeed lastBusResetSpeed = USBSpeed::Low;
uint32 errorCount = 0;
USBDeviceAdapter::Error lastError = USBDeviceAdapter::Error::Crc;


#define EXPECT(condition) VHAL_CHECK(condition)
#define EXPECT_EQ(actual, expected) VHAL_CHECK_EQ(actual, expected)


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
	const uint32 interruptMask = SimOtgFsBit::GintstsUsbrst | SimOtgFsBit::GintstsEnumdne | SimOtgFsBit::GintstsUsbsusp | SimOtgFsBit::GintstsWkupint | SimOtgFsBit::GintstsRxflvl | SimOtgFsBit::GintstsIepint | SimOtgFsBit::GintstsOepint;
	EXPECT_EQ(sim.Peek(SimOtgFsRegister::Gintmsk), interruptMask);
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
	// The contract (USBDeviceAdapter.h, SetHighestEndpointNumber): the default ignores the call, so a value above the fixed table is
	// ignored and the call returns ok. OpenEndpoint still refuses such a number.
	EXPECT(adapter.SetHighestEndpointNumber(4) == ResultStatus::ok);
	EXPECT(adapter.SetHighestEndpointNumber(9) == ResultStatus::ok);
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	EXPECT(adapter.SetHighestEndpointNumber(1) == ResultStatus::busy);
}


// A family with a smaller FIFO RAM, so that the allocator can run out of room. The hooks are those of the model.
struct SimOtgSmallFifoFamily : SimOtgFsFamily {
	static constexpr uint16 FifoWords = 112;
};


class SimOtgSmallFifoAdapter : public USBDwc2<SimOtgSmallFifoFamily> {
public:
	SimOtgSmallFifoAdapter() : USBDwc2(SimOtgFsController::RegisterBase) { }
};


constexpr uint8 InAddress(uint8 number) {
	return static_cast<uint8>(0x80 | number);
}


constexpr uint8 OutAddress(uint8 number) {
	return number;
}


USBDeviceAdapter::EndpointConfig BulkConfig(uint8 address, uint16 size) {
	USBDeviceAdapter::EndpointConfig config;
	config.address = address;
	config.type = USBEndpointType::Bulk;
	config.maxPacketSize = size;
	return config;
}


// Arms an IN endpoint by hand, as the port does for a transfer: the size, then the enable with the NAK cleared.
void ArmInByHand(SimOtgFsController& sim, uint32 number, uint32 length) {
	sim.WriteRegister(SimOtgFsRegister::InBase + number * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Tsiz, length | (1U << SimOtgFsBit::TsizPktcntShift));
	const uint32 ctl = SimOtgFsRegister::InBase + number * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Ctl;
	sim.WriteRegister(ctl, sim.Peek(ctl) | SimOtgFsBit::EpEpena | SimOtgFsBit::EpCnak);
}


void ArmOutByHand(SimOtgFsController& sim, uint32 number, uint32 length) {
	sim.WriteRegister(SimOtgFsRegister::OutBase + number * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Tsiz, length | (1U << SimOtgFsBit::TsizPktcntShift));
	const uint32 ctl = SimOtgFsRegister::OutBase + number * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Ctl;
	sim.WriteRegister(ctl, sim.Peek(ctl) | SimOtgFsBit::EpEpena | SimOtgFsBit::EpCnak);
}


uint32 InCtlOf(uint32 number) {
	return SimOtgFsRegister::InBase + number * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Ctl;
}


uint32 InTsizOf(uint32 number) {
	return SimOtgFsRegister::InBase + number * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Tsiz;
}


uint32 OutTsizOf(uint32 number) {
	return SimOtgFsRegister::OutBase + number * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Tsiz;
}


uint32 OutCtlOf(uint32 number) {
	return SimOtgFsRegister::OutBase + number * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Ctl;
}


void TestFifoLayoutAtInitialization() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	SimOtgFsAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT_EQ(sim.Peek(SimOtgFsRegister::Grxfsiz), 64);
	EXPECT_EQ(sim.Peek(SimOtgFsRegister::Dieptxf0), (16U << 16) | 64U);
	for (uint32 n = 0; n < 4; n++) {
		EXPECT(sim.Peek(OutCtlOf(n)) & SimOtgFsBit::EpNaksts);
	}
	EXPECT_EQ(sim.errorCount, 0);
}


void TestFifoFirstFitAndReuse() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	SimOtgFsAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 64)) == ResultStatus::ok);
	EXPECT_EQ(sim.Peek(SimOtgFsRegister::Dieptxf1), (32U << 16) | 80U);
	USBDeviceAdapter::EndpointConfig interrupt;
	interrupt.address = InAddress(2);
	interrupt.type = USBEndpointType::Interrupt;
	interrupt.maxPacketSize = 16;
	EXPECT(adapter.OpenEndpoint(interrupt) == ResultStatus::ok);
	EXPECT_EQ(sim.Peek(SimOtgFsRegister::Dieptxf1 + 4), (4U << 16) | 112U);
	EXPECT(adapter.CloseEndpoint(InAddress(1)) == ResultStatus::ok);
	// The initialization flushed every TX FIFO once; the close flushes this one again.
	EXPECT_EQ(sim.txFlushCount[1], 2);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(3), 64)) == ResultStatus::ok);
	EXPECT_EQ(sim.Peek(SimOtgFsRegister::Dieptxf1 + 8), (32U << 16) | 80U);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestFifoOutOfMemoryChangesNothing() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	SimOtgSmallFifoAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 64)) == ResultStatus::ok);
	const uint32 before = sim.Peek(SimOtgFsRegister::Dieptxf1 + 4);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(2), 64)) == ResultStatus::outOfMemory);
	EXPECT_EQ(sim.Peek(SimOtgFsRegister::Dieptxf1 + 4), before);
	EXPECT((sim.Peek(InCtlOf(2)) & SimOtgFsBit::EpUsbaep) == 0);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestOpenRules() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	SimOtgFsAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkConfig(OutAddress(0), 64)) == ResultStatus::invalidParameter);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(4), 64)) == ResultStatus::invalidParameter);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 65)) == ResultStatus::invalidParameter);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 0)) == ResultStatus::invalidParameter);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 24)) == ResultStatus::invalidParameter);
	USBDeviceAdapter::EndpointConfig control;
	control.address = InAddress(1);
	control.type = USBEndpointType::Control;
	EXPECT(adapter.OpenEndpoint(control) == ResultStatus::invalidParameter);
	USBDeviceAdapter::EndpointConfig iso;
	iso.address = InAddress(1);
	iso.type = USBEndpointType::Isochronous;
	iso.maxPacketSize = 64;
	EXPECT(adapter.OpenEndpoint(iso) == ResultStatus::notSupported);
	USBDeviceAdapter::EndpointConfig doubled = BulkConfig(InAddress(1), 64);
	doubled.doubleBuffer = true;
	EXPECT(adapter.OpenEndpoint(doubled) == ResultStatus::notSupported);
	EXPECT((sim.Peek(InCtlOf(1)) & SimOtgFsBit::EpUsbaep) == 0);
	USBDeviceAdapter::EndpointConfig interruptDoubled;
	interruptDoubled.address = InAddress(1);
	interruptDoubled.type = USBEndpointType::Interrupt;
	interruptDoubled.maxPacketSize = 16;
	interruptDoubled.doubleBuffer = true;
	EXPECT(adapter.OpenEndpoint(interruptDoubled) == ResultStatus::invalidParameter);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestCloseUnarmedInFlushesAndReleasesAtTheCall() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	SimOtgFsAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 64)) == ResultStatus::ok);
	EXPECT(adapter.CloseEndpoint(InAddress(1)) == ResultStatus::ok);
	// The initialization flushed every TX FIFO once; the close flushes this one again.
	EXPECT_EQ(sim.txFlushCount[1], 2);
	EXPECT((sim.Peek(InCtlOf(1)) & SimOtgFsBit::EpEpdis) == 0);
	EXPECT_EQ(sim.errorCount, 0);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(2), 64)) == ResultStatus::ok);
	EXPECT_EQ(sim.Peek(SimOtgFsRegister::Dieptxf1 + 4), (32U << 16) | 80U);
	EXPECT(adapter.CloseEndpoint(InAddress(3)) == ResultStatus::notExist);
	EXPECT(adapter.CloseEndpoint(InAddress(0)) == ResultStatus::invalidParameter);
	EXPECT(adapter.CloseEndpoint(InAddress(2)) == ResultStatus::ok);
	EXPECT(adapter.CloseEndpoint(InAddress(2)) == ResultStatus::notExist);
}


void TestCloseArmedInCompletesAtEpdisd() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	ResetCounts();
	SimOtgFsAdapter adapter;
	BindEvents(adapter);
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 64)) == ResultStatus::ok);
	ArmInByHand(sim, 1, 64);
	EXPECT(adapter.CloseEndpoint(InAddress(1)) == ResultStatus::ok);
	EXPECT(sim.Peek(InCtlOf(1)) & SimOtgFsBit::EpEpdis);
	EXPECT(sim.Peek(InCtlOf(1)) & SimOtgFsBit::EpEpena);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(2), 64)) == ResultStatus::ok);
	EXPECT_EQ(sim.Peek(SimOtgFsRegister::Dieptxf1 + 4), (32U << 16) | 112U);
	EXPECT(adapter.CloseEndpoint(InAddress(2)) == ResultStatus::ok);

	sim.HostIn(1);
	ServeInterrupts(adapter);
	EXPECT((sim.Peek(InCtlOf(1)) & (SimOtgFsBit::EpEpena | SimOtgFsBit::EpEpdis)) == 0);
	EXPECT_EQ(sim.PeekFifoWords(1), 0);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(3), 64)) == ResultStatus::ok);
	EXPECT_EQ(sim.Peek(SimOtgFsRegister::Dieptxf1 + 8), (32U << 16) | 80U);
	EXPECT_EQ(sim.errorCount, 0);
	EXPECT_EQ(errorCount, 0);
}


void TestCloseArmedOutUsesGlobalNakAndCompletesAtEpdisd() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	SimOtgFsAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkConfig(OutAddress(1), 64)) == ResultStatus::ok);
	ArmOutByHand(sim, 1, 64);
	EXPECT(adapter.CloseEndpoint(OutAddress(1)) == ResultStatus::ok);
	EXPECT(sim.Peek(SimOtgFsRegister::Dctl) & SimOtgFsBit::DctlGonsts);
	sim.HostGlobalNakEffective();
	ServeInterrupts(adapter);
	EXPECT(sim.Peek(OutCtlOf(1)) & SimOtgFsBit::EpEpdis);
	EXPECT(sim.HostOut(1, std::span<const uint8>{}) == SimOtgHandshake::None);
	ServeInterrupts(adapter);
	EXPECT((sim.Peek(OutCtlOf(1)) & (SimOtgFsBit::EpEpena | SimOtgFsBit::EpEpdis)) == 0);
	EXPECT((sim.Peek(OutCtlOf(1)) & SimOtgFsBit::EpUsbaep) == 0);
	EXPECT((sim.Peek(SimOtgFsRegister::Dctl) & SimOtgFsBit::DctlGonsts) == 0);
	EXPECT(adapter.CloseEndpoint(OutAddress(1)) == ResultStatus::notExist);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestBusResetClosesEndpointsButNotEp0() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	SimOtgFsAdapter adapter;
	BindEvents(adapter);
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 64)) == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkConfig(OutAddress(1), 64)) == ResultStatus::ok);
	sim.HostBusReset();
	ServeInterrupts(adapter);
	EXPECT(adapter.CloseEndpoint(InAddress(1)) == ResultStatus::notExist);
	EXPECT(adapter.CloseEndpoint(OutAddress(1)) == ResultStatus::notExist);
	EXPECT(sim.Peek(SimOtgFsRegister::InBase + SimOtgFsRegister::Ctl) & SimOtgFsBit::EpUsbaep);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestOpenEndpointBlocksHighestEndpointNumberChange() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	SimOtgFsAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 64)) == ResultStatus::ok);
	EXPECT(adapter.SetHighestEndpointNumber(3) == ResultStatus::busy);
	EXPECT(adapter.CloseEndpoint(InAddress(1)) == ResultStatus::ok);
	EXPECT(adapter.SetHighestEndpointNumber(3) == ResultStatus::ok);
}


void TestCloseAllEndpointsKeepsEp0() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	SimOtgFsAdapter adapter;
	BindEvents(adapter);
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	sim.HostBusReset();
	ServeInterrupts(adapter);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 64)) == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkConfig(OutAddress(2), 64)) == ResultStatus::ok);
	adapter.CloseAllEndpoints();
	EXPECT(adapter.CloseEndpoint(InAddress(1)) == ResultStatus::notExist);
	EXPECT(adapter.CloseEndpoint(OutAddress(2)) == ResultStatus::notExist);
	EXPECT(sim.Peek(SimOtgFsRegister::InBase + SimOtgFsRegister::Ctl) & SimOtgFsBit::EpUsbaep);
	EXPECT_EQ(sim.errorCount, 0);
}


// The events of the control pipe in the order the port raised them: 1 a transfer completion, 2 a SETUP, 3 an error.
struct LoggedEvent {
	uint32 kind;
	uint32 address;
	uint32 value;
};


std::vector<LoggedEvent> events;
USBSetupBytes lastSetup;
uint32 setupCount = 0;
uint32 statusDeviceAddress = 0xFFFF;


void OnTransferCompleteLogged(uint8 address, uint32 byteCount) {
	events.push_back(LoggedEvent{1, address, byteCount});
	if (address == 0x80) {
		statusDeviceAddress = (SimOtgFsController::Current().Peek(SimOtgFsRegister::Dcfg) & SimOtgFsBit::DcfgDad) >> 4;
	}
}


void OnSetupLogged(const USBSetupBytes& setup) {
	events.push_back(LoggedEvent{2, setup.bytes[1], 0});
	lastSetup = setup;
	setupCount++;
}


void OnErrorLogged(USBDeviceAdapter::Error error) {
	events.push_back(LoggedEvent{3, 0, static_cast<uint32>(error)});
	errorCount++;
	lastError = error;
}


void BindControlEvents(SimOtgFsAdapter& adapter) {
	adapter.onTransferComplete = Callback::Delegate<void(uint8, uint32)>::Bind<&OnTransferCompleteLogged>();
	adapter.onSetup = Callback::Delegate<void(const USBSetupBytes&)>::Bind<&OnSetupLogged>();
	adapter.onError = Callback::Delegate<void(USBDeviceAdapter::Error)>::Bind<&OnErrorLogged>();
	adapter.onBusReset = Callback::Delegate<void(USBSpeed)>::Bind<&OnBusResetFree>();
}


// A connected port with endpoint 0 open, after a bus reset served by the port.
void StartControlPipe(SimOtgFsAdapter& adapter, SimOtgFsController& sim) {
	sim.Reset();
	events.clear();
	setupCount = 0;
	statusDeviceAddress = 0xFFFF;
	ResetCounts();
	BindControlEvents(adapter);
	adapter.SetParameters(USBDeviceAdapter::Parameters{});
	adapter.Connect();
	sim.HostBusReset();
	ServeInterrupts(adapter);
}


const std::array<uint8, 8> GetDescriptorSetup = {0x80, 0x06, 0x00, 0x01, 0x00, 0x00, 0x12, 0x00};


uint32 CountEvents(uint32 kind) {
	uint32 count = 0;
	for (const LoggedEvent& event : events) {
		if (event.kind == kind) {
			count++;
		}
	}

	return count;
}


// RM0383, "Control OUT" (RM 44545): the core receives a SETUP irrespective of EPENA and NAK. The HAL's slave-mode USB_EP0_OutStart writes
// DOEPTSIZ0 (24 bytes, one packet, STUPCNT 3) and sets EPENA only in its DMA branch, so the port leaves endpoint 0 OUT disabled.
void TestSetupDeliversTheBytesWithEp0OutDisabled() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartControlPipe(adapter, sim);
	EXPECT((sim.Peek(OutCtlOf(0)) & SimOtgFsBit::EpEpena) == 0);
	EXPECT(sim.HostSetup(GetDescriptorSetup) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(setupCount, 1);
	EXPECT(lastSetup.bytes[1] == 0x06 && lastSetup.bytes[6] == 0x12);
	EXPECT_EQ((sim.Peek(OutTsizOf(0)) >> SimOtgFsBit::TsizStupcntShift) & SimOtgFsBit::TsizStupcntMask, 3);
	EXPECT_EQ(sim.Peek(OutTsizOf(0)) & SimOtgFsBit::TsizXfrsizMask, 24);
	EXPECT_EQ((sim.Peek(OutTsizOf(0)) >> SimOtgFsBit::TsizPktcntShift) & SimOtgFsBit::TsizPktcntMask, 1);
	EXPECT_EQ(sim.errorCount, 0);
	EXPECT_EQ(errorCount, 0);
}


void TestSetupReportsCompletionsFinishedBeforeIt() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartControlPipe(adapter, sim);
	const std::array<uint8, 64> data = {};
	EXPECT(adapter.StartInTransfer(0x80, data, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	EXPECT(sim.HostSetup(GetDescriptorSetup) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(events.size(), 2);
	EXPECT(events.size() == 2 && events[0].kind == 1 && events[0].address == 0x80 && events[0].value == 64);
	EXPECT(events.size() == 2 && events[1].kind == 2);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestSetupAbandonsAnInTransferWithoutEvent() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartControlPipe(adapter, sim);
	const std::array<uint8, 100> data = {};
	EXPECT(adapter.StartInTransfer(0x80, data, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	EXPECT(sim.HostSetup(GetDescriptorSetup) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(CountEvents(1), 0);
	EXPECT_EQ(CountEvents(2), 1);
	EXPECT_EQ(sim.PeekFifoWords(0), 0);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestControlInDataStageTakesTwoSegments() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartControlPipe(adapter, sim);
	std::array<uint8, 100> data = {};
	for (uint32 i = 0; i < data.size(); i++) {
		data[i] = static_cast<uint8>(i);
	}

	EXPECT(adapter.StartInTransfer(0x80, data, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(CountEvents(1), 0);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(CountEvents(1), 1);
	EXPECT(events.size() == 1 && events[0].value == 100);
	EXPECT(sim.hostReceived[0].size() == 100 && sim.hostReceived[0][99] == 99);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestControlStatusStageIsAZeroLengthPacket() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartControlPipe(adapter, sim);
	EXPECT(adapter.StartInTransfer(0x80, std::span<const uint8>{}, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(sim.hostReceived[0].empty());
	EXPECT(events.size() == 1 && events[0].kind == 1 && events[0].value == 0);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestControlInWholePacketsSendTheZeroLengthPacketWhenAsked() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartControlPipe(adapter, sim);
	const std::array<uint8, 64> data = {};
	EXPECT(adapter.StartInTransfer(0x80, data, true) == ResultStatus::ok);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(CountEvents(1), 0);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(events.size() == 1 && events[0].value == 64);
	EXPECT_EQ(sim.hostReceived[0].size(), 64);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestControlOutDataStageTakesTwoSegments() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartControlPipe(adapter, sim);
	std::array<uint8, 100> buffer = {};
	EXPECT(adapter.StartOutTransfer(0x00, buffer) == ResultStatus::ok);
	std::vector<uint8> first(64, 0x5A);
	std::vector<uint8> second(36, 0x6B);
	EXPECT(sim.HostOut(0, first) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(CountEvents(1), 0);
	EXPECT(sim.HostOut(0, second) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(events.size() == 1 && events[0].kind == 1 && events[0].address == 0x00 && events[0].value == 100);
	EXPECT(buffer[0] == 0x5A && buffer[63] == 0x5A && buffer[64] == 0x6B && buffer[99] == 0x6B);
	EXPECT_EQ(sim.errorCount, 0);
	EXPECT_EQ(errorCount, 0);
}


void TestControlOutOverflowReportsDataOverrunAndTheStoredBytes() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartControlPipe(adapter, sim);
	std::array<uint8, 100> buffer = {};
	EXPECT(adapter.StartOutTransfer(0x00, buffer) == ResultStatus::ok);
	std::vector<uint8> packet(64, 0x11);
	EXPECT(sim.HostOut(0, packet) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(sim.HostOut(0, packet) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(errorCount, 1);
	EXPECT(lastError == USBDeviceAdapter::Error::DataOverrun);
	EXPECT(events.size() == 2 && events[0].kind == 3 && events[1].kind == 1 && events[1].value == 64);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestZeroLengthOutBufferAcceptsOnlyAZeroLengthPacket() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartControlPipe(adapter, sim);
	EXPECT(adapter.StartOutTransfer(0x00, std::span<uint8>{}) == ResultStatus::ok);
	EXPECT(sim.HostOut(0, std::span<const uint8>{}) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(events.size() == 1 && events[0].kind == 1 && events[0].value == 0);
	EXPECT_EQ(errorCount, 0);
}


void TestSetAddressTakesEffectAtTheStatusCompletion() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartControlPipe(adapter, sim);
	EXPECT(adapter.SetAddress(9) == ResultStatus::ok);
	EXPECT_EQ((sim.Peek(SimOtgFsRegister::Dcfg) & SimOtgFsBit::DcfgDad) >> 4, 9);
	EXPECT_EQ(sim.MatchedAddress(), 0);
	EXPECT(adapter.StartInTransfer(0x80, std::span<const uint8>{}, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(statusDeviceAddress, 9);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestSetupDiscardsThePendingAddress() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartControlPipe(adapter, sim);
	EXPECT(adapter.SetAddress(9) == ResultStatus::ok);
	EXPECT(sim.HostSetup(GetDescriptorSetup) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(adapter.StartInTransfer(0x80, std::span<const uint8>{}, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(statusDeviceAddress, 0);
}


// RM0383, "Endpoint initialization on SetAddress command": DCFG is programmed with the address when the SET_ADDRESS request arrives,
// and the core answers at the old address until the status stage completes (observed on an STM32F411: the port wrote DAD
// after the status completion, and the device never answered at the new address).
void TestSetAddressWritesDadAtTheCallAndLatchesAtStatus() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartControlPipe(adapter, sim);
	EXPECT(adapter.SetAddress(9) == ResultStatus::ok);
	EXPECT_EQ((sim.Peek(SimOtgFsRegister::Dcfg) & SimOtgFsBit::DcfgDad) >> 4, 9);
	EXPECT_EQ(sim.MatchedAddress(), 0);
	EXPECT(adapter.StartInTransfer(0x80, std::span<const uint8>{}, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(sim.MatchedAddress(), 9);
	EXPECT_EQ(sim.errorCount, 0);
}


// A SETUP before the status stage restores the committed address (the core still answers at it), and discards the pending one.
void TestSetupBeforeStatusRestoresTheCommittedAddress() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartControlPipe(adapter, sim);
	EXPECT(adapter.SetAddress(9) == ResultStatus::ok);
	EXPECT(sim.HostSetup(GetDescriptorSetup) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ((sim.Peek(SimOtgFsRegister::Dcfg) & SimOtgFsBit::DcfgDad) >> 4, 0);
	EXPECT_EQ(sim.MatchedAddress(), 0);
	EXPECT(adapter.StartInTransfer(0x80, std::span<const uint8>{}, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(sim.MatchedAddress(), 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// The host sends the SET_ADDRESS status stage to the old address, and its later tokens to the new one. A token to the other address is
// ignored. A port that wrote DAD at the wrong time would answer the status stage at the wrong address, or leave the new one unanswered.
void TestTokensFollowTheAddressOfTheStatusStage() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartControlPipe(adapter, sim);
	EXPECT(adapter.SetAddress(9) == ResultStatus::ok);
	EXPECT(adapter.StartInTransfer(0x80, std::span<const uint8>{}, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(sim.MatchedAddress(), 9);

	sim.SetHostAddress(9);
	const std::array<uint8, 8> data = {1, 2, 3, 4, 5, 6, 7, 8};
	EXPECT(adapter.StartInTransfer(0x80, data, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(events.size() == 2 && events[1].kind == 1 && events[1].value == 8);

	sim.SetHostAddress(0);
	EXPECT(adapter.StartInTransfer(0x80, data, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::None);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestSetAddressAboveRangeIsInvalid() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	SimOtgFsAdapter adapter;
	EXPECT(adapter.SetAddress(128) == ResultStatus::invalidParameter);
}


void TestFourthBackToBackSetupIsB2bstup() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartControlPipe(adapter, sim);
	for (uint32 i = 0; i < 4; i++) {
		EXPECT(sim.HostSetup(GetDescriptorSetup) == SimOtgHandshake::Ack);
	}
	ServeInterrupts(adapter);
	EXPECT_EQ(setupCount, 4);
	EXPECT_EQ(CountEvents(3), 1);
	EXPECT(lastError == USBDeviceAdapter::Error::Unknown);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestEp0StallAbandonsTheTransfer() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartControlPipe(adapter, sim);
	const std::array<uint8, 64> data = {};
	EXPECT(adapter.StartInTransfer(0x80, data, false) == ResultStatus::ok);
	EXPECT(adapter.Stall(0x80) == ResultStatus::ok);
	EXPECT(sim.Peek(InCtlOf(0)) & SimOtgFsBit::EpStall);
	EXPECT(sim.Peek(OutCtlOf(0)) & SimOtgFsBit::EpStall);
	// The armed IN is disabled first (the transfer-stop sequence): its disable completes at the next token, and the FIFO is flushed then.
	EXPECT(sim.HostIn(0) == SimOtgHandshake::None);
	ServeInterrupts(adapter);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Stall);
	EXPECT_EQ(CountEvents(1), 0);
	EXPECT_EQ(sim.PeekFifoWords(0), 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// Opens a bulk or interrupt endpoint of the given address, for the transfer cases.
void OpenEndpointOf(SimOtgFsAdapter& adapter, uint8 address, USBEndpointType type, uint16 size) {
	USBDeviceAdapter::EndpointConfig config;
	config.address = address;
	config.type = type;
	config.maxPacketSize = size;
	adapter.OpenEndpoint(config);
}


// A connected port with the bus reset served, for the endpoint transfer cases.
void StartDevice(SimOtgFsAdapter& adapter, SimOtgFsController& sim) {
	sim.Reset();
	events.clear();
	ResetCounts();
	BindControlEvents(adapter);
	adapter.SetParameters(USBDeviceAdapter::Parameters{});
	adapter.Connect();
	sim.HostBusReset();
	ServeInterrupts(adapter);
}


std::vector<uint8> PatternOf(uint32 length) {
	std::vector<uint8> data(length, 0);
	for (uint32 i = 0; i < length; i++) {
		data[i] = static_cast<uint8>(i * 7 + 3);
	}

	return data;
}


void TestBulkOutArmsOnePacketPerBufferPacket() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, OutAddress(1), USBEndpointType::Bulk, 64);
	std::array<uint8, 128> buffer = {};
	EXPECT(adapter.StartOutTransfer(OutAddress(1), buffer) == ResultStatus::ok);
	EXPECT_EQ((sim.Peek(OutTsizOf(1)) >> SimOtgFsBit::TsizPktcntShift) & SimOtgFsBit::TsizPktcntMask, 2);
	EXPECT_EQ(sim.Peek(OutTsizOf(1)) & SimOtgFsBit::TsizXfrsizMask, 128);
	const std::vector<uint8> first(64, 0x21);
	const std::vector<uint8> second(64, 0x22);
	EXPECT(sim.HostOut(1, first) == SimOtgHandshake::Ack);
	EXPECT(sim.HostOut(1, second) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(events.size() == 1 && events[0].kind == 1 && events[0].address == 1 && events[0].value == 128);
	EXPECT(buffer[0] == 0x21 && buffer[64] == 0x22);
	EXPECT_EQ(errorCount, 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// A one-packet OUT transfer takes every length from 1 to 64 whole, and its buffer holds the bytes the host sent. The receive FIFO is read
// by 32-bit words, so the lengths that are not a multiple of 4 end on a partial word, and the bytes past the length must not reach the buffer.
void TestBulkOutPacketsOfEveryLength() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	for (uint32 length = 1; length <= 64; length++) {
		SimOtgFsAdapter adapter;
		StartDevice(adapter, sim);
		OpenEndpointOf(adapter, OutAddress(1), USBEndpointType::Bulk, 64);
		std::array<uint8, 64> buffer = {};
		EXPECT(adapter.StartOutTransfer(OutAddress(1), buffer) == ResultStatus::ok);
		const std::vector<uint8> packet = PatternOf(length);
		EXPECT(sim.HostOut(1, packet) == SimOtgHandshake::Ack);
		ServeInterrupts(adapter);
		EXPECT(events.size() == 1 && events[0].kind == 1 && events[0].address == 1 && events[0].value == length);
		for (uint32 index = 0; index < length; index++) {
			EXPECT(buffer[index] == packet[index]);
		}
		for (uint32 index = length; index < buffer.size(); index++) {
			EXPECT(buffer[index] == 0);
		}
		EXPECT_EQ(errorCount, 0);
		EXPECT_EQ(sim.errorCount, 0);
	}
}


void TestBulkOutOverflowOfANonMultipleBuffer() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, OutAddress(1), USBEndpointType::Bulk, 64);
	std::array<uint8, 100> buffer = {};
	EXPECT(adapter.StartOutTransfer(OutAddress(1), buffer) == ResultStatus::ok);
	EXPECT_EQ((sim.Peek(OutTsizOf(1)) >> SimOtgFsBit::TsizPktcntShift) & SimOtgFsBit::TsizPktcntMask, 2);
	const std::vector<uint8> packet(64, 0x31);
	EXPECT(sim.HostOut(1, packet) == SimOtgHandshake::Ack);
	EXPECT(sim.HostOut(1, packet) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(errorCount, 1);
	EXPECT(lastError == USBDeviceAdapter::Error::DataOverrun);
	EXPECT(events.size() == 2 && events[0].kind == 3 && events[1].kind == 1 && events[1].value == 64);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestBulkOutEmptyBufferAcceptsOnlyAZeroLengthPacket() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, OutAddress(2), USBEndpointType::Bulk, 64);
	EXPECT(adapter.StartOutTransfer(OutAddress(2), std::span<uint8>{}) == ResultStatus::ok);
	EXPECT_EQ((sim.Peek(OutTsizOf(2)) >> SimOtgFsBit::TsizPktcntShift) & SimOtgFsBit::TsizPktcntMask, 1);
	const std::vector<uint8> packet(8, 0x41);
	EXPECT(sim.HostOut(2, packet) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(errorCount, 1);
	EXPECT(lastError == USBDeviceAdapter::Error::DataOverrun);
	EXPECT(events.size() == 2 && events[1].kind == 1 && events[1].value == 0);
	EXPECT_EQ(sim.errorCount, 0);

	EXPECT(adapter.StartOutTransfer(OutAddress(2), std::span<uint8>{}) == ResultStatus::ok);
	EXPECT(sim.HostOut(2, std::span<const uint8>{}) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(errorCount, 1);
	EXPECT(events.size() == 3 && events[2].kind == 1 && events[2].value == 0);
}


void TestBulkInTransferLargerThanTheFifoIsFedFromTxfe() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, InAddress(1), USBEndpointType::Bulk, 64);
	const std::vector<uint8> data = PatternOf(200);
	EXPECT(adapter.StartInTransfer(InAddress(1), data, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(CountEvents(1), 0);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(events.size() == 1 && events[0].kind == 1 && events[0].address == 0x81 && events[0].value == 200);
	EXPECT(sim.hostReceived[1] == data);
	EXPECT_EQ(sim.errorCount, 0);
	EXPECT_EQ(errorCount, 0);
}


void TestBulkInWholePacketsWithAZeroLengthPacket() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, InAddress(1), USBEndpointType::Bulk, 64);
	const std::vector<uint8> data = PatternOf(128);
	EXPECT(adapter.StartInTransfer(InAddress(1), data, true) == ResultStatus::ok);
	// The arm counts the data packets only. The zero-length packet is armed on its own once the data has completed (RM0383, IN data
	// transfers: a count with no data sends nothing).
	EXPECT_EQ((sim.Peek(InTsizOf(1)) >> SimOtgFsBit::TsizPktcntShift) & SimOtgFsBit::TsizPktcntMask, 2);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Ack);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(CountEvents(1), 0);
	EXPECT_EQ(sim.Peek(InTsizOf(1)) & SimOtgFsBit::TsizXfrsizMask, 0);
	EXPECT_EQ((sim.Peek(InTsizOf(1)) >> SimOtgFsBit::TsizPktcntShift) & SimOtgFsBit::TsizPktcntMask, 1);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(events.size() == 1 && events[0].value == 128);
	EXPECT(sim.hostReceived[1] == data);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestBulkInEmptySpanSendsOneZeroLengthPacket() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, InAddress(2), USBEndpointType::Bulk, 64);
	EXPECT(adapter.StartInTransfer(InAddress(2), std::span<const uint8>{}, true) == ResultStatus::ok);
	EXPECT(sim.HostIn(2) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(sim.hostReceived[2].empty());
	EXPECT(events.size() == 1 && events[0].address == 0x82 && events[0].value == 0);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestInterruptInUsesItsOwnPacketSize() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, InAddress(3), USBEndpointType::Interrupt, 16);
	const std::vector<uint8> data = PatternOf(40);
	EXPECT(adapter.StartInTransfer(InAddress(3), data, false) == ResultStatus::ok);
	EXPECT_EQ((sim.Peek(InTsizOf(3)) >> SimOtgFsBit::TsizPktcntShift) & SimOtgFsBit::TsizPktcntMask, 3);
	EXPECT(sim.HostIn(3) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(sim.HostIn(3) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(sim.HostIn(3) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(events.size() == 1 && events[0].value == 40);
	EXPECT(sim.hostReceived[3] == data);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestBulkTransferRefusalsAndBusy() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, InAddress(1), USBEndpointType::Bulk, 64);
	OpenEndpointOf(adapter, OutAddress(1), USBEndpointType::Bulk, 64);
	const std::vector<uint8> data(64, 0x51);
	EXPECT(adapter.StartInTransfer(OutAddress(1), data, false) == ResultStatus::invalidParameter);
	EXPECT(adapter.StartOutTransfer(InAddress(1), std::span<uint8>{}) == ResultStatus::invalidParameter);
	EXPECT(adapter.StartInTransfer(InAddress(2), data, false) == ResultStatus::notExist);
	EXPECT(adapter.StartInTransfer(InAddress(1), data, false) == ResultStatus::ok);
	EXPECT(adapter.StartInTransfer(InAddress(1), data, false) == ResultStatus::busy);
	adapter.Disconnect();
	std::array<uint8, 8> buffer = {};
	EXPECT(adapter.StartOutTransfer(OutAddress(1), buffer) == ResultStatus::notReady);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestStallOfIdleInEndpointAnswersStallUntilCleared() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, InAddress(1), USBEndpointType::Bulk, 64);
	const std::vector<uint8> data(64, 0x61);
	EXPECT(adapter.StartInTransfer(InAddress(1), data, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(sim.ToggleOf(1), 1);
	EXPECT(adapter.Stall(InAddress(1)) == ResultStatus::ok);
	EXPECT(adapter.IsStalled(InAddress(1)));
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Stall);
	EXPECT(adapter.ClearStall(InAddress(1)) == ResultStatus::ok);
	EXPECT(!adapter.IsStalled(InAddress(1)));
	EXPECT_EQ(sim.ToggleOf(1), 0);
	EXPECT(adapter.StartInTransfer(InAddress(1), data, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(events.size() == 2 && events[1].kind == 1 && events[1].value == 64);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestStallOfArmedInEndpointAbandonsWithoutEvent() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, InAddress(1), USBEndpointType::Bulk, 64);
	const std::vector<uint8> data(128, 0x62);
	EXPECT(adapter.StartInTransfer(InAddress(1), data, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(adapter.Stall(InAddress(1)) == ResultStatus::ok);
	EXPECT(adapter.IsStalled(InAddress(1)));
	EXPECT(adapter.StartInTransfer(InAddress(1), data, false) == ResultStatus::busy);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::None);
	ServeInterrupts(adapter);
	EXPECT(sim.Peek(InCtlOf(1)) & SimOtgFsBit::EpStall);
	EXPECT((sim.Peek(InCtlOf(1)) & SimOtgFsBit::EpEpena) == 0);
	EXPECT_EQ(sim.PeekFifoWords(1), 0);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Stall);
	EXPECT_EQ(CountEvents(1), 0);
	EXPECT(adapter.IsStalled(InAddress(1)));
	EXPECT(adapter.ClearStall(InAddress(1)) == ResultStatus::ok);
	const std::vector<uint8> again(64, 0x63);
	EXPECT(adapter.StartInTransfer(InAddress(1), again, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(events.size() == 1 && events[0].kind == 1 && events[0].address == 0x81 && events[0].value == 64);
	EXPECT_EQ(sim.errorCount, 0);
	EXPECT_EQ(errorCount, 0);
}


void TestStallOfArmedOutEndpointUsesTheGlobalNak() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, OutAddress(1), USBEndpointType::Bulk, 64);
	std::array<uint8, 128> buffer = {};
	EXPECT(adapter.StartOutTransfer(OutAddress(1), buffer) == ResultStatus::ok);
	const std::vector<uint8> packet(64, 0x71);
	EXPECT(sim.HostOut(1, packet) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(adapter.Stall(OutAddress(1)) == ResultStatus::ok);
	EXPECT(adapter.IsStalled(OutAddress(1)));
	EXPECT(sim.Peek(SimOtgFsRegister::Dctl) & SimOtgFsBit::DctlGonsts);
	sim.HostGlobalNakEffective();
	ServeInterrupts(adapter);
	EXPECT(sim.Peek(OutCtlOf(1)) & SimOtgFsBit::EpEpdis);
	EXPECT(sim.HostOut(1, packet) == SimOtgHandshake::None);
	ServeInterrupts(adapter);
	EXPECT(sim.Peek(OutCtlOf(1)) & SimOtgFsBit::EpStall);
	EXPECT((sim.Peek(SimOtgFsRegister::Dctl) & SimOtgFsBit::DctlGonsts) == 0);
	EXPECT(sim.HostOut(1, packet) == SimOtgHandshake::Stall);
	EXPECT_EQ(CountEvents(1), 0);
	EXPECT(adapter.ClearStall(OutAddress(1)) == ResultStatus::ok);
	EXPECT(!adapter.IsStalled(OutAddress(1)));
	std::array<uint8, 64> again = {};
	EXPECT(adapter.StartOutTransfer(OutAddress(1), again) == ResultStatus::ok);
	EXPECT(sim.HostOut(1, packet) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(events.size() == 1 && events[0].kind == 1 && events[0].address == 1 && events[0].value == 64);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestEp0HaltIsReportedAndCleared() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	EXPECT(adapter.Stall(0x80) == ResultStatus::ok);
	EXPECT(adapter.IsStalled(0x80));
	EXPECT(adapter.IsStalled(0x00));
	EXPECT(adapter.ClearStall(0x80) == ResultStatus::ok);
	EXPECT(!adapter.IsStalled(0x80));
	EXPECT(!adapter.IsStalled(0x00));
	EXPECT_EQ(sim.errorCount, 0);
}


void TestStallOfClosedEndpointIsNotExist() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	EXPECT(adapter.Stall(InAddress(2)) == ResultStatus::notExist);
	EXPECT(adapter.ClearStall(InAddress(2)) == ResultStatus::notExist);
	EXPECT(!adapter.IsStalled(InAddress(2)));
	EXPECT_EQ(sim.errorCount, 0);
}


uint32 suspendCount = 0;
uint32 resumeCount = 0;


void OnSuspendFree() {
	suspendCount++;
}


void OnResumeFree() {
	resumeCount++;
}


void BindPowerEvents(SimOtgFsAdapter& adapter) {
	adapter.onSuspend = Callback::Delegate<void()>::Bind<&OnSuspendFree>();
	adapter.onResume = Callback::Delegate<void()>::Bind<&OnResumeFree>();
}


void TestRemoteWakeupDrivesResumeForTenMilliseconds() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	BindPowerEvents(adapter);
	suspendCount = 0;
	resumeCount = 0;
	EXPECT(adapter.RemoteWakeup() == ResultStatus::notReady);
	sim.HostSuspend();
	ServeInterrupts(adapter);
	EXPECT_EQ(suspendCount, 1);
	System::tickLow = System::tickLow + 5;
	EXPECT(adapter.RemoteWakeup() == ResultStatus::ok);
	EXPECT(sim.Peek(SimOtgFsRegister::Dctl) & SimOtgFsBit::DctlRwusig);
	for (uint32 i = 0; i < 11; i++) {
		System::tickLow = System::tickLow + 1;
		adapter.TickHandler();
	}

	EXPECT((sim.Peek(SimOtgFsRegister::Dctl) & SimOtgFsBit::DctlRwusig) == 0);
	EXPECT_EQ(resumeCount, 1);
	EXPECT(adapter.RemoteWakeup() == ResultStatus::notReady);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestHostResumeCancelsADrivenResume() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	BindPowerEvents(adapter);
	resumeCount = 0;
	sim.HostSuspend();
	ServeInterrupts(adapter);
	System::tickLow = System::tickLow + 5;
	EXPECT(adapter.RemoteWakeup() == ResultStatus::ok);
	System::tickLow = System::tickLow + 2;
	sim.HostResume();
	ServeInterrupts(adapter);
	EXPECT_EQ(resumeCount, 1);
	EXPECT((sim.Peek(SimOtgFsRegister::Dctl) & SimOtgFsBit::DctlRwusig) == 0);
	for (uint32 i = 0; i < 15; i++) {
		System::tickLow = System::tickLow + 1;
		adapter.TickHandler();
	}

	EXPECT_EQ(resumeCount, 1);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestNoStartOfFrameWhileSuspended() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	startOfFrameCount = 0;
	SimOtgFsAdapter adapter;
	adapter.onStartOfFrame = Callback::Delegate<void(uint16)>::Bind<&OnStartOfFrameFree>();
	USBDeviceAdapter::Parameters parameters;
	parameters.startOfFrameEvents = true;
	adapter.SetParameters(parameters);
	sim.HostSuspend();
	ServeInterrupts(adapter);
	EXPECT(!sim.HostSof());
	ServeInterrupts(adapter);
	EXPECT_EQ(startOfFrameCount, 0);
	sim.HostResume();
	ServeInterrupts(adapter);
	EXPECT(sim.HostSof());
	ServeInterrupts(adapter);
	EXPECT_EQ(startOfFrameCount, 1);
	EXPECT_EQ(sim.errorCount, 0);
}


// A core whose register reads are fast against the tick: the tick moves once per 5000 accesses, so the 25 ms device mode wait takes
// 125000 reads. The wait is bounded by its time, not by its read count, so the initialization completes.
void TestSlowCoreDeviceModeWaitIsNotCappedByReadCount() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	sim.accessesPerTick = 5000;
	SimOtgFsAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(sim.Peek(SimOtgFsRegister::Gahbcfg) & SimOtgFsBit::GahbcfgGint);
	EXPECT_EQ(sim.errorCount, 0);
}


// The same core with a 6 ms core reset and 6 ms FIFO flushes, at 20000 register accesses per tick: each wait spans 120000 reads.
void TestSlowCoreResetAndFlushWaitsComplete() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	sim.accessesPerTick = 20000;
	sim.resetDelayMs = 6;
	sim.flushDelayMs = 6;
	SimOtgFsAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(sim.Peek(SimOtgFsRegister::Gahbcfg) & SimOtgFsBit::GahbcfgGint);
	EXPECT_EQ(sim.errorCount, 0);
}


// RM0383, "Generic non-periodic IN data transfers": DIEPTSIZ, then DIEPCTL with CNAK and EPENA, then the FIFO writes. The core delimits
// the FIFO packets by the DIEPTSIZ in force. Observed on an STM32F411: an endpoint 0 IN whose DIEPTSIZ0 was stale (0) never
// completed, and the same IN with DIEPTSIZ0 left at 18 completed.
void TestEp0InArmsBeforeItsFifoIsWritten() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartControlPipe(adapter, sim);
	sim.WriteRegister(InTsizOf(0), 18U | (1U << SimOtgFsBit::TsizPktcntShift));
	const std::vector<uint8> control = PatternOf(8);
	EXPECT(adapter.StartInTransfer(0x80, control, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(sim.hostReceived[0] == control);
	EXPECT(events.size() == 1 && events[0].kind == 1 && events[0].address == 0x80 && events[0].value == 8);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestBulkInArmsBeforeItsFifoIsWritten() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, InAddress(1), USBEndpointType::Bulk, 64);
	sim.WriteRegister(InTsizOf(1), 0);
	const std::vector<uint8> bulk = PatternOf(64);
	EXPECT(adapter.StartInTransfer(InAddress(1), bulk, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(sim.hostReceived[1] == bulk);
	EXPECT(events.size() == 1 && events[0].kind == 1 && events[0].value == 64);
	EXPECT_EQ(sim.errorCount, 0);
}


// RM0383 GINTSTS (GONAKEFF) and DCTL (CGONAK): the global OUT NAK effective flag stays set until the application clears the global NAK
// with CGONAK; a write to GINTSTS does not clear it.
void TestGonakeffStaysSetUntilCgonak() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, OutAddress(1), USBEndpointType::Bulk, 64);
	std::array<uint8, 64> buffer = {};
	EXPECT(adapter.StartOutTransfer(OutAddress(1), buffer) == ResultStatus::ok);
	EXPECT(adapter.CloseEndpoint(OutAddress(1)) == ResultStatus::ok);
	sim.HostGlobalNakEffective();
	ServeInterrupts(adapter);
	EXPECT(sim.Peek(SimOtgFsRegister::Gintsts) & SimOtgFsBit::GintstsGonakeff);
	EXPECT(sim.HostOut(1, std::span<const uint8>{}) == SimOtgHandshake::None);
	ServeInterrupts(adapter);
	EXPECT((sim.Peek(SimOtgFsRegister::Gintsts) & SimOtgFsBit::GintstsGonakeff) == 0);
	EXPECT((sim.Peek(SimOtgFsRegister::Dctl) & SimOtgFsBit::DctlGonsts) == 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// RM0383, "Global OUT NAK": OUT packets are accepted between SGONAK and GONAKEFF, so the armed transfer can end before the NAK is effective,
// which clears EPENA. The disable (EPDIS) is then not needed, and the endpoint is closed at GONAKEFF with CGONAK (RM0383, DOEPCTL.EPDIS:
// "the application must set this bit only if endpoint enable is already set").
void TestOutTransferEndingBeforeGlobalNakIsEffectiveEndsTheClose() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, OutAddress(1), USBEndpointType::Bulk, 64);
	std::array<uint8, 64> buffer = {};
	EXPECT(adapter.StartOutTransfer(OutAddress(1), buffer) == ResultStatus::ok);
	EXPECT(adapter.CloseEndpoint(OutAddress(1)) == ResultStatus::ok);
	const std::vector<uint8> packet(64, 0x91);
	EXPECT(sim.HostOut(1, packet) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	sim.HostGlobalNakEffective();
	ServeInterrupts(adapter);
	EXPECT((sim.Peek(SimOtgFsRegister::Dctl) & SimOtgFsBit::DctlGonsts) == 0);
	EXPECT((sim.Peek(SimOtgFsRegister::Gintsts) & SimOtgFsBit::GintstsGonakeff) == 0);
	EXPECT(adapter.OpenEndpoint(BulkConfig(OutAddress(1), 64)) == ResultStatus::ok);
	EXPECT_EQ(CountEvents(1), 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// RM0383, DCTL.SGONAK: the application does not set the bit again while the global OUT NAK is pending or effective. Two armed OUT endpoints
// closed one after the other request the NAK once.
void TestSecondOutCloseDoesNotRequestTheGlobalNakAgain() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, OutAddress(1), USBEndpointType::Bulk, 64);
	OpenEndpointOf(adapter, OutAddress(2), USBEndpointType::Bulk, 64);
	std::array<uint8, 64> first = {};
	std::array<uint8, 64> second = {};
	EXPECT(adapter.StartOutTransfer(OutAddress(1), first) == ResultStatus::ok);
	EXPECT(adapter.StartOutTransfer(OutAddress(2), second) == ResultStatus::ok);
	EXPECT(adapter.CloseEndpoint(OutAddress(1)) == ResultStatus::ok);
	EXPECT(adapter.CloseEndpoint(OutAddress(2)) == ResultStatus::ok);
	sim.HostGlobalNakEffective();
	ServeInterrupts(adapter);
	EXPECT(sim.HostOut(1, std::span<const uint8>{}) == SimOtgHandshake::None);
	EXPECT(sim.HostOut(2, std::span<const uint8>{}) == SimOtgHandshake::None);
	ServeInterrupts(adapter);
	EXPECT((sim.Peek(SimOtgFsRegister::Dctl) & SimOtgFsBit::DctlGonsts) == 0);
	EXPECT((sim.Peek(OutCtlOf(1)) & SimOtgFsBit::EpUsbaep) == 0);
	EXPECT((sim.Peek(OutCtlOf(2)) & SimOtgFsBit::EpUsbaep) == 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// The halt of an armed endpoint is applied when its disable completes. A ClearStall before that cancels it: the endpoint ends open,
// cleared, with DATA0, and no halt is set at the disable completion.
void TestClearStallCancelsAPendingHalt() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, InAddress(1), USBEndpointType::Bulk, 64);
	const std::vector<uint8> data(128, 0x81);
	EXPECT(adapter.StartInTransfer(InAddress(1), data, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(adapter.Stall(InAddress(1)) == ResultStatus::ok);
	EXPECT(adapter.ClearStall(InAddress(1)) == ResultStatus::ok);
	EXPECT(!adapter.IsStalled(InAddress(1)));
	EXPECT(sim.HostIn(1) == SimOtgHandshake::None);
	ServeInterrupts(adapter);
	EXPECT((sim.Peek(InCtlOf(1)) & SimOtgFsBit::EpStall) == 0);
	EXPECT((sim.Peek(InCtlOf(1)) & SimOtgFsBit::EpEpena) == 0);
	EXPECT(!adapter.IsStalled(InAddress(1)));
	EXPECT_EQ(sim.ToggleOf(1), 0);
	EXPECT(adapter.CloseEndpoint(InAddress(1)) == ResultStatus::ok);
	EXPECT_EQ(sim.errorCount, 0);
}


// The adapter whose interrupt the DCTL hook serves, when the interrupt line is not masked.
SimOtgFsAdapter* hookAdapter = nullptr;


void ServeInterruptAtDctlWrite() {
	if (hookAdapter != nullptr && SimOtgFsController::Current().InterruptPending()) {
		hookAdapter->IrqHandler();
	}
}


// Connect, Disconnect and RemoteWakeup read-modify-write DCTL from thread context. The USB interrupt must not run between the read and
// the write (the G4 and fsdev ports mask it with System::CriticalSection). Here a host resume is pending when Connect runs: if the
// interrupt ran inside Connect's read-modify-write, the driven resume it ends would be set again by the stale write.
void TestConnectDoesNotLetTheInterruptInterleaveItsUpdate() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	BindPowerEvents(adapter);
	resumeCount = 0;
	sim.HostSuspend();
	ServeInterrupts(adapter);
	System::tickLow = System::tickLow + 5;
	EXPECT(adapter.RemoteWakeup() == ResultStatus::ok);
	sim.HostResume();
	hookAdapter = &adapter;
	sim.beforeDctlWrite = ServeInterruptAtDctlWrite;
	EXPECT(adapter.Connect() == ResultStatus::ok);
	sim.beforeDctlWrite = nullptr;
	hookAdapter = nullptr;
	ServeInterrupts(adapter);
	EXPECT((sim.Peek(SimOtgFsRegister::Dctl) & SimOtgFsBit::DctlRwusig) == 0);
	EXPECT((sim.Peek(SimOtgFsRegister::Dctl) & SimOtgFsBit::DctlSdis) == 0);
	EXPECT_EQ(resumeCount, 1);
	EXPECT_EQ(sim.errorCount, 0);
}


// RM0383, "Global OUT NAK": the core pushes a global OUT NAK status to the receive FIFO when the NAK takes effect (GRXSTSP, PKTSTS 0001).
// The interrupt pops it and carries on.
void TestGlobalNakStatusIsPoppedByTheInterrupt() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, OutAddress(1), USBEndpointType::Bulk, 64);
	std::array<uint8, 64> buffer = {};
	EXPECT(adapter.StartOutTransfer(OutAddress(1), buffer) == ResultStatus::ok);
	EXPECT(adapter.CloseEndpoint(OutAddress(1)) == ResultStatus::ok);
	sim.HostGlobalNakEffective();
	EXPECT_EQ((sim.Peek(SimOtgFsRegister::Grxstsr) >> 17) & 0xFU, SimOtgFsPktsts::GlobalOutNak);
	ServeInterrupts(adapter);
	EXPECT((sim.Peek(SimOtgFsRegister::Gintsts) & SimOtgFsBit::GintstsRxflvl) == 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// The transfer-stop sequence for IN endpoints (RM0383, "Transfer Stop Programming for IN endpoints"): an armed endpoint is disabled with
// EPDIS and SNAK, and its FIFO is flushed at EPDISD. A SETUP that stops an armed EP0 IN data stage does the same, so the next control
// request starts after the disable. The HAL does not stop it: it relies on the core (stm32f4xx_hal_pcd.c, the OUT side on STUP).
void TestNewControlRequestAfterAnAbandonedInDataStageGetsItsOwnData() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartControlPipe(adapter, sim);
	const std::vector<uint8> stale = PatternOf(100);
	EXPECT(adapter.StartInTransfer(0x80, stale, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(sim.HostSetup(GetDescriptorSetup) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(setupCount, 1);
	EXPECT((sim.Peek(InCtlOf(0)) & SimOtgFsBit::EpEpdis) != 0);
	const std::vector<uint8> fresh(8, 0x5C);
	EXPECT(adapter.StartInTransfer(0x80, fresh, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::None);
	ServeInterrupts(adapter);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(CountEvents(1), 1);
	EXPECT(events.size() == 2 && events[1].kind == 1 && events[1].value == 8);
	EXPECT(sim.hostReceived[0].size() == 72 && std::equal(fresh.begin(), fresh.end(), sim.hostReceived[0].begin() + 64));
	EXPECT_EQ(sim.errorCount, 0);
}


// RM0383, the transfer-stop sequence: an endpoint that is closing (its disable has not completed) can be opened again, and the open
// takes effect at that disable. The contract refuses busy only for a transfer in flight (USBDeviceAdapter.h, OpenEndpoint).
void TestOpenOnAClosingEndpointIsDeferredToItsDisable() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, InAddress(1), USBEndpointType::Bulk, 64);
	const std::vector<uint8> stale(128, 0x31);
	EXPECT(adapter.StartInTransfer(InAddress(1), stale, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(adapter.CloseEndpoint(InAddress(1)) == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 32)) == ResultStatus::ok);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::None);
	ServeInterrupts(adapter);
	EXPECT((sim.Peek(InCtlOf(1)) & SimOtgFsBit::EpUsbaep) != 0);
	EXPECT_EQ(sim.Peek(InCtlOf(1)) & SimOtgFsBit::EpMpsizMask, 32);
	EXPECT((sim.Peek(InCtlOf(1)) & SimOtgFsBit::EpEpena) == 0);
	const std::vector<uint8> fresh(32, 0x32);
	EXPECT(adapter.StartInTransfer(InAddress(1), fresh, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(events.size() == 1 && events[0].kind == 1 && events[0].address == 0x81 && events[0].value == 32);
	EXPECT_EQ(sim.errorCount, 0);
}


// RM0383, "Transfer Stop Programming": at a bus reset the armed endpoints are disabled first, and only the FIFOs of endpoints that are not
// enabled are flushed at once. An armed FIFO is flushed at its EPDISD.
void TestBusResetDisablesArmedInEndpointsBeforeFlushingThem() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, InAddress(1), USBEndpointType::Bulk, 64);
	const std::vector<uint8> data(128, 0x33);
	EXPECT(adapter.StartInTransfer(InAddress(1), data, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(sim.PeekFifoWords(1) > 0);
	sim.HostBusReset();
	ServeInterrupts(adapter);
	EXPECT((sim.Peek(InCtlOf(1)) & SimOtgFsBit::EpEpdis) != 0);
	EXPECT(sim.PeekFifoWords(1) > 0);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::None);
	ServeInterrupts(adapter);
	EXPECT_EQ(sim.PeekFifoWords(1), 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// RM0383, the transfer-stop sequence: Disconnect abandons the transfers in flight without events. An armed endpoint is disabled, and the
// transfer is dropped; after the reconnect the endpoint takes a new transfer once its disable has completed.
void TestDisconnectAbandonsTransfersInFlightWithoutEvents() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	SimOtgFsAdapter adapter;
	StartDevice(adapter, sim);
	OpenEndpointOf(adapter, InAddress(1), USBEndpointType::Bulk, 64);
	const std::vector<uint8> stale(128, 0x41);
	EXPECT(adapter.StartInTransfer(InAddress(1), stale, false) == ResultStatus::ok);
	EXPECT(adapter.Disconnect() == ResultStatus::ok);
	ServeInterrupts(adapter);
	EXPECT_EQ(CountEvents(1), 0);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	const std::vector<uint8> fresh(16, 0x42);
	EXPECT(adapter.StartInTransfer(InAddress(1), fresh, false) == ResultStatus::ok);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::None);
	ServeInterrupts(adapter);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::Ack);
	ServeInterrupts(adapter);
	EXPECT(events.size() == 1 && events[0].kind == 1 && events[0].value == 16);
	EXPECT_EQ(sim.errorCount, 0);
}


// The OTG FS core has no high-speed PHY: highSpeed is refused with notSupported before anything is stored or applied, so the parameters
// keep their default and the port is not connected, and the default parameters still initialize it.
void TestHighSpeedIsNotSupported() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	SimOtgFsAdapter adapter;
	USBDeviceAdapter::Parameters parameters;
	parameters.highSpeed = true;
	EXPECT(adapter.SetParameters(parameters) == ResultStatus::notSupported);
	EXPECT(!adapter.GetParameters().highSpeed);
	EXPECT(!adapter.IsConnected());
	EXPECT_EQ(sim.errorCount, 0);
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT_EQ(sim.errorCount, 0);
}


void RunCase(void (*testCase)(), const char* name) {
	const int before = VhalCheck::failCount;
	testCase();
	const SimOtgFsController& sim = SimOtgFsController::Current();
	if (sim.errorCount != 0) {
		std::fprintf(stderr, "%s: the register model counted %u rule errors, the first: %s\n", name, static_cast<unsigned>(sim.errorCount), sim.firstError);
	}

	if (VhalCheck::failCount != before) {
		std::fprintf(stderr, "case failed: %s\n", name);
	}
}


}


int main() {
	RunCase(TestHighSpeedIsNotSupported, "TestHighSpeedIsNotSupported");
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
	RunCase(TestFifoLayoutAtInitialization, "TestFifoLayoutAtInitialization");
	RunCase(TestFifoFirstFitAndReuse, "TestFifoFirstFitAndReuse");
	RunCase(TestFifoOutOfMemoryChangesNothing, "TestFifoOutOfMemoryChangesNothing");
	RunCase(TestOpenRules, "TestOpenRules");
	RunCase(TestCloseUnarmedInFlushesAndReleasesAtTheCall, "TestCloseUnarmedInFlushesAndReleasesAtTheCall");
	RunCase(TestCloseArmedInCompletesAtEpdisd, "TestCloseArmedInCompletesAtEpdisd");
	RunCase(TestCloseArmedOutUsesGlobalNakAndCompletesAtEpdisd, "TestCloseArmedOutUsesGlobalNakAndCompletesAtEpdisd");
	RunCase(TestBusResetClosesEndpointsButNotEp0, "TestBusResetClosesEndpointsButNotEp0");
	RunCase(TestOpenEndpointBlocksHighestEndpointNumberChange, "TestOpenEndpointBlocksHighestEndpointNumberChange");
	RunCase(TestCloseAllEndpointsKeepsEp0, "TestCloseAllEndpointsKeepsEp0");
	RunCase(TestSetupDeliversTheBytesWithEp0OutDisabled, "TestSetupDeliversTheBytesWithEp0OutDisabled");
	RunCase(TestSetupReportsCompletionsFinishedBeforeIt, "TestSetupReportsCompletionsFinishedBeforeIt");
	RunCase(TestSetupAbandonsAnInTransferWithoutEvent, "TestSetupAbandonsAnInTransferWithoutEvent");
	RunCase(TestControlInDataStageTakesTwoSegments, "TestControlInDataStageTakesTwoSegments");
	RunCase(TestControlStatusStageIsAZeroLengthPacket, "TestControlStatusStageIsAZeroLengthPacket");
	RunCase(TestControlInWholePacketsSendTheZeroLengthPacketWhenAsked, "TestControlInWholePacketsSendTheZeroLengthPacketWhenAsked");
	RunCase(TestControlOutDataStageTakesTwoSegments, "TestControlOutDataStageTakesTwoSegments");
	RunCase(TestControlOutOverflowReportsDataOverrunAndTheStoredBytes, "TestControlOutOverflowReportsDataOverrunAndTheStoredBytes");
	RunCase(TestZeroLengthOutBufferAcceptsOnlyAZeroLengthPacket, "TestZeroLengthOutBufferAcceptsOnlyAZeroLengthPacket");
	RunCase(TestSetAddressTakesEffectAtTheStatusCompletion, "TestSetAddressTakesEffectAtTheStatusCompletion");
	RunCase(TestSetupDiscardsThePendingAddress, "TestSetupDiscardsThePendingAddress");
	RunCase(TestSetAddressWritesDadAtTheCallAndLatchesAtStatus, "TestSetAddressWritesDadAtTheCallAndLatchesAtStatus");
	RunCase(TestSetupBeforeStatusRestoresTheCommittedAddress, "TestSetupBeforeStatusRestoresTheCommittedAddress");
	RunCase(TestTokensFollowTheAddressOfTheStatusStage, "TestTokensFollowTheAddressOfTheStatusStage");
	RunCase(TestEp0InArmsBeforeItsFifoIsWritten, "TestEp0InArmsBeforeItsFifoIsWritten");
	RunCase(TestBulkInArmsBeforeItsFifoIsWritten, "TestBulkInArmsBeforeItsFifoIsWritten");
	RunCase(TestSetAddressAboveRangeIsInvalid, "TestSetAddressAboveRangeIsInvalid");
	RunCase(TestFourthBackToBackSetupIsB2bstup, "TestFourthBackToBackSetupIsB2bstup");
	RunCase(TestEp0StallAbandonsTheTransfer, "TestEp0StallAbandonsTheTransfer");
	RunCase(TestBulkOutArmsOnePacketPerBufferPacket, "TestBulkOutArmsOnePacketPerBufferPacket");
	RunCase(TestBulkOutPacketsOfEveryLength, "TestBulkOutPacketsOfEveryLength");
	RunCase(TestBulkOutOverflowOfANonMultipleBuffer, "TestBulkOutOverflowOfANonMultipleBuffer");
	RunCase(TestBulkOutEmptyBufferAcceptsOnlyAZeroLengthPacket, "TestBulkOutEmptyBufferAcceptsOnlyAZeroLengthPacket");
	RunCase(TestBulkInTransferLargerThanTheFifoIsFedFromTxfe, "TestBulkInTransferLargerThanTheFifoIsFedFromTxfe");
	RunCase(TestBulkInWholePacketsWithAZeroLengthPacket, "TestBulkInWholePacketsWithAZeroLengthPacket");
	RunCase(TestBulkInEmptySpanSendsOneZeroLengthPacket, "TestBulkInEmptySpanSendsOneZeroLengthPacket");
	RunCase(TestInterruptInUsesItsOwnPacketSize, "TestInterruptInUsesItsOwnPacketSize");
	RunCase(TestBulkTransferRefusalsAndBusy, "TestBulkTransferRefusalsAndBusy");
	RunCase(TestStallOfIdleInEndpointAnswersStallUntilCleared, "TestStallOfIdleInEndpointAnswersStallUntilCleared");
	RunCase(TestStallOfArmedInEndpointAbandonsWithoutEvent, "TestStallOfArmedInEndpointAbandonsWithoutEvent");
	RunCase(TestStallOfArmedOutEndpointUsesTheGlobalNak, "TestStallOfArmedOutEndpointUsesTheGlobalNak");
	RunCase(TestEp0HaltIsReportedAndCleared, "TestEp0HaltIsReportedAndCleared");
	RunCase(TestStallOfClosedEndpointIsNotExist, "TestStallOfClosedEndpointIsNotExist");
	RunCase(TestRemoteWakeupDrivesResumeForTenMilliseconds, "TestRemoteWakeupDrivesResumeForTenMilliseconds");
	RunCase(TestHostResumeCancelsADrivenResume, "TestHostResumeCancelsADrivenResume");
	RunCase(TestNoStartOfFrameWhileSuspended, "TestNoStartOfFrameWhileSuspended");
	RunCase(TestGonakeffStaysSetUntilCgonak, "TestGonakeffStaysSetUntilCgonak");
	RunCase(TestOutTransferEndingBeforeGlobalNakIsEffectiveEndsTheClose, "TestOutTransferEndingBeforeGlobalNakIsEffectiveEndsTheClose");
	RunCase(TestSecondOutCloseDoesNotRequestTheGlobalNakAgain, "TestSecondOutCloseDoesNotRequestTheGlobalNakAgain");
	RunCase(TestClearStallCancelsAPendingHalt, "TestClearStallCancelsAPendingHalt");
	RunCase(TestGlobalNakStatusIsPoppedByTheInterrupt, "TestGlobalNakStatusIsPoppedByTheInterrupt");
	RunCase(TestConnectDoesNotLetTheInterruptInterleaveItsUpdate, "TestConnectDoesNotLetTheInterruptInterleaveItsUpdate");
	RunCase(TestNewControlRequestAfterAnAbandonedInDataStageGetsItsOwnData, "TestNewControlRequestAfterAnAbandonedInDataStageGetsItsOwnData");
	RunCase(TestOpenOnAClosingEndpointIsDeferredToItsDisable, "TestOpenOnAClosingEndpointIsDeferredToItsDisable");
	RunCase(TestBusResetDisablesArmedInEndpointsBeforeFlushingThem, "TestBusResetDisablesArmedInEndpointsBeforeFlushingThem");
	RunCase(TestDisconnectAbandonsTransfersInFlightWithoutEvents, "TestDisconnectAbandonsTransfersInFlightWithoutEvents");
	RunCase(TestSlowCoreDeviceModeWaitIsNotCappedByReadCount, "TestSlowCoreDeviceModeWaitIsNotCappedByReadCount");
	RunCase(TestSlowCoreResetAndFlushWaitsComplete, "TestSlowCoreResetAndFlushWaitsComplete");
	return VhalCheck::Finish("TestOtgFsPort");
}
