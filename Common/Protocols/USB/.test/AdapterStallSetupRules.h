#pragma once
#include "AdapterHelpers.h"


namespace AdapterRules {


// An isochronous endpoint has no halt. Stall() is invalidParameter and changes nothing, and ClearStall() is ok and changes nothing. A direction
// that is not open is notExist for both, as for the other types.
template<typename Fixture>
void TestIsochronousHaltRules() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	EventLog<Sim> log;
	Attach(sim, log);
	USBDeviceAdapter::Parameters parameters;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.Connect(), ResultStatus::ok);
	sim.InjectBusReset();

	USBDeviceAdapter::EndpointConfig isochronous = Bulk(0x83, 64);
	isochronous.type = USBEndpointType::Isochronous;
	SIM_EXPECT_EQ(sim.OpenEndpoint(isochronous), ResultStatus::ok);

	SIM_EXPECT_EQ(sim.Stall(0x83), ResultStatus::invalidParameter);
	SIM_EXPECT(!sim.IsStalled(0x83));
	SIM_EXPECT_EQ(sim.GetStallCount(0x83), 0);
	SIM_EXPECT_EQ(sim.ClearStall(0x83), ResultStatus::ok);
	SIM_EXPECT(!sim.IsStalled(0x83));
	SIM_EXPECT_EQ(sim.GetStallCount(0x83), 0);
	SIM_EXPECT_EQ(sim.Stall(0x03), ResultStatus::notExist);
	SIM_EXPECT_EQ(sim.ClearStall(0x03), ResultStatus::notExist);
}


template<typename Fixture>
void TestStallRules() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	EventLog<Sim> log;
	Attach(sim, log);
	Prepare(sim);

	std::array<uint8, 64> payload = {};
	std::array<uint8, 256> host = {};
	uint32 hostCount = 0;
	SIM_EXPECT_EQ(sim.StartInTransfer(0x81, payload, false), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.Stall(0x81), ResultStatus::ok);
	SIM_EXPECT(sim.IsStalled(0x81));
	SIM_EXPECT(!sim.HasArmedTransfer(0x81));
	SIM_EXPECT_EQ(sim.GetStallCount(0x81), 1);
	SIM_EXPECT_EQ(log.completionCounts.count, 0);
	SIM_EXPECT_EQ(sim.HostIn(0x81, host, hostCount), ResultStatus::accessError);
	SIM_EXPECT_EQ(sim.HostOut(0x01, std::span<const uint8>()).Error(), ResultStatus::notReady);

	SIM_EXPECT_EQ(sim.ClearStall(0x81), ResultStatus::ok);
	SIM_EXPECT(!sim.IsStalled(0x81));
	SIM_EXPECT_EQ(sim.HostIn(0x81, host, hostCount), ResultStatus::notReady);
	SIM_EXPECT_EQ(sim.ClearStall(0x82), ResultStatus::notExist);
	SIM_EXPECT_EQ(sim.Stall(0x82), ResultStatus::notExist);

	SIM_EXPECT_EQ(sim.Stall(0x00), ResultStatus::ok);
	SIM_EXPECT(sim.IsStalled(0x80));
	SIM_EXPECT(sim.IsStalled(0x00));
	SIM_EXPECT_EQ(sim.GetStallCount(0x00), 1);
	SIM_EXPECT_EQ(sim.HostOut(0x00, std::span<const uint8>()).Error(), ResultStatus::accessError);
	SIM_EXPECT_EQ(sim.ClearStall(0x80), ResultStatus::ok);
	SIM_EXPECT(!sim.IsStalled(0x00));
}


template<typename Fixture>
void TestSetupRules() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	EventLog<Sim> log;
	Attach(sim, log);
	Prepare(sim);

	// A SETUP abandons the EP0 transfer in flight with no completion event.
	SIM_EXPECT_EQ(sim.StartInTransfer(0x80, std::span<const uint8>(), false), ResultStatus::ok);
	sim.InjectSetup(USBSetupBytes());
	SIM_EXPECT(!sim.HasArmedTransfer(0x80));
	SIM_EXPECT_EQ(log.completionCounts.count, 0);
	SIM_EXPECT_EQ(log.setups, 1);

	// A SETUP also clears an endpoint 0 halt, which both directions share.
	SIM_EXPECT_EQ(sim.Stall(0x00), ResultStatus::ok);
	SIM_EXPECT(sim.IsStalled(0x80));
	sim.InjectSetup(USBSetupBytes());
	SIM_EXPECT(!sim.IsStalled(0x80));
	SIM_EXPECT(!sim.IsStalled(0x00));
	SIM_EXPECT_EQ(log.completionCounts.count, 0);
	SIM_EXPECT_EQ(log.setups, 2);

	// A 64-byte IN stage with its zero-length packet leaves the IN toggle at DATA1 (USB 2.0 section 8.6.4). The contract does
	// not say what a SETUP does to the toggles: the stage-start rule decides the toggle of each control stage, so none is
	// asserted at the SETUP.
	std::array<uint8, 64> stagePayload = {};
	std::array<uint8, 256> stageHost = {};
	uint32 stageHostCount = 0;
	SIM_EXPECT_EQ(sim.StartInTransfer(0x80, stagePayload, true), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.HostIn(0x80, stageHost, stageHostCount), ResultStatus::ok);
	// The DATA1 that the stage leaves is checked where the port's register shows it (Fixture::ControlToggleVisible).
	if constexpr (Fixture::ControlToggleVisible) {
		SIM_EXPECT(sim.GetDataToggle(0x80));
	}

	sim.InjectSetup(USBSetupBytes());

	// A pending address takes effect when the status IN completes, before the core hears about the completion. The event log
	// records the address at each completion, so no event is reassigned here.
	std::array<uint8, 256> host = {};
	uint32 hostCount = 0;

	SIM_EXPECT_EQ(sim.SetAddress(200), ResultStatus::invalidParameter);
	SIM_EXPECT_EQ(sim.SetAddress(5), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.GetAddress(), 0);
	SIM_EXPECT_EQ(sim.StartInTransfer(0x80, std::span<const uint8>(), false), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.HostIn(0x80, host, hostCount), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.GetAddress(), 5);
	SIM_EXPECT_EQ(log.addressAtCompletion, 5);

	// A SETUP before the status discards the pending address.
	SIM_EXPECT_EQ(sim.SetAddress(7), ResultStatus::ok);
	sim.InjectSetup(USBSetupBytes());
	SIM_EXPECT_EQ(sim.StartInTransfer(0x80, std::span<const uint8>(), false), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.HostIn(0x80, host, hostCount), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.GetAddress(), 5);

	// A bus reset discards it too, and sets the address back to 0.
	SIM_EXPECT_EQ(sim.SetAddress(9), ResultStatus::ok);
	sim.InjectBusReset();
	SIM_EXPECT_EQ(sim.StartInTransfer(0x80, std::span<const uint8>(), false), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.HostIn(0x80, host, hostCount), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.GetAddress(), 0);
}


// A stall of endpoint 0 while a control stage is armed abandons that stage. The host's next token on it gets STALL, not the armed
// data, and the next SETUP clears the halt, so the host's tokens are answered again and no longer STALLed. Only the host's answers
// are checked.
template<typename Fixture>
void TestEp0StallAbandonsStageRules() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	EventLog<Sim> log;
	Attach(sim, log);
	Prepare(sim);

	// An armed IN stage on 0x80: the stall takes the host's IN, and the armed data is not delivered.
	std::array<uint8, 64> payload = {};
	std::array<uint8, 256> host = {};
	uint32 hostCount = 0;
	SIM_EXPECT_EQ(sim.StartInTransfer(0x80, payload, false), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.Stall(0x00), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.HostIn(0x80, host, hostCount), ResultStatus::accessError);
	SIM_EXPECT_EQ(sim.HostOut(0x00, std::span<const uint8>()).Error(), ResultStatus::accessError);

	// The SETUP clears the halt. Nothing is armed, so the host's IN and OUT are not answered with data or STALL.
	sim.InjectSetup(USBSetupBytes());
	SIM_EXPECT_EQ(sim.HostIn(0x80, host, hostCount), ResultStatus::notReady);
	SIM_EXPECT_EQ(sim.HostOut(0x00, std::span<const uint8>()).Error(), ResultStatus::notReady);

	// A new IN stage is delivered, so the halt is gone, and it delivers its own eight bytes only: none of the abandoned stage is left.
	std::array<uint8, 8> fresh = { 0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5 };
	SIM_EXPECT_EQ(sim.StartInTransfer(0x80, fresh, false), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.HostIn(0x80, host, hostCount), ResultStatus::ok);
	SIM_EXPECT_EQ(hostCount, 8);

	// The stall abandons an armed IN stage for good: when the halt is lifted with ClearStall(), the host's IN is NAKed, and the
	// abandoned data does not come out.
	SIM_EXPECT_EQ(sim.StartInTransfer(0x80, payload, false), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.Stall(0x00), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.HostIn(0x80, host, hostCount), ResultStatus::accessError);
	SIM_EXPECT_EQ(sim.ClearStall(0x80), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.HostIn(0x80, host, hostCount), ResultStatus::notReady);

	// An armed OUT stage on 0x00 is abandoned the same way: the host's OUT gets STALL, and the SETUP clears it.
	std::array<uint8, 8> buffer = {};
	std::array<uint8, 8> outData = {};
	SIM_EXPECT_EQ(sim.StartOutTransfer(0x00, buffer), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.Stall(0x00), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.HostOut(0x00, outData).Error(), ResultStatus::accessError);

	// The SETUP clears the halt, and nothing is armed, so the host's OUT is NAKed. The toggle of the OUT stage after a SETUP is the
	// stage-start rule's, so no data is sent here.
	sim.InjectSetup(USBSetupBytes());
	SIM_EXPECT_EQ(sim.HostOut(0x00, std::span<const uint8>()).Error(), ResultStatus::notReady);
}


}
