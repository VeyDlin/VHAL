#pragma once
#include <VHAL.h>
#include <Adapter/USBDeviceAdapter.h>
#include <Adapter/Utilities/USBTypes.h>
#include "FixedList.h"
#include "SimAssert.h"
#include <array>
#include <cstddef>
#include <span>
#include <string_view>
#include <type_traits>

// The helpers of the USBDeviceAdapter contract rules: the event log, the endpoint configurations and the bring-up of an adapter. The rules
// themselves are in the topic headers (AdapterOpenRules.h and the others), and AdapterRules.h runs them. A fixture is a type with:
//   - Adapter: the adapter under test, which has the scripted-host calls of the contract (Inject*, Host*, and the state reads);
//   - HardwareEndpointCount: the number of endpoints the hardware has, with the endpoint zero;
// The rules check the adapter against USBDeviceAdapter.h. They do not depend on the device core, so a wrong adapter fails them directly.

namespace AdapterRules {


// The events the adapter raised, in order. The callbacks write into fixed lists, so they never allocate.
template<typename Sim>
struct EventLog {
	FixedList<uint8, 64> completionAddresses;
	FixedList<uint32, 64> completionCounts;
	FixedList<USBDeviceAdapter::Error, 16> errors;
	// E for an error, C for a completion, in the order they were raised.
	FixedList<char, 64> order;
	// The device address when the latest completion ran. A pending SET_ADDRESS must already be applied by then.
	uint8 addressAtCompletion = 0;
	uint32 busResets = 0;
	uint32 setups = 0;
	uint32 resumes = 0;
	uint32 frames = 0;
	uint16 lastFrame = 0;
	Sim* sim = nullptr;


	bool AnyOverflow() const {
		return completionAddresses.overflowed || completionCounts.overflowed || errors.overflowed || order.overflowed;
	}


	void OnBusReset(USBSpeed) {
		busResets++;
	}


	void OnSetup(const USBSetupBytes&) {
		setups++;
	}


	void OnTransferComplete(uint8 address, uint32 byteCount) {
		completionAddresses.Push(address);
		completionCounts.Push(byteCount);
		order.Push('C');
		addressAtCompletion = sim->GetAddress();
	}


	void OnError(USBDeviceAdapter::Error error) {
		errors.Push(error);
		order.Push('E');
	}


	void OnResume() {
		resumes++;
	}


	void OnStartOfFrame(uint16 frameNumber) {
		frames++;
		lastFrame = frameNumber;
	}
};


template<typename Sim>
bool OrderIs(const EventLog<Sim>& log, std::string_view expected) {
	return std::string_view(log.order.items.data(), log.order.count) == expected;
}


template<typename Sim>
void Attach(Sim& sim, EventLog<Sim>& log) {
	log.sim = &sim;
	sim.onBusReset = Callback::Delegate<void(USBSpeed)>::Bind<EventLog<Sim>, &EventLog<Sim>::OnBusReset>(&log);
	sim.onSetup = Callback::Delegate<void(const USBSetupBytes&)>::Bind<EventLog<Sim>, &EventLog<Sim>::OnSetup>(&log);
	sim.onTransferComplete = Callback::Delegate<void(uint8, uint32)>::Bind<EventLog<Sim>, &EventLog<Sim>::OnTransferComplete>(&log);
	sim.onError = Callback::Delegate<void(USBDeviceAdapter::Error)>::Bind<EventLog<Sim>, &EventLog<Sim>::OnError>(&log);
	sim.onResume = Callback::Delegate<void()>::Bind<EventLog<Sim>, &EventLog<Sim>::OnResume>(&log);
	sim.onStartOfFrame = Callback::Delegate<void(uint16)>::Bind<EventLog<Sim>, &EventLog<Sim>::OnStartOfFrame>(&log);
}


inline USBDeviceAdapter::EndpointConfig Bulk(uint8 address, uint16 maxPacketSize) {
	USBDeviceAdapter::EndpointConfig config;
	config.address = address;
	config.type = USBEndpointType::Bulk;
	config.maxPacketSize = maxPacketSize;
	config.doubleBuffer = false;
	return config;
}


inline USBDeviceAdapter::EndpointConfig DoubleBulk(uint8 address, uint16 maxPacketSize) {
	USBDeviceAdapter::EndpointConfig config = Bulk(address, maxPacketSize);
	config.doubleBuffer = true;
	return config;
}


// A Sim whose port has a fixed pull-up declares `static constexpr bool fixedPullUp = true;`. Every other Sim is false, so the
// helpers below expect ok from it, exactly as the rules did before the fixed pull-up was known.
template<typename Sim, typename = void>
struct FixedPullUpTrait {
	static constexpr bool value = false;
};


template<typename Sim>
struct FixedPullUpTrait<Sim, std::void_t<decltype(Sim::fixedPullUp)>> {
	static constexpr bool value = Sim::fixedPullUp;
};


// Connect() returns ok. A port with a fixed pull-up cannot attach the bus itself, so it returns notSupported, and the bus is attached
// all the same: the check is that the adapter reports itself connected (F1 port, Connect()).
template<typename Sim>
void ExpectConnected(Sim& sim) {
	if constexpr (FixedPullUpTrait<Sim>::value) {
		SIM_EXPECT_EQ(sim.Connect(), ResultStatus::notSupported);
		SIM_EXPECT(sim.IsConnected());
	} else {
		SIM_EXPECT_EQ(sim.Connect(), ResultStatus::ok);
	}
}


// Disconnect() returns ok. A port with a fixed pull-up cannot remove it, so it returns notSupported and reports itself detached instead
// (F1 port, Disconnect()).
template<typename Sim>
void ExpectDisconnected(Sim& sim) {
	if constexpr (FixedPullUpTrait<Sim>::value) {
		SIM_EXPECT_EQ(sim.Disconnect(), ResultStatus::notSupported);
		SIM_EXPECT(!sim.IsConnected());
	} else {
		SIM_EXPECT_EQ(sim.Disconnect(), ResultStatus::ok);
	}
}


// Brings the adapter to a connected, reset state with the two endpoints the tests use (0x81 IN and 0x01 OUT).
template<typename Sim>
void Prepare(Sim& sim) {
	USBDeviceAdapter::Parameters parameters;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
	ExpectConnected(sim);
	sim.InjectBusReset();
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x81, 64)), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x01, 64)), ResultStatus::ok);
}


template<typename Sim>
uint16 MaxPacketSize(const Sim& sim, uint8 address) {
	const USBDeviceAdapter::EndpointConfig* config = sim.FindEndpoint(address);
	return config != nullptr ? config->maxPacketSize : 0;
}


inline USBDeviceAdapter::EndpointConfig IsoEndpoint(uint8 address, uint16 maxPacketSize) {
	USBDeviceAdapter::EndpointConfig config;
	config.address = address;
	config.type = USBEndpointType::Isochronous;
	config.maxPacketSize = maxPacketSize;
	return config;
}


// A connected, reset adapter. With useHighest the highest endpoint number is set first, as the device core does before SetParameters().
template<typename Fixture>
void StartSim(typename Fixture::Adapter& sim, bool useHighest, uint8 highest) {
	if (useHighest) {
		SIM_EXPECT_EQ(sim.SetHighestEndpointNumber(highest), ResultStatus::ok);
	}

	USBDeviceAdapter::Parameters parameters;
	parameters.endpointCount = Fixture::HardwareEndpointCount;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
	ExpectConnected(sim);
	sim.InjectBusReset();
}


}
