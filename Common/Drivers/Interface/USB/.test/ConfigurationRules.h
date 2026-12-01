#pragma once
#include <VHAL.h>
#include "DeviceFixture.h"
#include "Descriptors.h"
#include "SimAssert.h"
#include "SimHost.h"
#include <array>
#include <span>

// Configuration: SET_CONFIGURATION with 0, a repeated and an unknown value, a configuration that fails half-way, the
// GET_CONFIGURATION, GET_INTERFACE and SET_INTERFACE requests, and a bus reset while configured. The rules are templated over
// the adapter; the simulator's file also runs the two rules that need the simulator alone.


namespace ConfigurationRules {


constexpr uint8 FirstInterfaces[] = {
	0
};


constexpr uint8 FirstEndpoints[] = {
	0x81,
	0x01
};


constexpr uint8 SecondInterfaces[] = {
	1
};


constexpr uint8 SecondEndpoints[] = {
	0x82,
	0x02
};


// The simulator's device descriptor with another bcdUSB. The bcdUSB bytes are shifted here, not taken from ByteConverter: the descriptor
// the device sends is compared with these bytes, so they are written independently of the code under test.
constexpr std::array<uint8, 18> WithUsbVersion(uint16 usbVersion) {
	std::array<uint8, 18> bytes{};
	for (std::size_t i = 0; i < bytes.size(); i++) {
		bytes[i] = SimDescriptors::DeviceDescriptor[i];
	}
	bytes[2] = static_cast<uint8>(usbVersion);
	bytes[3] = static_cast<uint8>(usbVersion >> 8);
	return bytes;
}


constexpr std::array<uint8, 18> UsbTwoZeroDevice = WithUsbVersion(0x0200);


// The adapter is any type with the scripted-host calls of the contract, the simulator or a port's register model.
template<typename Adapter>
void ExpectIn(Adapter& sim, const USBSetupBytes& setup, std::span<const uint8> expected) {
	std::array<uint8, 256> in = {};
	uint32 received = 0;
	SIM_EXPECT_EQ(SimHost::Control(sim, setup, std::span<const uint8>(), in, received), ResultStatus::ok);
	SIM_EXPECT(SimHost::SameBytes(std::span<const uint8>(in).first(received), expected));
}


template<typename Adapter>
void ExpectStall(Adapter& sim, const USBSetupBytes& setup) {
	std::array<uint8, 256> in = {};
	uint32 received = 0;
	SIM_EXPECT_EQ(SimHost::Control(sim, setup, std::span<const uint8>(), in, received), ResultStatus::accessError);
}


template<typename Adapter>
void ConfigureTo(DeviceFixtureOf<Adapter>& fixture) {
	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x00, 5, 5, 0x0000, 0)), ResultStatus::ok);
	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x00, 9, 1, 0x0000, 0)), ResultStatus::ok);
}


template<typename Adapter>
void TestSetConfigurationValues() {
	DeviceFixtureOf<Adapter> fixture;
	SIM_EXPECT_EQ(fixture.Start(), ResultStatus::ok);
	fixture.sim.InjectBusReset();
	ConfigureTo(fixture);
	SIM_EXPECT_EQ(fixture.device.GetConfigurationValue(), 1);
	SIM_EXPECT_EQ(fixture.function.configureCount, 1);

	// A repeat of the same value deconfigures first, then configures again.
	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x00, 9, 1, 0x0000, 0)), ResultStatus::ok);
	SIM_EXPECT_EQ(fixture.function.deconfigureCount, 1);
	SIM_EXPECT_EQ(fixture.function.configureCount, 2);
	SIM_EXPECT_EQ(fixture.device.GetState(), USBDeviceState::Configured);

	// SET_CONFIGURATION 0 deconfigures: the function drops its work, the endpoints close, endpoint 0 stays open. The OUT transfer of
	// the function is checked at the host's packet, not at the register: a port may defer the transfer until the disable of the
	// repeated configuration completes, and the core completes that disable at the host's token. The host's zero-length packet is
	// accepted, which is what an armed transfer does.
	SIM_EXPECT(fixture.sim.HostOut(0x01, std::span<const uint8>()).IsOk());
	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x00, 9, 0, 0x0000, 0)), ResultStatus::ok);
	SIM_EXPECT_EQ(fixture.function.deconfigureCount, 2);
	SIM_EXPECT_EQ(fixture.device.GetState(), USBDeviceState::Address);
	SIM_EXPECT_EQ(fixture.device.GetConfigurationValue(), 0);
	SIM_EXPECT(fixture.sim.FindEndpoint(0x81) == nullptr);
	SIM_EXPECT(fixture.sim.FindEndpoint(0x01) == nullptr);
	SIM_EXPECT(!fixture.sim.HasArmedTransfer(0x01));
	SIM_EXPECT(fixture.sim.FindEndpoint(0x80) != nullptr);

	// Zero again when not configured: nothing is deconfigured twice.
	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x00, 9, 0, 0x0000, 0)), ResultStatus::ok);
	SIM_EXPECT_EQ(fixture.function.deconfigureCount, 2);

	// Only the value of the descriptor is accepted, so 2 stalls.
	ExpectStall(fixture.sim, SimHost::MakeSetup(0x00, 9, 2, 0x0000, 0));
	SIM_EXPECT_EQ(fixture.device.GetState(), USBDeviceState::Address);
}


template<typename Adapter>
void TestBusResetWhileConfigured() {
	DeviceFixtureOf<Adapter> fixture;
	SIM_EXPECT_EQ(fixture.Start(), ResultStatus::ok);
	fixture.sim.InjectBusReset();
	ConfigureTo(fixture);

	// A bus reset resets the function and closes its endpoints, but it does not call OnDeconfigured.
	fixture.sim.InjectBusReset();
	SIM_EXPECT_EQ(fixture.function.busResetCount, 2);
	SIM_EXPECT_EQ(fixture.function.deconfigureCount, 0);
	SIM_EXPECT_EQ(fixture.device.GetState(), USBDeviceState::Default);
	SIM_EXPECT_EQ(fixture.device.GetConfigurationValue(), 0);
	SIM_EXPECT(fixture.sim.FindEndpoint(0x81) == nullptr);
}


template<typename Adapter>
void TestGetConfigurationAndStates() {
	DeviceFixtureOf<Adapter> fixture;
	SIM_EXPECT_EQ(fixture.Start(), ResultStatus::ok);
	fixture.sim.InjectBusReset();

	// GET_CONFIGURATION is answered in the Address and Configured states only.
	ExpectStall(fixture.sim, SimHost::MakeSetup(0x80, 8, 0x0000, 0x0000, 1));
	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x00, 5, 5, 0x0000, 0)), ResultStatus::ok);
	ExpectIn(fixture.sim, SimHost::MakeSetup(0x80, 8, 0x0000, 0x0000, 1), std::array<uint8, 1>{ 0x00 });
	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x00, 9, 1, 0x0000, 0)), ResultStatus::ok);
	ExpectIn(fixture.sim, SimHost::MakeSetup(0x80, 8, 0x0000, 0x0000, 1), std::array<uint8, 1>{ 0x01 });

	// GET_INTERFACE: the owned interface answers its alternate setting, an unowned one stalls.
	ExpectIn(fixture.sim, SimHost::MakeSetup(0x81, 10, 0x0000, 0x0000, 1), std::array<uint8, 1>{ 0x00 });
	ExpectStall(fixture.sim, SimHost::MakeSetup(0x81, 10, 0x0000, 0x0005, 1));

	// SET_INTERFACE: alternate 0 is the only one this function has, so 1 stalls and 0 is accepted.
	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x01, 11, 0x0000, 0x0000, 0)), ResultStatus::ok);
	ExpectStall(fixture.sim, SimHost::MakeSetup(0x01, 11, 0x0001, 0x0000, 0));
	ExpectStall(fixture.sim, SimHost::MakeSetup(0x01, 11, 0x0000, 0x0005, 0));

	// GET_STATUS of an owned interface answers two zero bytes.
	ExpectIn(fixture.sim, SimHost::MakeSetup(0x81, 0, 0x0000, 0x0000, 2), std::array<uint8, 2>{ 0x00, 0x00 });
	ExpectStall(fixture.sim, SimHost::MakeSetup(0x81, 0, 0x0000, 0x0005, 2));

	// Back in Address, the interface requests need Configured.
	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x00, 9, 0, 0x0000, 0)), ResultStatus::ok);
	ExpectStall(fixture.sim, SimHost::MakeSetup(0x81, 10, 0x0000, 0x0000, 1));
	ExpectStall(fixture.sim, SimHost::MakeSetup(0x01, 11, 0x0000, 0x0000, 0));
	SIM_EXPECT_EQ(fixture.device.GetErrorCount(), 0);
}




template<typename Adapter>
void RunAll() {
	TestSetConfigurationValues<Adapter>();
	TestBusResetWhileConfigured<Adapter>();
	TestGetConfigurationAndStates<Adapter>();
}


// Runs every configuration rule of the set on the adapter. The name is the label of the test program's summary.
template<typename Adapter>
int Run(const char* testName) {
	RunAll<Adapter>();
	return SimTest::Finish(testName);
}


}
