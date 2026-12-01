#pragma once
#include "AdapterHelpers.h"


namespace AdapterRules {


template<typename Fixture>
void TestTransferRules() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	EventLog<Sim> log;
	Attach(sim, log);
	Prepare(sim);

	std::array<uint8, 64> inPayload = {};
	std::array<uint8, 64> outBuffer = {};
	std::array<uint8, 256> host = {};
	uint32 hostCount = 0;

	SIM_EXPECT_EQ(sim.HostIn(0x81, host, hostCount), ResultStatus::notReady);
	SIM_EXPECT_EQ(sim.HostIn(0x01, host, hostCount), ResultStatus::invalidParameter);
	SIM_EXPECT_EQ(sim.HostIn(0x82, host, hostCount), ResultStatus::notExist);
	SIM_EXPECT_EQ(sim.StartInTransfer(0x01, inPayload, false), ResultStatus::invalidParameter);
	SIM_EXPECT_EQ(sim.StartOutTransfer(0x81, outBuffer), ResultStatus::invalidParameter);
	SIM_EXPECT_EQ(sim.StartInTransfer(0x82, inPayload, false), ResultStatus::notExist);

	SIM_EXPECT_EQ(sim.StartInTransfer(0x81, inPayload, false), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.StartInTransfer(0x81, inPayload, false), ResultStatus::busy);
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x81, 64)), ResultStatus::busy);
	SIM_EXPECT_EQ(sim.StartOutTransfer(0x01, outBuffer), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.StartOutTransfer(0x01, outBuffer), ResultStatus::busy);

	sim.Disconnect();
	SIM_EXPECT(!sim.HasArmedTransfer(0x81));
	SIM_EXPECT(!sim.HasArmedTransfer(0x01));
	SIM_EXPECT_EQ(log.completionCounts.count, 0);
	SIM_EXPECT_EQ(sim.StartInTransfer(0x81, inPayload, false), ResultStatus::notReady);
	SIM_EXPECT_EQ(sim.Connect(), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.StartInTransfer(0x81, inPayload, false), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.HostIn(0x81, host, hostCount), ResultStatus::ok);
	SIM_EXPECT_EQ(hostCount, 64);
	SIM_EXPECT_EQ(log.completionCounts.count, 1);
}


template<typename Fixture>
void TestZeroLengthPacketRule() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	EventLog<Sim> log;
	Attach(sim, log);
	Prepare(sim);

	std::array<uint8, 128> payload = {};

	for (std::size_t index = 0; index < payload.size(); index++) {
		payload[index] = static_cast<uint8>(index);
	}

	// Each toggle flip is one packet on the wire, a zero-length packet included.
	std::array<uint8, 256> host = {};
	uint32 hostCount = 0;
	bool before = sim.GetDataToggle(0x81);

	SIM_EXPECT_EQ(sim.StartInTransfer(0x81, std::span<const uint8>(payload).first(128), false), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.HostIn(0x81, host, hostCount), ResultStatus::ok);
	SIM_EXPECT_EQ(hostCount, 128);
	SIM_EXPECT_EQ(log.completionCounts.Back(), 128);
	SIM_EXPECT(sim.GetDataToggle(0x81) == before);

	before = sim.GetDataToggle(0x81);
	hostCount = 0;
	SIM_EXPECT_EQ(sim.StartInTransfer(0x81, std::span<const uint8>(payload).first(128), true), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.HostIn(0x81, host, hostCount), ResultStatus::ok);
	SIM_EXPECT_EQ(hostCount, 128);
	SIM_EXPECT_EQ(log.completionCounts.Back(), 128);
	SIM_EXPECT(sim.GetDataToggle(0x81) != before);

	before = sim.GetDataToggle(0x81);
	hostCount = 0;
	SIM_EXPECT_EQ(sim.StartInTransfer(0x81, std::span<const uint8>(), false), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.HostIn(0x81, host, hostCount), ResultStatus::ok);
	SIM_EXPECT_EQ(hostCount, 0);
	SIM_EXPECT_EQ(log.completionCounts.Back(), 0);
	SIM_EXPECT(sim.GetDataToggle(0x81) != before);

	before = sim.GetDataToggle(0x81);
	hostCount = 0;
	SIM_EXPECT_EQ(sim.StartInTransfer(0x81, std::span<const uint8>(payload).first(10), true), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.HostIn(0x81, host, hostCount), ResultStatus::ok);
	SIM_EXPECT_EQ(hostCount, 10);
	SIM_EXPECT(sim.GetDataToggle(0x81) != before);

	before = sim.GetDataToggle(0x81);
	hostCount = 0;
	SIM_EXPECT_EQ(sim.StartInTransfer(0x81, std::span<const uint8>(payload).first(64), false), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.HostIn(0x81, host, hostCount), ResultStatus::ok);
	SIM_EXPECT_EQ(hostCount, 64);
	SIM_EXPECT_EQ(log.completionCounts.Back(), 64);
	SIM_EXPECT(sim.GetDataToggle(0x81) != before);

	before = sim.GetDataToggle(0x81);
	hostCount = 0;
	SIM_EXPECT_EQ(sim.StartInTransfer(0x81, std::span<const uint8>(payload).first(64), true), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.HostIn(0x81, host, hostCount), ResultStatus::ok);
	SIM_EXPECT_EQ(hostCount, 64);
	SIM_EXPECT(sim.GetDataToggle(0x81) == before);
}


template<typename Fixture>
void TestOverrunDropsWholePacket() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	EventLog<Sim> log;
	Attach(sim, log);
	Prepare(sim);

	std::array<uint8, 100> buffer = {};
	std::array<uint8, 128> data = {};
	SIM_EXPECT_EQ(sim.StartOutTransfer(0x01, buffer), ResultStatus::ok);

	// The second 64-byte packet has 36 bytes of room: it is dropped whole, after the error and before the completion.
	Result<uint32> stored = sim.HostOut(0x01, data);
	SIM_EXPECT(stored.IsOk());
	SIM_EXPECT_EQ(stored.Value(), 64);
	SIM_EXPECT_EQ(log.errors.count, 1);
	SIM_EXPECT(log.errors.count == 1 && log.errors[0] == USBDeviceAdapter::Error::DataOverrun);
	SIM_EXPECT(OrderIs(log, "EC"));
	SIM_EXPECT_EQ(log.completionCounts.Back(), 64);
	SIM_EXPECT(!sim.HasArmedTransfer(0x01));
}


template<typename Fixture>
void TestBufferFullAndZeroLengthPacket() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	EventLog<Sim> log;
	Attach(sim, log);
	Prepare(sim);

	std::array<uint8, 64> buffer = {};
	std::array<uint8, 64> data = {};
	SIM_EXPECT_EQ(sim.StartOutTransfer(0x01, buffer), ResultStatus::ok);

	// A full buffer completes on its own. The zero-length packet that follows is NAKed until the next transfer is armed.
	Result<uint32> stored = sim.HostOut(0x01, data);
	SIM_EXPECT(stored.IsOk());
	SIM_EXPECT_EQ(stored.Value(), 64);
	SIM_EXPECT_EQ(log.completionCounts.Back(), 64);
	SIM_EXPECT_EQ(sim.HostOut(0x01, std::span<const uint8>()).Error(), ResultStatus::notReady);

	SIM_EXPECT_EQ(sim.StartOutTransfer(0x01, buffer), ResultStatus::ok);
	stored = sim.HostOut(0x01, std::span<const uint8>());
	SIM_EXPECT(stored.IsOk());
	SIM_EXPECT_EQ(stored.Value(), 0);
	SIM_EXPECT_EQ(log.completionCounts.Back(), 0);
	SIM_EXPECT_EQ(log.completionAddresses.Back(), 0x01);
}


template<typename Fixture>
void TestShortOutPacketCompletes() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	EventLog<Sim> log;
	Attach(sim, log);
	Prepare(sim);

	std::array<uint8, 64> buffer = {};
	std::array<uint8, 10> data = {};
	SIM_EXPECT_EQ(sim.StartOutTransfer(0x01, buffer), ResultStatus::ok);
	Result<uint32> stored = sim.HostOut(0x01, data);
	SIM_EXPECT(stored.IsOk());
	SIM_EXPECT_EQ(stored.Value(), 10);
	SIM_EXPECT_EQ(log.completionCounts.Back(), 10);
	SIM_EXPECT(!sim.HasArmedTransfer(0x01));
}


}
