#pragma once
#include <VHAL.h>
#include "Descriptors.h"
#include "SimAssert.h"
#include "SimHost.h"
#include <Drivers/Interface/USB/Class/Vendor/VendorBulkFunction.h>
#include <Drivers/Interface/USB/Device/USBDevice.h>
#include <array>
#include <span>

// SET_FEATURE and CLEAR_FEATURE have a fixed shape (USB 2.0 sections 9.4.1 and 9.4.9). The device form has wIndex 0 and no data
// stage. The endpoint form has no data stage, and wIndex is the endpoint itself. A request of the wrong shape is stalled, and
// neither the remote wakeup flag nor the endpoint halt changes. The good request that follows still works, so the stall does
// not leave the control pipe stuck.
//
// The rules run on any adapter: Run<Adapter>() with the adapter type, which the thin test file of each port names.


namespace SetFeatureRules {


constexpr uint8 Interfaces[] = {
	0
};


constexpr uint8 Endpoints[] = {
	0x81,
	0x01
};


// Bus powered, remote wakeup advertised (bmAttributes 0xA0). One vendor interface, bulk 0x81 and 0x01.
constexpr uint8 Configuration[] = {
	0x09, 0x02, 0x20, 0x00, 0x01, 0x01, 0x00, 0xA0, 0x32,
	0x09, 0x04, 0x00, 0x00, 0x02, 0xFF, 0x00, 0x00, 0x00,
	0x07, 0x05, 0x81, 0x02, 0x40, 0x00, 0x00,
	0x07, 0x05, 0x01, 0x02, 0x40, 0x00, 0x00
};


using VendorFunction = VendorBulkFunction<100, 256, 2>;


inline USBDescriptorSet MakeSet() {
	USBDescriptorSet set = SimDescriptors::SimpleSet;
	set.configuration = Configuration;
	return set;
}


template<typename Adapter>
struct FixtureOf {
	Adapter sim;
	VendorFunction function;
	std::array<USBFunction*, 1> functions;
	USBDevice device;


	FixtureOf()
		: function(Interfaces, Endpoints),
		  functions{ &function },
		  device(sim, MakeSet(), functions) {
	}


	// Attaches the device and configures it, as a host does.
	void Configure() {
		SIM_EXPECT_EQ(device.Start(USBDeviceAdapter::Parameters()), ResultStatus::ok);
		sim.InjectBusReset();
		SIM_EXPECT_EQ(SimHost::Control(sim, SimHost::MakeSetup(0x00, 5, 5, 0x0000, 0)), ResultStatus::ok);
		SIM_EXPECT_EQ(SimHost::Control(sim, SimHost::MakeSetup(0x00, 9, 1, 0x0000, 0)), ResultStatus::ok);
		SIM_EXPECT_EQ(device.GetState(), USBDeviceState::Configured);
	}
};


// The device form with a non-zero wIndex is refused, for SET_FEATURE and for CLEAR_FEATURE. The flag keeps its value.
template<typename Adapter>
void CheckDeviceWIndexRefused() {
	FixtureOf<Adapter> fixture;
	fixture.Configure();

	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x00, 3, 1, 0x0001, 0)), ResultStatus::accessError);
	SIM_EXPECT(!fixture.device.IsRemoteWakeupEnabled());

	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x00, 3, 1, 0x0000, 0)), ResultStatus::ok);
	SIM_EXPECT(fixture.device.IsRemoteWakeupEnabled());

	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x00, 1, 1, 0x0001, 0)), ResultStatus::accessError);
	SIM_EXPECT(fixture.device.IsRemoteWakeupEnabled());
}


// The device form with a data length is refused. The request has no data stage, so a status stage would not match the host.
template<typename Adapter>
void CheckDeviceWLengthRefused() {
	FixtureOf<Adapter> fixture;
	fixture.Configure();

	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x00, 3, 1, 0x0000, 2)), ResultStatus::accessError);
	SIM_EXPECT(!fixture.device.IsRemoteWakeupEnabled());

	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x00, 3, 1, 0x0000, 0)), ResultStatus::ok);
	SIM_EXPECT(fixture.device.IsRemoteWakeupEnabled());
}


// The endpoint form with a data length is refused, and the halt does not start. The same request with no length halts the
// endpoint, and CLEAR_FEATURE with no length clears it.
template<typename Adapter>
void CheckEndpointWLengthRefused() {
	FixtureOf<Adapter> fixture;
	fixture.Configure();

	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x02, 3, 0, 0x0081, 2)), ResultStatus::accessError);
	SIM_EXPECT(!fixture.sim.IsStalled(0x81));

	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x02, 3, 0, 0x0081, 0)), ResultStatus::ok);
	SIM_EXPECT(fixture.sim.IsStalled(0x81));

	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x02, 1, 0, 0x0081, 2)), ResultStatus::accessError);
	SIM_EXPECT(fixture.sim.IsStalled(0x81));

	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x02, 1, 0, 0x0081, 0)), ResultStatus::ok);
	SIM_EXPECT(!fixture.sim.IsStalled(0x81));
}


// The status stage of an accepted SET_FEATURE is a zero-length IN on endpoint 0 and nothing else: no data stage, so no OUT is armed.
// The device form sets the flag once that stage has started, and the endpoint form halts the endpoint before it. The request ends
// only when the host takes the zero-length packet, and the completion reports 0x80 with no bytes.
template<typename Adapter>
void CheckStatusStage() {
	FixtureOf<Adapter> fixture;
	fixture.Configure();

	uint32 completionsBefore = fixture.sim.GetControlCompletionCount();
	fixture.sim.InjectSetup(SimHost::MakeSetup(0x00, 3, 1, 0x0000, 0));
	SIM_EXPECT(fixture.sim.HasArmedTransfer(USBEndpoint::ControlIn));
	SIM_EXPECT(!fixture.sim.HasArmedTransfer(USBEndpoint::ControlOut));
	SIM_EXPECT(fixture.device.IsRemoteWakeupEnabled());
	SIM_EXPECT_EQ(fixture.sim.GetControlCompletionCount(), completionsBefore);

	uint32 received = 0;
	SIM_EXPECT_EQ(fixture.sim.HostIn(USBEndpoint::ControlIn, std::span<uint8>(), received), ResultStatus::ok);
	SIM_EXPECT_EQ(received, 0);
	SIM_EXPECT_EQ(fixture.sim.GetControlCompletionCount(), completionsBefore + 1);
	typename Adapter::ControlCompletion deviceForm = fixture.sim.GetLastControlCompletion();
	SIM_EXPECT_EQ(deviceForm.address, USBEndpoint::ControlIn);
	SIM_EXPECT_EQ(deviceForm.byteCount, 0);

	// The endpoint form: the halt is on before the status stage is armed, and the status completes with the host's read.
	completionsBefore = fixture.sim.GetControlCompletionCount();
	fixture.sim.InjectSetup(SimHost::MakeSetup(0x02, 3, 0, 0x0081, 0));
	SIM_EXPECT(fixture.sim.IsStalled(0x81));
	SIM_EXPECT(fixture.sim.HasArmedTransfer(USBEndpoint::ControlIn));
	SIM_EXPECT(!fixture.sim.HasArmedTransfer(USBEndpoint::ControlOut));
	SIM_EXPECT_EQ(fixture.sim.GetControlCompletionCount(), completionsBefore);

	SIM_EXPECT_EQ(fixture.sim.HostIn(USBEndpoint::ControlIn, std::span<uint8>(), received), ResultStatus::ok);
	SIM_EXPECT_EQ(fixture.sim.GetControlCompletionCount(), completionsBefore + 1);
	typename Adapter::ControlCompletion endpoint = fixture.sim.GetLastControlCompletion();
	SIM_EXPECT_EQ(endpoint.address, USBEndpoint::ControlIn);
	SIM_EXPECT_EQ(endpoint.byteCount, 0);
	SIM_EXPECT(fixture.sim.IsStalled(0x81));
	SIM_EXPECT_EQ(fixture.device.GetErrorCount(), 0);
}


template<typename Adapter>
void RunAll() {
	CheckDeviceWIndexRefused<Adapter>();
	CheckDeviceWLengthRefused<Adapter>();
	CheckEndpointWLengthRefused<Adapter>();
	CheckStatusStage<Adapter>();
}


// Runs every SET_FEATURE rule on the adapter. The name is the label of the test program's summary.
template<typename Adapter>
int Run(const char* testName) {
	RunAll<Adapter>();
	return SimTest::Finish(testName);
}


}
