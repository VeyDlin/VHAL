#pragma once
#include <VHAL.h>
#include <Drivers/Interface/USB/Device/USBDevice.h>
#include "Descriptors.h"
#include "SimUSBDeviceAdapter.h"
#include "TestFunction.h"
#include <array>


namespace SimFixtureData {


inline constexpr uint8 Interfaces[] = {
	0
};


inline constexpr uint8 Endpoints[] = {
	0x81,
	0x01
};


}


// One device with a single TestFunction (bulk 0x81 and 0x01) on the simple descriptor set. Start() attaches it the way an
// application does. A test injects its own bus reset, so each test chooses its enumeration order.
// The adapter is any type with the scripted-host calls of the contract. DeviceFixture below is the simulator's instance.
template<typename Adapter>
struct DeviceFixtureOf {
	Adapter sim;
	TestFunction function;
	std::array<USBFunction*, 1> functions;
	USBDevice device;


	DeviceFixtureOf()
		: DeviceFixtureOf(SimDescriptors::SimpleSet) {
	}


	// A set with the same function layout (one interface, bulk 0x81 and 0x01), for example SimDescriptors::RemoteWakeupSet.
	explicit DeviceFixtureOf(const USBDescriptorSet& descriptors)
		: function(SimFixtureData::Interfaces, SimFixtureData::Endpoints, 0x81, 0x01),
		  functions{ &function },
		  device(sim, descriptors, functions) {
	}


	ResultStatus Start() {
		return device.Start(USBDeviceAdapter::Parameters());
	}
};


using DeviceFixture = DeviceFixtureOf<SimUSBDeviceAdapter>;
