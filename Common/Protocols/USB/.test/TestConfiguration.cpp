#include <VHAL.h>
#include "ConfigurationRules.h"
#include "DeviceFixture.h"
#include "Descriptors.h"
#include "SimAssert.h"
#include "SimHost.h"
#include "SimUSBDeviceAdapter.h"
#include <array>
#include <span>


using namespace ConfigurationRules;


// The two rules that stay on the simulator. The first one needs a second function that fails its configure, which the port tests do
// not model; the second one checks a BOS descriptor against the bcdUSB of the set, which the device layer decides for every port.
// They are not templated, so the G4 and F4 programs do not carry them.


void TestFailingOnConfiguredRollsBack() {
	SimUSBDeviceAdapter sim;
	TestFunction first(FirstInterfaces, FirstEndpoints, 0x81, 0x01);
	TestFunction second(SecondInterfaces, SecondEndpoints, 0x82, 0x02);
	second.failConfigure = true;
	std::array<USBFunction*, 2> functions = { &first, &second };
	USBDevice device(sim, SimDescriptors::CompositeSet, functions);

	SIM_EXPECT_EQ(device.Start(USBDeviceAdapter::Parameters()), ResultStatus::ok);
	sim.InjectBusReset();
	SIM_EXPECT_EQ(SimHost::Control(sim, SimHost::MakeSetup(0x00, 5, 5, 0x0000, 0)), ResultStatus::ok);

	// The second function fails. The first one is already configured, so it is deconfigured again, the endpoints close and
	// the request stalls. The device is left in Address with configuration 0.
	ExpectStall(sim, SimHost::MakeSetup(0x00, 9, 1, 0x0000, 0));
	SIM_EXPECT_EQ(first.configureCount, 1);
	SIM_EXPECT_EQ(first.deconfigureCount, 1);
	SIM_EXPECT_EQ(second.deconfigureCount, 0);
	SIM_EXPECT_EQ(device.GetState(), USBDeviceState::Address);
	SIM_EXPECT_EQ(device.GetConfigurationValue(), 0);
	SIM_EXPECT(sim.FindEndpoint(0x81) == nullptr);
	SIM_EXPECT(sim.FindEndpoint(0x82) == nullptr);

	// Once the second function works, the same request configures both.
	second.failConfigure = false;
	SIM_EXPECT_EQ(SimHost::Control(sim, SimHost::MakeSetup(0x00, 9, 1, 0x0000, 0)), ResultStatus::ok);
	SIM_EXPECT_EQ(device.GetState(), USBDeviceState::Configured);
	SIM_EXPECT_EQ(first.configureCount, 2);
	SIM_EXPECT_EQ(second.configureCount, 2);
	SIM_EXPECT(sim.FindEndpoint(0x82) != nullptr);
	SIM_EXPECT(sim.FindEndpoint(0x02) != nullptr);
}


// Hosts ask for the BOS only from bcdUSB 2.01 on, so a set with a BOS behind bcdUSB 2.00 is refused at Start(). The same
// device descriptor without a BOS starts.
void TestBosNeedsUsbTwoZeroOne() {
	const USBDescriptorSet withBos = {
		UsbTwoZeroDevice,
		SimDescriptors::ConfigurationDescriptor,
		SimDescriptors::StringTable,
		SimDescriptors::BosDescriptor,
		SimDescriptors::VendorRequests
	};
	const USBDescriptorSet withoutBos = {
		UsbTwoZeroDevice,
		SimDescriptors::ConfigurationDescriptor,
		SimDescriptors::StringTable,
		std::span<const uint8>(),
		std::span<const USBVendorDescriptor>()
	};

	SimUSBDeviceAdapter refusedSim;
	TestFunction refusedFunction(FirstInterfaces, FirstEndpoints, 0x81, 0x01);
	std::array<USBFunction*, 1> refusedFunctions = { &refusedFunction };
	USBDevice refused(refusedSim, withBos, refusedFunctions);
	SIM_EXPECT_EQ(refused.Start(USBDeviceAdapter::Parameters()), ResultStatus::invalidParameter);

	SimUSBDeviceAdapter startedSim;
	TestFunction startedFunction(FirstInterfaces, FirstEndpoints, 0x81, 0x01);
	std::array<USBFunction*, 1> startedFunctions = { &startedFunction };
	USBDevice started(startedSim, withoutBos, startedFunctions);
	SIM_EXPECT_EQ(started.Start(USBDeviceAdapter::Parameters()), ResultStatus::ok);
}


int main() {
	ConfigurationRules::RunAll<SimUSBDeviceAdapter>();
	TestFailingOnConfiguredRollsBack();
	TestBosNeedsUsbTwoZeroOne();
	return SimTest::Finish("TestConfiguration");
}
