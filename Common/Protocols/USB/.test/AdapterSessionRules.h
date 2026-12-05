#pragma once
#include "AdapterHelpers.h"


namespace AdapterRules {


// Closing an endpoint or all of them abandons a transfer in flight with no completion event.
template<typename Fixture>
void TestCloseAbandonsTransfers() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	EventLog<Sim> log;
	Attach(sim, log);
	Prepare(sim);

	std::array<uint8, 64> payload = {};
	std::array<uint8, 64> buffer = {};

	SIM_EXPECT_EQ(sim.StartInTransfer(0x81, payload, false), ResultStatus::ok);
	std::size_t completionsBefore = log.completionCounts.count;
	std::size_t orderBefore = log.order.count;
	SIM_EXPECT_EQ(sim.CloseEndpoint(0x81), ResultStatus::ok);
	SIM_EXPECT(!sim.HasArmedTransfer(0x81));
	SIM_EXPECT_EQ(log.completionCounts.count, completionsBefore);
	SIM_EXPECT_EQ(log.order.count, orderBefore);

	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x81, 64)), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.StartOutTransfer(0x01, buffer), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.StartInTransfer(0x81, payload, false), ResultStatus::ok);
	completionsBefore = log.completionCounts.count;
	orderBefore = log.order.count;
	sim.CloseAllEndpoints();
	SIM_EXPECT(!sim.HasArmedTransfer(0x01));
	SIM_EXPECT(!sim.HasArmedTransfer(0x81));
	SIM_EXPECT(sim.FindEndpoint(0x01) == nullptr);
	SIM_EXPECT_EQ(log.completionCounts.count, completionsBefore);
	SIM_EXPECT_EQ(log.order.count, orderBefore);
	SIM_EXPECT(!log.AnyOverflow());
}


template<typename Fixture>
void TestSuspendResumeAndFrames() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	EventLog<Sim> log;
	Attach(sim, log);
	USBDeviceAdapter::Parameters parameters;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.Connect(), ResultStatus::ok);
	sim.InjectBusReset();

	SIM_EXPECT_EQ(sim.RemoteWakeup(), ResultStatus::notReady);
	sim.InjectSuspend();
	SIM_EXPECT_EQ(sim.RemoteWakeup(), ResultStatus::ok);

	// RemoteWakeup() returns at once. onResume comes later, when the port ends the signalling.
	SIM_EXPECT_EQ(log.resumes, 0);
	// Excluded where a repeated call during the signalling is answered ok (Fixture::RefusesRepeatedWakeup is false).
	if constexpr (Fixture::RefusesRepeatedWakeup) {
		SIM_EXPECT_EQ(sim.RemoteWakeup(), ResultStatus::notReady);
	}

	SIM_EXPECT_EQ(sim.FinishResume(), ResultStatus::ok);
	SIM_EXPECT_EQ(log.resumes, 1);
	SIM_EXPECT_EQ(sim.FinishResume(), ResultStatus::notReady);
	SIM_EXPECT_EQ(sim.RemoteWakeup(), ResultStatus::notReady);

	// Frame numbers have 11 bits, and the events stay off unless the parameters ask for them.
	sim.InjectStartOfFrame(0xFFFF);
	SIM_EXPECT_EQ(sim.GetFrameNumber(), 0x07FF);
	SIM_EXPECT_EQ(log.frames, 0);

	Sim framed;
	EventLog<Sim> framedLog;
	Attach(framed, framedLog);
	parameters.startOfFrameEvents = true;
	SIM_EXPECT_EQ(framed.SetParameters(parameters), ResultStatus::ok);
	SIM_EXPECT_EQ(framed.Connect(), ResultStatus::ok);
	framed.InjectStartOfFrame(0x1805);
	SIM_EXPECT_EQ(framedLog.frames, 1);
	SIM_EXPECT_EQ(framedLog.lastFrame, 0x005);
	SIM_EXPECT_EQ(framed.GetFrameNumber(), 0x005);

	// Excluded where the fixture cannot script a bus error (Fixture::ScriptsBusErrors): the port then reports its own errors.
	if constexpr (Fixture::ScriptsBusErrors) {
		framed.InjectError(USBDeviceAdapter::Error::Crc);
		SIM_EXPECT_EQ(framedLog.errors.count, 1);
		SIM_EXPECT(framedLog.errors.count == 1 && framedLog.errors[0] == USBDeviceAdapter::Error::Crc);
	}
}


template<typename Fixture>
void TestHostRequestsUnarmedEndpoint() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	Prepare(sim);

	// A host IN or OUT to an endpoint that is open but not armed is NAKed. Nothing is stored and nothing is consumed.
	std::array<uint8, 256> host = {};
	uint32 hostCount = 0;
	std::array<uint8, 4> data = {};
	SIM_EXPECT_EQ(sim.HostIn(0x81, host, hostCount), ResultStatus::notReady);
	SIM_EXPECT_EQ(sim.HostOut(0x01, data).Error(), ResultStatus::notReady);
	SIM_EXPECT_EQ(hostCount, 0);
}


}
