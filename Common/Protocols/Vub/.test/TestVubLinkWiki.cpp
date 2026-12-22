#include <VHAL.h>
#include "CdcTestDevices.h"
#include "HidTestDevices.h"
#include "I2cDoubles.h"
#include "SimAssert.h"
#include "UartDoubles.h"
#include <Protocols/Usb/Class/Cdc/CdcAcmFunction.h>
#include <Protocols/Usb/Class/Hid/HidFunction.h>
#include <Protocols/Usb/Class/Hid/UsbHidReportBuilder.h>
#include <Protocols/Usb/Class/Vendor/VendorBulkFunction.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>
#include <Protocols/Vub/Address/Address.h>
#include <Protocols/Vub/Builder.h>
#include <Protocols/Vub/Framing/Cobs.h>
#include <Protocols/Vub/Link/BulkLink.h>
#include <Protocols/Vub/Link/CdcLink.h>
#include <Protocols/Vub/Link/HidLink.h>
#include <Protocols/Vub/Link/I2cMasterLink.h>
#include <Protocols/Vub/Link/I2cSlaveLink.h>
#include <Protocols/Vub/Link/UartLink.h>
#include <Protocols/Vub/Stack.h>
#include <span>


// The snippets of the link pages of the wiki (Link/UartLink, Link/CdcLink, Link/BulkLink, Link/HidLink, Link/I2cSlaveLink and
// Link/I2cMasterLink), compiled as they are. The I2C pages use FakeI2cSlavePort and FakeI2cMasterPort from I2cDoubles.h. The
// names AUART and USART1 are the G431's, which the host tree does not have: AUART stands in as the fake port and USART1 as a null handle.
// The USB functions are the real classes, with the descriptor sets of the USB test devices, so each function is a device's own.


// --- Link/UartLink: the G431 console over AUART ---

using AUart = FakeUart;
static FakeUartHandle* const USART1 = nullptr;

AUart uart(USART1);
Vub::UartLink<AUart> uartLink(uart);

void OnConsolePayload(const Vub::Meta&, std::span<const uint8> payload) {
	(void)payload;
}

using Console = Vub::Stack<+[] {
	return Vub::Builder()
		.Framing<Vub::Cobs>()
		.Link<Vub::UartLink<AUart>>()
		.MaxPayload(32)
		.OnReceive<&OnConsolePayload>();
}>;

Console console(uartLink);


// --- Link/CdcLink: the demo's CDC function ---

// The device owns its CDC function: a 512-byte TX ring, a 256-byte RX ring and 128-byte transfers. The test gives it below.
using CdcFunction = CdcAcmFunction<512, 256, 2>;

void OnHostPayload(const Vub::Meta&, std::span<const uint8> payload) {
	(void)payload;
}

using HostCdc = Vub::Stack<+[] {
	return Vub::Builder()
		.Framing<Vub::Cobs>()
		.Link<Vub::CdcLink<CdcFunction>>()
		.MaxPayload(32)
		.OnReceive<&OnHostPayload>();
}>;

CdcTest::CdcFixture cdcFixture;
CdcFunction& usbCdc = cdcFixture.function;

Vub::CdcLink<CdcFunction> cdcLink(usbCdc);
HostCdc cdcStack(cdcLink);

// The main loop calls Process: the stack polls the link, which reads the host's bytes, and then sends what is queued.
void CdcLoop() {
	cdcStack.Process();
}


// --- Link/BulkLink: the demo's vendor bulk function ---

// The device's vendor bulk function: a 512-byte TX ring, a 256-byte RX ring and 128-byte transfers.
using VendorFunction = VendorBulkFunction<512, 256, 2>;

void OnVendorPayload(const Vub::Meta&, std::span<const uint8> payload) {
	(void)payload;
}

using HostVendor = Vub::Stack<+[] {
	return Vub::Builder()
		.Framing<Vub::Cobs>()
		.Link<Vub::BulkLink<VendorFunction>>()
		.MaxPayload(32)
		.OnReceive<&OnVendorPayload>();
}>;

CdcTest::VendorFixtureOf<CdcTest::VendorUsb> vendorFixture;
VendorFunction& usbVendor = vendorFixture.function;

Vub::BulkLink<VendorFunction> bulkLink(usbVendor);
HostVendor vendorStack(bulkLink);

void BulkLoop() {
	vendorStack.Process();
}


// --- Link/HidLink: the demo's HID function, 64-byte reports ---

// The device's HID function: 64-byte input and output reports, and a queue of 8 input reports.
using HidFunctionType = HidFunction<8>;

using Report64 = UsbHidReportDescriptor<+[] {
	return UsbHidReportBuilder::VendorRaw(64);
}>;

using Vendor64Usb = UsbDescriptors<+[] {
	return UsbDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0004)
		.DeviceRelease(0x0100)
		.Manufacturer("Sim")
		.Product("Vendor HID 64")
		.SerialNumber("1")
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbHidBuilder().Report(Report64::Info).In(0x81).Out(0x02)));
}>;

void OnRemotePayload(const Vub::Meta&, std::span<const uint8> payload) {
	(void)payload;
}

using Remote = Vub::Stack<+[] {
	return Vub::Builder()
		.Link<Vub::HidLink<HidFunctionType, 64>>()
		.MaxPayload(63)
		.ReceiveQueue(4)
		.OnReceive<&OnRemotePayload>();
}>;

HidTest::HidDevice<Vendor64Usb, Report64, 8> hidDevice;
HidFunctionType& usbHid = hidDevice.function;

Vub::HidLink<HidFunctionType, 64> hidLink(usbHid);
Remote remoteStack(hidLink);

void HidLoop() {
	remoteStack.Process();
}


// --- Link/I2cSlaveLink: the device's I2C slave port, at its address ---

// The port is the slave of the device's I2C bus. Its mode and its address are set before the stack is built.
FakeI2cSlavePort slaveI2c;

void OnSlavePayload(const Vub::Meta&, std::span<const uint8> payload) {
	(void)payload;
}

// No framing: the I2C link is a packet link, and each packet is one write or one read. The receive queue holds 4.
using SlaveI2c = Vub::Stack<+[] {
	return Vub::Builder()
		.Link<Vub::I2cSlaveLink<FakeI2cSlavePort, 64>>()
		.MaxPayload(48)
		.ReceiveQueue(4)
		.OnReceive<&OnSlavePayload>();
}>;

Vub::I2cSlaveLink<FakeI2cSlavePort, 64> slaveLink(slaveI2c);
SlaveI2c slaveStack(slaveLink);

void SlaveI2cLoop() {
	slaveStack.Process();
}


// --- Link/I2cMasterLink: a router over two slaves on one master port ---

// The master port of the device's I2C bus, and the bus that shares it. The bus owns the port's end callbacks.
FakeI2cBus i2cBus;
FakeI2cMasterPort masterI2c(i2cBus);
Vub::I2cMasterBus<FakeI2cMasterPort> masterBus(masterI2c);

// One link for each slave address on the bus. The first keeps the default settings. The second raises the deadline of a transfer to 200 ms.
using I2cLink = Vub::I2cMasterLink<FakeI2cMasterPort, 64>;

Vub::I2cMasterLinkSettings SlowSettings() {
	Vub::I2cMasterLinkSettings settings;
	settings.transferTimeoutMs = 200;
	return settings;
}

I2cLink linkToSlaveA(masterBus, 0x42);
I2cLink linkToSlaveB(masterBus, 0x43, SlowSettings());

// The router has a port on each link. Each port holds one slave, and the router reaches a slave by its address.
uint32 I2cRouterClock() {
	return static_cast<uint32>(System::GetMs() * 1000U);
}

void OnRouterPayload(const Vub::AddressMeta& meta, std::span<const uint8> payload) {
	(void)meta;
	(void)payload;
}

using Router = Vub::Stack<+[] {
	return Vub::Builder()
		.Address<Vub::Address<1, 4, true, true, true, true, 4>>()
		.Routes(8)
		.Port<+[] {
			return Vub::Hop().Link<I2cLink>();
		}>()
		.Port<+[] {
			return Vub::Hop().Link<I2cLink>();
		}>()
		.MaxPayload(32)
		.OnReceive<&OnRouterPayload>()
		.Clock<&I2cRouterClock>();
}>;

Router router(linkToSlaveA, linkToSlaveB);

void RouterI2cLoop() {
	router.Process();
}


// --- Link/I2cMasterLink: a driver's calls inside a hold on the bus ---

// The hold's wait reads the RTOS delay handle, which this test's shim does not define. The example never waits: its bus is free.
inline Callback::Function<bool(uint32 delay)> System::rtosDelayMsHandle = nullptr;


// A driver's blocking calls run inside a hold on the bus. The links start nothing on the port while the hold is kept.
template<typename Calls>
bool RunWithHold(Vub::I2cMasterBus<FakeI2cMasterPort>& bus, Calls&& calls) {
	if (Vub::I2cMasterBus<FakeI2cMasterPort>::HoldGuard hold = bus.Hold(20U); hold) {
		calls();
		return true;
	}

	return false;
}


// The hold example runs on a bus of its own, which is free, so the hold is taken at once and the calls run.
void TestWikiI2cHoldSnippet() {
	FakeI2cBus holdBus;
	FakeI2cMasterPort holdPort(holdBus);
	Vub::I2cMasterBus<FakeI2cMasterPort> holdMasterBus(holdPort);
	bool ran = false;
	bool held = RunWithHold(holdMasterBus, [&ran]() {
		ran = true;
	});
	SIM_EXPECT(held);
	SIM_EXPECT(ran);
	SIM_EXPECT(!holdMasterBus.Busy());
}


// The snippets are built and linked. Before the device is configured, each link is down or busy, and the UART port has its
// continuous receive running, which the console's receiver started.
void TestWikiSnippetsCompileAndStartDown() {
	SIM_EXPECT(uart.rxStarts == 1);
	SIM_EXPECT(!cdcStack.LinkUp());
	SIM_EXPECT(!vendorStack.LinkUp());
	CdcLoop();
	BulkLoop();
	HidLoop();
}


// The I2C snippets start down: no slave answers the status read, so the first transfer of each master link is still pending.
void TestWikiI2cSnippetsStartDown() {
	SlaveI2cLoop();
	RouterI2cLoop();
	SIM_EXPECT(!linkToSlaveA.Up());
	SIM_EXPECT(!linkToSlaveB.Up());
}


int main() {
	TestWikiSnippetsCompileAndStartDown();
	TestWikiI2cSnippetsStartDown();
	TestWikiI2cHoldSnippet();
	return SimTest::Finish("TestVubLinkWiki");
}
