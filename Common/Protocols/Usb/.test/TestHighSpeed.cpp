#include <VHAL.h>
#include "DeviceFixture.h"
#include "Descriptors.h"
#include "SimAssert.h"
#include "SimHost.h"
#include "SimUsbDeviceAdapter.h"
#include <Protocols/Usb/Class/Vendor/UsbVendorBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>
#include <Protocols/Usb/Descriptor/UsbConfigurationDescriptor.h>
#include <Protocols/Usb/Descriptor/UsbDescriptorSet.h>
#include <Protocols/Usb/Descriptor/UsbHighSpeedDescriptorCheck.h>
#include <Protocols/Usb/Device/UsbDevice.h>
#include <array>
#include <cstddef>
#include <span>

// The high-speed forms of the descriptors (USB 2.0 sections 9.2.6.6, 9.6.2, 9.6.4 and 9.6.6) and the core's answers for each speed.
// The expected bytes are written out by hand. The chain below is the one builder under test; the rest of the file uses arrays.


namespace {


// The full-speed interface of the vendor class (0xFF) with two endpoints, as the vendor builder writes it.
constexpr std::array<uint8, 9> HsVendorInterface = MakeUsbInterfaceDescriptor(0, 0, 0xFF, 0x00, 0x00, 0);


// Interface numbers and endpoints the sim fixture's function owns: bulk IN 0x81 and bulk OUT 0x01 (SimFixtureData).
// The builder chain below uses 0x81 and 0x02, so its bytes are written separately.
constexpr uint8 VendorBytesFullSpeed[] = {
	0x09, 0x02, 0x20, 0x00, 0x01, 0x01, 0x00, 0x80, 0x32,	// configuration: 32 bytes, 1 interface, value 1, bus powered, 100 mA
	0x09, 0x04, 0x00, 0x00, 0x02, 0xFF, 0x00, 0x00, 0x00,	// interface 0: vendor class, 2 endpoints
	0x07, 0x05, 0x81, 0x02, 0x40, 0x00, 0x00,				// endpoint 0x81: bulk IN, 64 bytes
	0x07, 0x05, 0x02, 0x02, 0x40, 0x00, 0x00				// endpoint 0x02: bulk OUT, 64 bytes
};


constexpr uint8 VendorBytesHighSpeed[] = {
	0x09, 0x02, 0x20, 0x00, 0x01, 0x01, 0x00, 0x80, 0x32,	// configuration: the same header as at full speed
	0x09, 0x04, 0x00, 0x00, 0x02, 0xFF, 0x00, 0x00, 0x00,	// interface 0: the same
	0x07, 0x05, 0x81, 0x02, 0x00, 0x02, 0x00,				// endpoint 0x81: bulk IN, 512 bytes
	0x07, 0x05, 0x02, 0x02, 0x00, 0x02, 0x00				// endpoint 0x02: bulk OUT, 512 bytes
};


// The other-speed forms of the vendor chain: the same bytes with bDescriptorType 7.
constexpr uint8 VendorOtherSpeedAtFullSpeed[] = {
	0x09, 0x07, 0x20, 0x00, 0x01, 0x01, 0x00, 0x80, 0x32,
	0x09, 0x04, 0x00, 0x00, 0x02, 0xFF, 0x00, 0x00, 0x00,
	0x07, 0x05, 0x81, 0x02, 0x00, 0x02, 0x00,
	0x07, 0x05, 0x02, 0x02, 0x00, 0x02, 0x00
};


constexpr uint8 VendorOtherSpeedAtHighSpeed[] = {
	0x09, 0x07, 0x20, 0x00, 0x01, 0x01, 0x00, 0x80, 0x32,
	0x09, 0x04, 0x00, 0x00, 0x02, 0xFF, 0x00, 0x00, 0x00,
	0x07, 0x05, 0x81, 0x02, 0x40, 0x00, 0x00,
	0x07, 0x05, 0x02, 0x02, 0x40, 0x00, 0x00
};


// The device qualifier of the vendor chain: bcdUsb 2.00, class per interface, 64-byte control packet, one configuration.
constexpr uint8 VendorQualifier[] = {
	0x0A, 0x06, 0x00, 0x02, 0x00, 0x00, 0x00, 0x40, 0x01, 0x00
};


// The vendor chain: the builder under test. HighSpeed() adds the high-speed forms; the other chain has none.
using HsVendorUsb = UsbDescriptors<+[] {
	return UsbDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0001)
		.DeviceRelease(0x0100)
		.Manufacturer("Sim")
		.Product("HighSpeed")
		.SerialNumber("1")
		.HighSpeed()
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbVendorBuilder().BulkIn(0x81).BulkOut(0x02)));
}>;


using FullSpeedOnlyUsb = UsbDescriptors<+[] {
	return UsbDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0001)
		.DeviceRelease(0x0100)
		.Manufacturer("Sim")
		.Product("FullSpeed")
		.SerialNumber("1")
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbVendorBuilder().BulkIn(0x81).BulkOut(0x02)));
}>;


// The sim fixture's endpoints, with the high-speed forms of the SimDescriptors configuration. The device descriptor is SimDescriptors'
// (bcdUsb 2.01), so the qualifier carries 0x0201.
constexpr uint8 SimHighSpeedConfiguration[] = {
	0x09, 0x02, 0x20, 0x00, 0x01, 0x01, 0x00, 0x80, 0x32,	// configuration: 32 bytes, 1 interface, value 1, 100 mA
	0x09, 0x04, 0x00, 0x00, 0x02, 0xFF, 0x00, 0x00, 0x00,	// interface 0: vendor class, 2 endpoints
	0x07, 0x05, 0x81, 0x02, 0x00, 0x02, 0x00,				// endpoint 0x81: bulk IN, 512 bytes
	0x07, 0x05, 0x01, 0x02, 0x00, 0x02, 0x00				// endpoint 0x01: bulk OUT, 512 bytes
};


constexpr uint8 SimOtherSpeedAtFullSpeed[] = {
	0x09, 0x07, 0x20, 0x00, 0x01, 0x01, 0x00, 0x80, 0x32,	// the high-speed configuration with type 7
	0x09, 0x04, 0x00, 0x00, 0x02, 0xFF, 0x00, 0x00, 0x00,
	0x07, 0x05, 0x81, 0x02, 0x00, 0x02, 0x00,
	0x07, 0x05, 0x01, 0x02, 0x00, 0x02, 0x00
};


constexpr uint8 SimOtherSpeedAtHighSpeed[] = {
	0x09, 0x07, 0x20, 0x00, 0x01, 0x01, 0x00, 0x80, 0x32,	// the full-speed configuration (SimDescriptors) with type 7
	0x09, 0x04, 0x00, 0x00, 0x02, 0xFF, 0x00, 0x00, 0x00,
	0x07, 0x05, 0x81, 0x02, 0x40, 0x00, 0x00,
	0x07, 0x05, 0x01, 0x02, 0x40, 0x00, 0x00
};


constexpr uint8 SimQualifier[] = {
	0x0A, 0x06, 0x01, 0x02, 0x00, 0x00, 0x00, 0x40, 0x01, 0x00
};


// The high-speed forms of the sim set, checked by the function the builder names for its own sets.
constexpr UsbHighSpeedDescriptors SimHighSpeedForms = {
	SimHighSpeedConfiguration,
	SimOtherSpeedAtFullSpeed,
	SimOtherSpeedAtHighSpeed,
	SimQualifier,
	&UsbCheckHighSpeedForms,
	&UsbAnswerHighSpeedDescriptor
};


// The sim descriptor set with the high-speed forms added after its existing fields.
constexpr UsbDescriptorSet HighSpeedSet = {
	SimDescriptors::DeviceDescriptor,
	SimDescriptors::ConfigurationDescriptor,
	SimDescriptors::StringTable,
	SimDescriptors::BosDescriptor,
	SimDescriptors::VendorRequests,
	false,
	{},
	&SimHighSpeedForms
};


// The function of the core tests. It owns no endpoints, so the bus does not need a packet size for it, and it records the speed its
// OnConfigured() sees.
class SpeedFunction : public UsbFunction {
public:
	uint32 configureCount = 0;
	UsbSpeed seenSpeed = UsbSpeed::Low;


	SpeedFunction(std::span<const uint8> interfaces, std::span<const uint8> endpoints)
		: UsbFunction(interfaces, endpoints) {
	}


	ResultStatus OnConfigured(UsbDeviceContext& context) override {
		configureCount++;
		seenSpeed = context.Speed();
		return ResultStatus::ok;
	}
};


// A device on the high-speed set with the speed-recording function, attached as an application attaches it.
struct HighSpeedFixture {
	SimUsbDeviceAdapter sim;
	SpeedFunction function;
	std::array<UsbFunction*, 1> functions;
	UsbDevice device;


	explicit HighSpeedFixture(const UsbDescriptorSet& set)
		: function(SimFixtureData::Interfaces, SimFixtureData::Endpoints),
		  functions{ &function },
		  device(sim, set, functions) {
	}


	ResultStatus Start(bool highSpeed) {
		UsbDeviceAdapter::Parameters parameters;
		parameters.highSpeed = highSpeed;
		return device.Start(parameters);
	}
};


void ExpectIn(SimUsbDeviceAdapter& sim, const UsbSetupBytes& setup, std::span<const uint8> expected) {
	std::array<uint8, 256> in = {};
	uint32 received = 0;
	SIM_EXPECT_EQ(SimHost::Control(sim, setup, std::span<const uint8>(), in, received), ResultStatus::ok);
	SIM_EXPECT(SimHost::SameBytes(std::span<const uint8>(in).first(received), expected));
}


void ExpectStall(SimUsbDeviceAdapter& sim, const UsbSetupBytes& setup) {
	std::array<uint8, 256> in = {};
	uint32 received = 0;
	SIM_EXPECT_EQ(SimHost::Control(sim, setup, std::span<const uint8>(), in, received), ResultStatus::accessError);
}


// GET_DESCRIPTOR of the three speed descriptors: the qualifier (type 6), the other-speed configuration (type 7) and the configuration (type 2).
UsbSetupBytes QualifierRequest() {
	return SimHost::MakeSetup(0x80, 6, 0x0600, 0x0000, 255);
}


UsbSetupBytes OtherSpeedRequest() {
	return SimHost::MakeSetup(0x80, 6, 0x0700, 0x0000, 255);
}


UsbSetupBytes ConfigurationRequest() {
	return SimHost::MakeSetup(0x80, 6, 0x0200, 0x0000, 255);
}


// Enumerates the device at the speed the bus reset gives: the reset, SET_ADDRESS 5, and SET_CONFIGURATION 1.
void Enumerate(HighSpeedFixture& fixture, UsbSpeed speed) {
	fixture.sim.InjectBusReset(speed);
	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x00, 5, 5, 0x0000, 0)), ResultStatus::ok);
	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x00, 9, 1, 0x0000, 0)), ResultStatus::ok);
}


}


// The bulk endpoints of the chain: 512 bytes in the high-speed configuration, 64 in the full-speed one, and the same bytes elsewhere.
void TestBuilderConfigurationBytes() {
	SIM_EXPECT(SimHost::SameBytes(std::span<const uint8>(HsVendorUsb::Configuration), std::span<const uint8>(VendorBytesFullSpeed)));
	SIM_EXPECT(SimHost::SameBytes(std::span<const uint8>(HsVendorUsb::HighSpeedConfiguration), std::span<const uint8>(VendorBytesHighSpeed)));
	SIM_EXPECT_EQ(HsVendorUsb::HighSpeedConfiguration.size(), 32);
	SIM_EXPECT_EQ(HsVendorUsb::HighSpeedConfiguration[2], 0x20);
	SIM_EXPECT_EQ(HsVendorUsb::HighSpeedConfiguration[3], 0x00);
}


void TestBuilderOtherSpeedAndQualifierBytes() {
	SIM_EXPECT(SimHost::SameBytes(std::span<const uint8>(HsVendorUsb::OtherSpeedConfigurationAtFullSpeed), std::span<const uint8>(VendorOtherSpeedAtFullSpeed)));
	SIM_EXPECT(SimHost::SameBytes(std::span<const uint8>(HsVendorUsb::OtherSpeedConfigurationAtHighSpeed), std::span<const uint8>(VendorOtherSpeedAtHighSpeed)));
	SIM_EXPECT_EQ(HsVendorUsb::OtherSpeedConfigurationAtFullSpeed.size(), 32);
	SIM_EXPECT_EQ(HsVendorUsb::OtherSpeedConfigurationAtHighSpeed.size(), 32);
	SIM_EXPECT(SimHost::SameBytes(std::span<const uint8>(HsVendorUsb::DeviceQualifier), std::span<const uint8>(VendorQualifier)));
	SIM_EXPECT(HsVendorUsb::Set.highSpeed != nullptr);
	SIM_EXPECT(SimHost::SameBytes(HsVendorUsb::HighSpeed.deviceQualifier, std::span<const uint8>(VendorQualifier)));
	SIM_EXPECT(SimHost::SameBytes(HsVendorUsb::HighSpeed.configuration, std::span<const uint8>(VendorBytesHighSpeed)));
	SIM_EXPECT(HsVendorUsb::HighSpeed.check == &UsbCheckHighSpeedForms);
	SIM_EXPECT(HsVendorUsb::HighSpeed.answer == &UsbAnswerHighSpeedDescriptor);
}


// A device without HighSpeed() has none of the high-speed bytes: the arrays are of zero size, and the set's spans are empty.
void TestWithoutHighSpeedHasNoForms() {
	SIM_EXPECT_EQ(FullSpeedOnlyUsb::HighSpeedConfiguration.size(), 0);
	SIM_EXPECT_EQ(FullSpeedOnlyUsb::OtherSpeedConfigurationAtFullSpeed.size(), 0);
	SIM_EXPECT_EQ(FullSpeedOnlyUsb::OtherSpeedConfigurationAtHighSpeed.size(), 0);
	SIM_EXPECT_EQ(FullSpeedOnlyUsb::DeviceQualifier.size(), 0);
	SIM_EXPECT(FullSpeedOnlyUsb::Set.highSpeed == nullptr);
	SIM_EXPECT(SimHost::SameBytes(std::span<const uint8>(FullSpeedOnlyUsb::Configuration), std::span<const uint8>(VendorBytesFullSpeed)));
}


// bInterval of an interrupt endpoint at high speed is the exponent of the largest power of two not above 8 times the full-speed frames.
// The values are constant expressions: a call to UsbHighSpeedInterval() at run time would reach its Require() check as a call, which
// has no definition.
void TestInterruptIntervalExponent() {
	constexpr uint8 one = UsbHighSpeedInterval(1);
	constexpr uint8 ten = UsbHighSpeedInterval(10);
	constexpr uint8 thirtyTwo = UsbHighSpeedInterval(32);
	constexpr uint8 maximum = UsbHighSpeedInterval(255);
	SIM_EXPECT_EQ(one, 4);
	SIM_EXPECT_EQ(ten, 7);
	SIM_EXPECT_EQ(thirtyTwo, 9);
	SIM_EXPECT_EQ(maximum, 11);
}


// The derivation on a hand-made configuration: the interrupt endpoint keeps its packet size and takes the high-speed bInterval at byte 6
// of the endpoint (9 bytes of configuration, 9 of interface, then 6). The 9-byte audio-form bulk endpoint takes 512 in the same field.
void TestDerivedEndpointBytes() {
	constexpr std::array<uint8, 7> interrupt = MakeUsbEndpointDescriptor(0x83, UsbEndpointType::Interrupt, 16, 10);
	constexpr std::array<uint8, 25> interruptConfiguration = MakeUsbConfigurationDescriptor(1, 0, false, false, 50, HsVendorInterface, interrupt);
	constexpr std::array<uint8, 25> highSpeed = UsbHighSpeedConfiguration(interruptConfiguration);
	SIM_EXPECT_EQ(interruptConfiguration[24], 10);
	SIM_EXPECT_EQ(highSpeed[24], 7);
	SIM_EXPECT_EQ(highSpeed[22], 16);
	SIM_EXPECT_EQ(highSpeed[23], 0);

	constexpr std::array<uint8, 9> audioBulk = MakeUsbAudioEndpointDescriptor(0x01, UsbEndpointType::Bulk, 64, 0);
	constexpr std::array<uint8, 27> audioConfiguration = MakeUsbConfigurationDescriptor(1, 0, false, false, 50, HsVendorInterface, audioBulk);
	constexpr std::array<uint8, 27> audioHighSpeed = UsbHighSpeedConfiguration(audioConfiguration);
	SIM_EXPECT_EQ(audioConfiguration[22], 64);
	SIM_EXPECT_EQ(audioHighSpeed[22], 0x00);
	SIM_EXPECT_EQ(audioHighSpeed[23], 0x02);
	SIM_EXPECT_EQ(audioHighSpeed[24], 0x00);
	SIM_EXPECT_EQ(audioHighSpeed[25], 0x00);
	SIM_EXPECT_EQ(audioHighSpeed[26], 0x00);
}


// The full-speed-only device stalls the requests that name a second speed, and answers the configuration as before.
void TestFullSpeedDeviceStallsSecondSpeed() {
	DeviceFixture fixture;
	SIM_EXPECT_EQ(fixture.Start(), ResultStatus::ok);
	fixture.sim.InjectBusReset();

	ExpectStall(fixture.sim, QualifierRequest());
	ExpectStall(fixture.sim, OtherSpeedRequest());
	ExpectIn(fixture.sim, ConfigurationRequest(), SimDescriptors::ConfigurationDescriptor);

	// A full-speed device that sees a High reset (only possible on the sim) still has no second speed.
	fixture.sim.InjectBusReset(UsbSpeed::High);
	ExpectStall(fixture.sim, QualifierRequest());
	ExpectStall(fixture.sim, OtherSpeedRequest());
	ExpectIn(fixture.sim, ConfigurationRequest(), SimDescriptors::ConfigurationDescriptor);
}


// A device with the high-speed set on a port that cannot enumerate at high speed is not high-speed capable. Its qualifier and
// other-speed configuration stall, as they do for any full-speed device, and its configuration is the full-speed one.
void TestHighSpeedSetOnFullSpeedPort() {
	HighSpeedFixture fixture(HighSpeedSet);
	SIM_EXPECT_EQ(fixture.Start(false), ResultStatus::ok);
	fixture.sim.InjectBusReset(UsbSpeed::Full);

	ExpectStall(fixture.sim, QualifierRequest());
	ExpectStall(fixture.sim, OtherSpeedRequest());
	ExpectIn(fixture.sim, ConfigurationRequest(), SimDescriptors::ConfigurationDescriptor);
}


// The high-speed device at Full: the qualifier, and the high-speed configuration as the other-speed one.
void TestHighSpeedDeviceAtFullSpeed() {
	HighSpeedFixture fixture(HighSpeedSet);
	SIM_EXPECT_EQ(fixture.Start(true), ResultStatus::ok);
	fixture.sim.InjectBusReset(UsbSpeed::Full);

	ExpectIn(fixture.sim, QualifierRequest(), SimQualifier);
	ExpectIn(fixture.sim, OtherSpeedRequest(), SimOtherSpeedAtFullSpeed);
	ExpectIn(fixture.sim, ConfigurationRequest(), SimDescriptors::ConfigurationDescriptor);
}


// The high-speed device at High: the configuration is the high-speed one, and the other-speed configuration is the full-speed one with type 7.
void TestHighSpeedDeviceAtHighSpeed() {
	HighSpeedFixture fixture(HighSpeedSet);
	SIM_EXPECT_EQ(fixture.Start(true), ResultStatus::ok);
	fixture.sim.InjectBusReset(UsbSpeed::High);

	ExpectIn(fixture.sim, ConfigurationRequest(), SimHighSpeedConfiguration);
	ExpectIn(fixture.sim, OtherSpeedRequest(), SimOtherSpeedAtHighSpeed);
	ExpectIn(fixture.sim, QualifierRequest(), SimQualifier);
}


// The speed a function sees in OnConfigured() is the speed of the reset that enumerated the device.
void TestFunctionSeesResetSpeed() {
	HighSpeedFixture high(HighSpeedSet);
	SIM_EXPECT_EQ(high.Start(true), ResultStatus::ok);
	Enumerate(high, UsbSpeed::High);
	SIM_EXPECT_EQ(high.function.configureCount, 1);
	SIM_EXPECT(high.function.seenSpeed == UsbSpeed::High);

	HighSpeedFixture full(HighSpeedSet);
	SIM_EXPECT_EQ(full.Start(true), ResultStatus::ok);
	Enumerate(full, UsbSpeed::Full);
	SIM_EXPECT_EQ(full.function.configureCount, 1);
	SIM_EXPECT(full.function.seenSpeed == UsbSpeed::Full);
}


// Start() with highSpeed set on a set with no high-speed forms is invalidParameter, and the adapter is not touched.
void TestHighSpeedParameterNeedsHighSpeedSet() {
	DeviceFixture fixture;
	UsbDeviceAdapter::Parameters parameters;
	parameters.highSpeed = true;
	SIM_EXPECT_EQ(fixture.device.Start(parameters), ResultStatus::invalidParameter);
	SIM_EXPECT(!fixture.sim.IsConnected());
	SIM_EXPECT(!fixture.sim.GetParameters().highSpeed);
}


// A set whose other-speed configuration has the wrong type, or whose wTotalLength is not its size, is refused by Start().
void TestHighSpeedSetChecksOtherSpeed() {
	constexpr uint8 wrongType[] = {
		0x09, 0x02, 0x20, 0x00, 0x01, 0x01, 0x00, 0x80, 0x32,
		0x09, 0x04, 0x00, 0x00, 0x02, 0xFF, 0x00, 0x00, 0x00,
		0x07, 0x05, 0x81, 0x02, 0x00, 0x02, 0x00,
		0x07, 0x05, 0x01, 0x02, 0x00, 0x02, 0x00
	};
	UsbHighSpeedDescriptors badTypeForms = SimHighSpeedForms;
	badTypeForms.otherSpeedConfigurationAtFullSpeed = wrongType;
	UsbDescriptorSet badType = HighSpeedSet;
	badType.highSpeed = &badTypeForms;
	HighSpeedFixture typed(badType);
	SIM_EXPECT_EQ(typed.Start(true), ResultStatus::invalidParameter);

	constexpr uint8 shortLength[] = {
		0x09, 0x07, 0x20, 0x00, 0x01, 0x01, 0x00, 0x80, 0x32,
		0x09, 0x04, 0x00, 0x00, 0x02, 0xFF, 0x00, 0x00, 0x00,
		0x07, 0x05, 0x81, 0x02, 0x40, 0x00, 0x00
	};
	UsbHighSpeedDescriptors badLengthForms = SimHighSpeedForms;
	badLengthForms.otherSpeedConfigurationAtHighSpeed = shortLength;
	UsbDescriptorSet badLength = HighSpeedSet;
	badLength.highSpeed = &badLengthForms;
	HighSpeedFixture sized(badLength);
	SIM_EXPECT_EQ(sized.Start(true), ResultStatus::invalidParameter);
}


// The simulator accepts bulk 512 only after a High reset of a high-speed port, and interrupt packets up to 1024 with highSpeed set.
void TestSimulatorHighSpeedSizes() {
	SimUsbDeviceAdapter sim;
	UsbDeviceAdapter::Parameters parameters;
	parameters.highSpeed = true;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
	sim.InjectBusReset(UsbSpeed::Full);
	UsbDeviceAdapter::EndpointConfig bulk;
	bulk.address = 0x81;
	bulk.type = UsbEndpointType::Bulk;
	bulk.maxPacketSize = 512;
	SIM_EXPECT_EQ(sim.OpenEndpoint(bulk), ResultStatus::invalidParameter);

	sim.InjectBusReset(UsbSpeed::High);
	SIM_EXPECT_EQ(sim.OpenEndpoint(bulk), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.CloseEndpoint(0x81), ResultStatus::ok);

	UsbDeviceAdapter::EndpointConfig interrupt;
	interrupt.address = 0x82;
	interrupt.type = UsbEndpointType::Interrupt;
	interrupt.maxPacketSize = 128;
	SIM_EXPECT_EQ(sim.OpenEndpoint(interrupt), ResultStatus::ok);
}


int main() {
	TestBuilderConfigurationBytes();
	TestBuilderOtherSpeedAndQualifierBytes();
	TestWithoutHighSpeedHasNoForms();
	TestInterruptIntervalExponent();
	TestDerivedEndpointBytes();
	TestFullSpeedDeviceStallsSecondSpeed();
	TestHighSpeedSetOnFullSpeedPort();
	TestHighSpeedDeviceAtFullSpeed();
	TestHighSpeedDeviceAtHighSpeed();
	TestFunctionSeesResetSpeed();
	TestHighSpeedParameterNeedsHighSpeedSet();
	TestHighSpeedSetChecksOtherSpeed();
	TestSimulatorHighSpeedSizes();
	return SimTest::Finish("TestHighSpeed");
}
