#include <SimTick.h>
#include "SimDwc2P4Adapter.h"
#include <VhalCheck.h>
#include <cstdio>
#include <string>
#include <vector>


// Host tests of the ESP32-P4 USB device adapter (OTG HS core, full speed on the UTMI PHY) on the register model of
// SimDwc2P4Controller.h. The IDF calls are the stubs of shim/esp_private/usb_phy.h and shim/esp_intr_alloc.h. Each case starts
// from a power-up of the model and of the stubs, and a new adapter.


static_assert(SimDwc2P4Family::EndpointCount == USBDwc2P4Limits::EndpointCount, "the model endpoint count differs from the P4 limits");
static_assert(SimDwc2P4Family::FifoWords == USBDwc2P4Limits::FifoWords, "the model FIFO size differs from the P4 limits");
static_assert(SimDwc2P4Family::RxFifoWords == USBDwc2P4Limits::RxFifoWords, "the model receive FIFO size differs from the P4 limits");
static_assert(SimDwc2P4Controller::DedicatedFifoWords == USBDwc2P4Limits::FifoWords, "the model FIFO RAM differs from the P4 limits");
static_assert(SimDwc2P4Controller::EndpointCount == USBDwc2P4Limits::EndpointCount, "the model endpoints differ from the P4 limits");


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


void BindEvents(SimDwc2P4Adapter& adapter) {
	adapter.onBusReset = Callback::Delegate<void(USBSpeed)>::Bind<&OnBusResetFree>();
	adapter.onError = Callback::Delegate<void(USBDeviceAdapter::Error)>::Bind<&OnErrorFree>();
}


// Serves the port's interrupt while the model has a flag its mask lets through, as the vector would.
void ServeInterrupts(SimDwc2P4Adapter& adapter) {
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	for (uint32 i = 0; i < 8 && sim.InterruptPending(); i++) {
		adapter.IrqHandler();
	}
}


// Starts each case from a power-up of the model, the stubs and the family's PHY handle.
void ResetCase() {
	SimDwc2P4Controller::Current().Reset();
	SimDwc2P4Family::phyHandle = nullptr;
	espStubCallLog.clear();
	espStubFailCall.clear();
	usbPhyLastConfig = {};
	usbPhyLastCreated = nullptr;
	usbPhyLastDeleted = nullptr;
	espIntrLastSource = -1;
	espIntrLastFlags = 0;
	espIntrLastHandler = nullptr;
	espIntrLastArg = nullptr;
	espIntrLastCreated = nullptr;
	espIntrLastEnabled = nullptr;
	espIntrLastFreed = nullptr;
	busResetCount = 0;
	lastBusResetSpeed = USBSpeed::Low;
	errorCount = 0;
	lastError = USBDeviceAdapter::Error::Crc;
}


bool CallsAre(const std::vector<std::string>& expected) {
	if (espStubCallLog.size() != expected.size()) {
		return false;
	}

	for (std::size_t i = 0; i < expected.size(); i++) {
		if (espStubCallLog[i] != expected[i]) {
			return false;
		}
	}

	return true;
}


USBDeviceAdapter::EndpointConfig BulkConfig(uint8 address, uint16 size) {
	USBDeviceAdapter::EndpointConfig config;
	config.address = address;
	config.type = USBEndpointType::Bulk;
	config.maxPacketSize = size;
	return config;
}


constexpr uint8 InAddress(uint8 number) {
	return static_cast<uint8>(0x80 | number);
}


// The P4 model's register offsets of the IN endpoint blocks and the TX FIFO registers (DIEPTXF1 is at 0x104).
uint32 InCtlOf(uint32 number) {
	return SimDwc2P4Register::InBase + number * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Ctl;
}


uint32 OutCtlOf(uint32 number) {
	return SimDwc2P4Register::OutBase + number * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Ctl;
}


// The GUSBCFG field values of the UTMI PHY: TRDT and TOUTCAL. The values are the ones the P4 reads on the chip (the reset value of
// GUSBCFG is 0x00001408, TRDT 5) and IDF's TOUT_CAL of 5 for the HS PHY (components/hal/usb_dwc_hal.c:118).
constexpr uint32 ExpectedTurnaroundUtmi16 = 5;
constexpr uint32 ExpectedTimeoutCalUtmi = 5;


void TestInitializationSequence() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT_EQ(sim.errorCount, 0);
	EXPECT(CallsAre({ "usb_new_phy", "esp_intr_alloc", "esp_intr_enable" }));
	EXPECT(sim.Peek(SimDwc2P4Register::Gahbcfg) & SimDwc2P4Bit::GahbcfgGint);
	EXPECT((sim.Peek(SimDwc2P4Register::Gahbcfg) & SimDwc2P4Bit::GahbcfgDmaen) == 0);
	const uint32 interruptMask = SimDwc2P4Bit::GintstsUsbrst | SimDwc2P4Bit::GintstsEnumdne | SimDwc2P4Bit::GintstsUsbsusp | SimDwc2P4Bit::GintstsWkupint | SimDwc2P4Bit::GintstsRxflvl | SimDwc2P4Bit::GintstsIepint | SimDwc2P4Bit::GintstsOepint;
	EXPECT_EQ(sim.Peek(SimDwc2P4Register::Gintmsk), interruptMask);
	EXPECT(sim.Peek(SimDwc2P4Register::Dctl) & SimDwc2P4Bit::DctlSdis);
	EXPECT_EQ(sim.reservedWriteCount, 0);
	EXPECT(!adapter.IsConnected());
}


// RM0383 GUSBCFG, as the P4 needs it for the UTMI HS PHY: device mode forced, 16-bit UTMI, HS PHY, and the two timing fields.
void TestGusbcfgSelectsTheUtmiHsPhy() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	const uint32 gusbcfg = sim.Peek(SimDwc2P4Register::Gusbcfg);
	EXPECT(gusbcfg & SimDwc2P4Bit::GusbcfgFdmod);
	EXPECT((gusbcfg & SimDwc2P4Bit::GusbcfgPhyif) != 0);
	EXPECT((gusbcfg & SimDwc2P4Bit::GusbcfgUlpiUtmiSel) == 0);
	EXPECT((gusbcfg & SimDwc2P4Bit::GusbcfgPhysel) == 0);
	EXPECT_EQ((gusbcfg >> SimDwc2P4Bit::GusbcfgTrdtShift) & SimDwc2P4Bit::GusbcfgTrdtMask, ExpectedTurnaroundUtmi16);
	EXPECT_EQ(gusbcfg & SimDwc2P4Bit::GusbcfgToutcalMask, ExpectedTimeoutCalUtmi);
	EXPECT_EQ(sim.errorCount, 0);
}


// DCFG.DSPD = 1: full speed on the HS PHY (stm32f4xx_ll_usb.h:270, USB_OTG_SPEED_HIGH_IN_FULL), so the core runs at 12 Mbit/s.
void TestDcfgIsFullSpeedOnTheHsPhy() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT_EQ(sim.Peek(SimDwc2P4Register::Dcfg) & SimDwc2P4Bit::DcfgDspdMask, 1U);
	EXPECT_EQ(sim.Peek(SimDwc2P4Register::Pcgcctl), 0U);
	EXPECT_EQ(sim.errorCount, 0);
}


// GOTGCTL: the B-session valid override, bits 6 and 7 (stm32f4xx_ll_usb.c:318-320), is set before the soft connect clears SFTDISCON.
void TestGotgctlOverrideIsSetBeforeTheSoftConnect() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	EXPECT_EQ(sim.softConnectCount, 1);
	const uint32 override = SimDwc2P4Bit::GotgctlBvalOvEn | SimDwc2P4Bit::GotgctlBvalOvVal;
	EXPECT((sim.gotgctlAtSoftConnect & override) == override);
	EXPECT((sim.Peek(SimDwc2P4Register::Dctl) & SimDwc2P4Bit::DctlSdis) == 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// usb_new_phy() gets the UTMI target, the device mode and the HS PHY speed. The core speed is DCFG.DSPD, not this.
void TestPhyIsUtmiDeviceAtHighSpeed() {
	ResetCase();
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(usbPhyLastConfig.controller == USB_PHY_CTRL_OTG);
	EXPECT(usbPhyLastConfig.target == USB_PHY_TARGET_UTMI);
	EXPECT(usbPhyLastConfig.otg_mode == USB_OTG_MODE_DEVICE);
	EXPECT(usbPhyLastConfig.otg_speed == USB_PHY_SPEED_HIGH);
	EXPECT(SimDwc2P4Family::phyHandle == usbPhyLastCreated);
	EXPECT(usbPhyLastCreated != nullptr);
}


// A failing usb_new_phy() returns an error, writes no register and allocates no interrupt.
void TestPhyFailureChangesNothing() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	espStubFailCall = "usb_new_phy";
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::notReady);
	EXPECT(CallsAre({ "usb_new_phy" }));
	EXPECT_EQ(sim.writeCount, 0);
	EXPECT(espIntrLastCreated == nullptr);
	EXPECT(SimDwc2P4Family::phyHandle == nullptr);
	EXPECT_EQ(sim.errorCount, 0);
}


// The interrupt is allocated disabled, on the OTG HS source, and enabled only at the end of a successful initialization.
void TestInterruptAllocatedDisabledAndEnabledLast() {
	ResetCase();
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT_EQ(espIntrLastSource, ETS_USB_OTG_INTR_SOURCE);
	EXPECT((espIntrLastFlags & ESP_INTR_FLAG_INTRDISABLED) != 0);
	EXPECT(espIntrLastHandler != nullptr);
	EXPECT(espIntrLastArg == static_cast<void*>(&adapter));
	EXPECT(espIntrLastEnabled == espIntrLastCreated);
	EXPECT(!espStubCallLog.empty() && espStubCallLog.back() == "esp_intr_enable");
}


// The handler the interrupt runs serves the core: a bus reset in the model reaches the port's event.
void TestInterruptHandlerServesTheCore() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	BindEvents(adapter);
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	sim.HostBusReset();
	espIntrLastHandler(espIntrLastArg);
	EXPECT_EQ(busResetCount, 1);
	EXPECT(lastBusResetSpeed == USBSpeed::Full);
	EXPECT_EQ(sim.errorCount, 0);
}


// A failing initialization after the PHY is up releases the PHY and the interrupt it allocated, and the core stays off.
void TestAhbIdleStuckReleasesThePhyAndTheInterrupt() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	sim.ahbIdleStuck = true;
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::notReady);
	EXPECT(usbPhyLastDeleted == usbPhyLastCreated);
	EXPECT(espIntrLastFreed == espIntrLastCreated);
	EXPECT(SimDwc2P4Family::phyHandle == nullptr);
	sim.ahbIdleStuck = false;
	EXPECT_EQ(sim.errorCount, 0);
}


// The port never writes the reserved offset 0x038 (the F4 GCCFG): a full cycle of initialization, connection, bus reset and
// deinitialization writes it zero times.
void TestGccfgOffsetIsNeverWritten() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	BindEvents(adapter);
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	sim.HostBusReset();
	ServeInterrupts(adapter);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(sim.reservedWriteCount, 0);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestEndpointCountRange() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	for (uint32 count : { 0U, 9U }) {
		sim.Reset();
		SimDwc2P4Adapter adapter;
		USBDeviceAdapter::Parameters parameters;
		parameters.endpointCount = static_cast<uint8>(count);
		EXPECT(adapter.SetParameters(parameters) == ResultStatus::invalidParameter);
	}

	sim.Reset();
	SimDwc2P4Adapter adapter;
	USBDeviceAdapter::Parameters parameters;
	parameters.endpointCount = 8;
	EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestSoftConnect() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.Connect() == ResultStatus::notReady);
	EXPECT(adapter.Disconnect() == ResultStatus::notReady);
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	EXPECT((sim.Peek(SimDwc2P4Register::Dctl) & SimDwc2P4Bit::DctlSdis) == 0);
	EXPECT(adapter.IsConnected());
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::busy);
	EXPECT(adapter.Disconnect() == ResultStatus::ok);
	EXPECT(sim.Peek(SimDwc2P4Register::Dctl) & SimDwc2P4Bit::DctlSdis);
	EXPECT(!adapter.IsConnected());
	EXPECT_EQ(sim.errorCount, 0);
}


void TestBusResetCallsOnBusResetEachTime() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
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
	EXPECT((sim.Peek(SimDwc2P4Register::Gintsts) & SimDwc2P4Bit::GintstsUsbrst) == 0);
	EXPECT(sim.Peek(SimDwc2P4Register::InBase + SimDwc2P4Register::Ctl) & SimDwc2P4Bit::EpUsbaep);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestBusResetClearsTheAddress() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	sim.WriteRegister(SimDwc2P4Register::Dcfg, (sim.Peek(SimDwc2P4Register::Dcfg) & ~SimDwc2P4Bit::DcfgDad) | (9U << 4));
	sim.HostBusReset();
	EXPECT((sim.Peek(SimDwc2P4Register::Dcfg) & SimDwc2P4Bit::DcfgDad) == 0);
}


// DSTS.ENUMSPD = 1 is the full-speed answer on the HS PHY (stm32f4xx_ll_usb.h:313). Any other speed is the error of the F4 core.
void TestEnumerationSpeedMustBeFullSpeedOnTheHsPhy() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	BindEvents(adapter);
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	sim.HostEnumerationDone(1);
	ServeInterrupts(adapter);
	EXPECT_EQ(errorCount, 0);
	sim.HostEnumerationDone(0);
	ServeInterrupts(adapter);
	EXPECT_EQ(errorCount, 1);
	EXPECT(lastError == USBDeviceAdapter::Error::Unknown);
	sim.HostEnumerationDone(3);
	ServeInterrupts(adapter);
	EXPECT_EQ(errorCount, 2);
}


// The receive FIFO is 256 words, and EP0 IN takes 16 words after it (GRXFSIZ and DIEPTXF0 at initialization).
void TestFifoLayoutAtInitialization() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT_EQ(sim.Peek(SimDwc2P4Register::Grxfsiz), 256U);
	EXPECT_EQ(sim.Peek(SimDwc2P4Register::Dieptxf0), (16U << 16) | 256U);
	for (uint32 n = 0; n < 8; n++) {
		EXPECT(sim.Peek(OutCtlOf(n)) & SimDwc2P4Bit::EpNaksts);
	}
	EXPECT_EQ(sim.errorCount, 0);
}


// First fit: a double-buffered bulk IN block of 64 bytes takes 32 words after EP0, the interrupt block takes the next 4 words, and a
// closed block is reused by the next open.
void TestFifoFirstFitAndReuse() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 64)) == ResultStatus::ok);
	EXPECT_EQ(sim.Peek(SimDwc2P4Register::Dieptxf1), (32U << 16) | 272U);
	USBDeviceAdapter::EndpointConfig interrupt;
	interrupt.address = InAddress(2);
	interrupt.type = USBEndpointType::Interrupt;
	interrupt.maxPacketSize = 16;
	EXPECT(adapter.OpenEndpoint(interrupt) == ResultStatus::ok);
	EXPECT_EQ(sim.Peek(SimDwc2P4Register::Dieptxf1 + 4), (4U << 16) | 304U);
	EXPECT(adapter.CloseEndpoint(InAddress(1)) == ResultStatus::ok);
	// The initialization flushed every TX FIFO once; the close flushes this one again.
	EXPECT_EQ(sim.txFlushCount[1], 2U);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(3), 64)) == ResultStatus::ok);
	EXPECT_EQ(sim.Peek(SimDwc2P4Register::Dieptxf1 + 8), (32U << 16) | 272U);
	EXPECT_EQ(sim.errorCount, 0);
}


// With 304 words, the first bulk block fits and the second does not: outOfMemory, and nothing changes.
void TestFifoOutOfMemoryChangesNothing() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4SmallFifoAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 64)) == ResultStatus::ok);
	const uint32 before = sim.Peek(SimDwc2P4Register::Dieptxf1 + 4);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(2), 64)) == ResultStatus::outOfMemory);
	EXPECT_EQ(sim.Peek(SimDwc2P4Register::Dieptxf1 + 4), before);
	EXPECT((sim.Peek(InCtlOf(2)) & SimDwc2P4Bit::EpUsbaep) == 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// The full-speed limits, as the contract states them: bulk 8, 16, 32 or 64; interrupt up to 64; isochronous is not implemented,
// and endpoint 0 is not opened by OpenEndpoint().
void TestPacketSizesOnFullSpeedLimits() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	for (uint16 size = 8; size <= 64; size = static_cast<uint16>(size * 2)) {
		EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), size)) == ResultStatus::ok);
		EXPECT(adapter.CloseEndpoint(InAddress(1)) == ResultStatus::ok);
	}

	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 128)) == ResultStatus::invalidParameter);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 512)) == ResultStatus::invalidParameter);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 24)) == ResultStatus::invalidParameter);
	USBDeviceAdapter::EndpointConfig interrupt;
	interrupt.address = InAddress(2);
	interrupt.type = USBEndpointType::Interrupt;
	interrupt.maxPacketSize = 64;
	EXPECT(adapter.OpenEndpoint(interrupt) == ResultStatus::ok);
	interrupt.maxPacketSize = 65;
	EXPECT(adapter.OpenEndpoint(interrupt) == ResultStatus::invalidParameter);
	USBDeviceAdapter::EndpointConfig isochronous;
	isochronous.address = InAddress(3);
	isochronous.type = USBEndpointType::Isochronous;
	isochronous.maxPacketSize = 64;
	EXPECT(adapter.OpenEndpoint(isochronous) == ResultStatus::notSupported);
	EXPECT(adapter.OpenEndpoint(BulkConfig(0x00, 64)) == ResultStatus::invalidParameter);
	EXPECT_EQ(sim.errorCount, 0);
}


// After Deinitialization(), the operations return noInit until the next successful SetParameters().
void TestOperationsRefusedUntilSetParameters() {
	ResetCase();
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::noInit);
	EXPECT(adapter.SetAddress(5) == ResultStatus::noInit);
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
}


uint32 transferCompleteCount = 0;
uint8 lastTransferAddress = 0;
uint32 lastTransferBytes = 0;


void OnTransferCompleteFree(uint8 address, uint32 byteCount) {
	transferCompleteCount++;
	lastTransferAddress = address;
	lastTransferBytes = byteCount;
}


USBDeviceAdapter::Parameters HighSpeedParameters() {
	USBDeviceAdapter::Parameters parameters;
	parameters.highSpeed = true;
	return parameters;
}


// The high-speed parameter sets DCFG.DSPD 0 (high speed). The default keeps DSPD 1 (TestDcfgIsFullSpeedOnTheHsPhy).
void TestDcfgIsHighSpeedWhenRequested() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(HighSpeedParameters()) == ResultStatus::ok);
	EXPECT_EQ(sim.Peek(SimDwc2P4Register::Dcfg) & SimDwc2P4Bit::DcfgDspdMask, 0U);
	EXPECT_EQ(sim.errorCount, 0);
}


// DSTS.ENUMSPD 0 is high speed: the bus reset event of the enumeration reports High.
void TestEnumerationReportsHighSpeed() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	BindEvents(adapter);
	EXPECT(adapter.SetParameters(HighSpeedParameters()) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	sim.HostBusReset(0);
	ServeInterrupts(adapter);
	EXPECT_EQ(busResetCount, 1);
	EXPECT(lastBusResetSpeed == USBSpeed::High);
	EXPECT_EQ(sim.errorCount, 0);
}


// A host that enumerates at full speed on the HS PHY gives the full-speed event even when highSpeed is set.
void TestEnumerationReportsFullSpeedWhenTheHostAsksForIt() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	BindEvents(adapter);
	EXPECT(adapter.SetParameters(HighSpeedParameters()) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	sim.HostBusReset(1);
	ServeInterrupts(adapter);
	EXPECT_EQ(busResetCount, 1);
	EXPECT(lastBusResetSpeed == USBSpeed::Full);
	EXPECT_EQ(sim.errorCount, 0);
}


// High speed: bulk 512 only (USB 2.0 section 5.8.3), interrupt up to 1024 (section 5.7.3), and isochronous up to 1024 (section 5.6.3).
void TestPacketSizesOnHighSpeedLimits() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	BindEvents(adapter);
	EXPECT(adapter.SetParameters(HighSpeedParameters()) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	sim.HostBusReset(0);
	ServeInterrupts(adapter);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 512)) == ResultStatus::ok);
	EXPECT(adapter.CloseEndpoint(InAddress(1)) == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 64)) == ResultStatus::invalidParameter);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 256)) == ResultStatus::invalidParameter);
	USBDeviceAdapter::EndpointConfig interrupt;
	interrupt.address = InAddress(2);
	interrupt.type = USBEndpointType::Interrupt;
	interrupt.maxPacketSize = 1024;
	EXPECT(adapter.OpenEndpoint(interrupt) == ResultStatus::ok);
	interrupt.maxPacketSize = 1025;
	EXPECT(adapter.OpenEndpoint(interrupt) == ResultStatus::invalidParameter);
	USBDeviceAdapter::EndpointConfig isochronous;
	isochronous.address = InAddress(3);
	isochronous.type = USBEndpointType::Isochronous;
	isochronous.maxPacketSize = 1024;
	EXPECT(adapter.OpenEndpoint(isochronous) == ResultStatus::notSupported);
	isochronous.maxPacketSize = 1025;
	EXPECT(adapter.OpenEndpoint(isochronous) == ResultStatus::invalidParameter);
	EXPECT_EQ(sim.errorCount, 0);
}


// Full speed: bulk 512 is refused and 64 is accepted, and the isochronous limit is 1023 (USB 2.0 section 5.6.3).
void TestPacketSizesRefusedAtFullSpeed() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	BindEvents(adapter);
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	sim.HostBusReset(1);
	ServeInterrupts(adapter);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 512)) == ResultStatus::invalidParameter);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 64)) == ResultStatus::ok);
	USBDeviceAdapter::EndpointConfig isochronous;
	isochronous.address = InAddress(3);
	isochronous.type = USBEndpointType::Isochronous;
	isochronous.maxPacketSize = 1023;
	EXPECT(adapter.OpenEndpoint(isochronous) == ResultStatus::notSupported);
	isochronous.maxPacketSize = 1024;
	EXPECT(adapter.OpenEndpoint(isochronous) == ResultStatus::invalidParameter);
	EXPECT_EQ(sim.errorCount, 0);
}


// Two 512-byte bulk IN endpoints take 256 words each after the receive FIFO and EP0 (272 words), so 784 of the 896 words. A third does not fit.
void TestTwoBulk512InEndpointsFit() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	BindEvents(adapter);
	EXPECT(adapter.SetParameters(HighSpeedParameters()) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	sim.HostBusReset(0);
	ServeInterrupts(adapter);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 512)) == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(2), 512)) == ResultStatus::ok);
	EXPECT_EQ(sim.Peek(SimDwc2P4Register::Dieptxf1), (256U << 16) | 272U);
	EXPECT_EQ(sim.Peek(SimDwc2P4Register::Dieptxf1 + 4), (256U << 16) | 528U);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(3), 512)) == ResultStatus::outOfMemory);
	EXPECT_EQ(sim.errorCount, 0);
}


// The full-speed layout does not move: two 64-byte bulk IN endpoints take 32 words each, after the receive FIFO and EP0.
void TestDefaultFifoLayoutIsUnchanged() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	BindEvents(adapter);
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 64)) == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(2), 64)) == ResultStatus::ok);
	EXPECT_EQ(sim.Peek(SimDwc2P4Register::Dieptxf1), (32U << 16) | 272U);
	EXPECT_EQ(sim.Peek(SimDwc2P4Register::Dieptxf1 + 4), (32U << 16) | 304U);
	EXPECT_EQ(sim.errorCount, 0);
}


// A 512-byte bulk OUT packet at high speed is stored whole, with no copy limited to 64 bytes.
void TestBulkOut512BytesIsStoredWhole() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	BindEvents(adapter);
	adapter.onTransferComplete = Callback::Delegate<void(uint8 address, uint32 byteCount)>::Bind<&OnTransferCompleteFree>();
	transferCompleteCount = 0;
	lastTransferAddress = 0;
	lastTransferBytes = 0;
	EXPECT(adapter.SetParameters(HighSpeedParameters()) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	sim.HostBusReset(0);
	ServeInterrupts(adapter);
	EXPECT(adapter.OpenEndpoint(BulkConfig(0x01, 512)) == ResultStatus::ok);
	uint8 packet[512] = {};
	uint8 buffer[512] = {};
	for (uint32 i = 0; i < 512; i++) {
		packet[i] = static_cast<uint8>(i * 7 + 3);
	}

	EXPECT(adapter.StartOutTransfer(0x01, std::span<uint8>(buffer)) == ResultStatus::ok);
	EXPECT(sim.HostOut(1, std::span<const uint8>(packet)) == SimDwc2P4Handshake::Ack);
	ServeInterrupts(adapter);
	EXPECT_EQ(transferCompleteCount, 1);
	EXPECT_EQ(lastTransferAddress, 0x01);
	EXPECT_EQ(lastTransferBytes, 512);
	bool same = true;
	for (uint32 i = 0; i < 512; i++) {
		same = same && buffer[i] == packet[i];
	}

	EXPECT(same);
	EXPECT_EQ(errorCount, 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// A port with highSpeed set that enumerates at full speed (a full-speed host or hub) reports Full and takes the full-speed bulk sizes:
// 64 is accepted and 512 is refused.
void TestHighSpeedPortEnumeratedAtFullSpeedUsesFullSpeedLimits() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	BindEvents(adapter);
	EXPECT(adapter.SetParameters(HighSpeedParameters()) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	sim.HostBusReset(1);
	ServeInterrupts(adapter);
	EXPECT_EQ(busResetCount, 1);
	EXPECT(lastBusResetSpeed == USBSpeed::Full);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(1), 64)) == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkConfig(InAddress(2), 512)) == ResultStatus::invalidParameter);
	EXPECT_EQ(errorCount, 0);
	EXPECT_EQ(sim.errorCount, 0);
}


void RunCase(void (*testCase)(), const char* name) {
	const int before = VhalCheck::failCount;
	testCase();
	const SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	if (sim.errorCount != 0) {
		std::fprintf(stderr, "%s: the register model counted %u rule errors, the first: %s\n", name, static_cast<unsigned>(sim.errorCount), sim.firstError);
	}

	if (VhalCheck::failCount != before) {
		std::fprintf(stderr, "case failed: %s\n", name);
	}
}


}


int main() {
	RunCase(TestInitializationSequence, "TestInitializationSequence");
	RunCase(TestGusbcfgSelectsTheUtmiHsPhy, "TestGusbcfgSelectsTheUtmiHsPhy");
	RunCase(TestDcfgIsFullSpeedOnTheHsPhy, "TestDcfgIsFullSpeedOnTheHsPhy");
	RunCase(TestGotgctlOverrideIsSetBeforeTheSoftConnect, "TestGotgctlOverrideIsSetBeforeTheSoftConnect");
	RunCase(TestPhyIsUtmiDeviceAtHighSpeed, "TestPhyIsUtmiDeviceAtHighSpeed");
	RunCase(TestPhyFailureChangesNothing, "TestPhyFailureChangesNothing");
	RunCase(TestInterruptAllocatedDisabledAndEnabledLast, "TestInterruptAllocatedDisabledAndEnabledLast");
	RunCase(TestInterruptHandlerServesTheCore, "TestInterruptHandlerServesTheCore");
	RunCase(TestAhbIdleStuckReleasesThePhyAndTheInterrupt, "TestAhbIdleStuckReleasesThePhyAndTheInterrupt");
	RunCase(TestGccfgOffsetIsNeverWritten, "TestGccfgOffsetIsNeverWritten");
	RunCase(TestEndpointCountRange, "TestEndpointCountRange");
	RunCase(TestSoftConnect, "TestSoftConnect");
	RunCase(TestBusResetCallsOnBusResetEachTime, "TestBusResetCallsOnBusResetEachTime");
	RunCase(TestBusResetClearsTheAddress, "TestBusResetClearsTheAddress");
	RunCase(TestEnumerationSpeedMustBeFullSpeedOnTheHsPhy, "TestEnumerationSpeedMustBeFullSpeedOnTheHsPhy");
	RunCase(TestFifoLayoutAtInitialization, "TestFifoLayoutAtInitialization");
	RunCase(TestFifoFirstFitAndReuse, "TestFifoFirstFitAndReuse");
	RunCase(TestFifoOutOfMemoryChangesNothing, "TestFifoOutOfMemoryChangesNothing");
	RunCase(TestPacketSizesOnFullSpeedLimits, "TestPacketSizesOnFullSpeedLimits");
	RunCase(TestOperationsRefusedUntilSetParameters, "TestOperationsRefusedUntilSetParameters");
	RunCase(TestDcfgIsHighSpeedWhenRequested, "TestDcfgIsHighSpeedWhenRequested");
	RunCase(TestEnumerationReportsHighSpeed, "TestEnumerationReportsHighSpeed");
	RunCase(TestEnumerationReportsFullSpeedWhenTheHostAsksForIt, "TestEnumerationReportsFullSpeedWhenTheHostAsksForIt");
	RunCase(TestPacketSizesOnHighSpeedLimits, "TestPacketSizesOnHighSpeedLimits");
	RunCase(TestPacketSizesRefusedAtFullSpeed, "TestPacketSizesRefusedAtFullSpeed");
	RunCase(TestTwoBulk512InEndpointsFit, "TestTwoBulk512InEndpointsFit");
	RunCase(TestDefaultFifoLayoutIsUnchanged, "TestDefaultFifoLayoutIsUnchanged");
	RunCase(TestBulkOut512BytesIsStoredWhole, "TestBulkOut512BytesIsStoredWhole");
	RunCase(TestHighSpeedPortEnumeratedAtFullSpeedUsesFullSpeedLimits, "TestHighSpeedPortEnumeratedAtFullSpeedUsesFullSpeedLimits");
	return VhalCheck::Finish("TestUsbDeviceAdapterP4");
}
