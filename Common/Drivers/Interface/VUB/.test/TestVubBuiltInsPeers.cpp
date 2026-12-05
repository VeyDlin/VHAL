#include "SimCheck.h"
#include <Drivers/Interface/VUB/Meta.h>
#include <Drivers/Interface/VUB/Outbox.h>
#include <Drivers/Interface/VUB/Requests.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// Ping and health on a chain with an address block: a built-in request names the peer it goes to, the final matches that peer, and the
// responder answers the peer that asked, not peer 0. A freed peer drops a built-in reply that was waiting for it. The expectations are
// the built-in wire shapes of section 3.3 and the peer rule of section 5.3.

enum class PeerCommand : uint8 {
	one = 0x10
};


using PeerCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<PeerCommand::one>()
			.Fire();
}>;


void FillNothing(VUB::NoBody&) {
}


inline ResultStatus pingResult = ResultStatus::invalidData;
inline uint32 pingRoundTripUs = 0;
inline ResultStatus healthResult = ResultStatus::invalidData;
inline VUB::HealthCounters healthCounters{};


void OnPing(ResultStatus result, uint32 roundTripUs) {
	pingResult = result;
	pingRoundTripUs = roundTripUs;
}


void OnHealth(const VUB::HealthReport<VUB::NoBody>& report) {
	healthResult = report.result;
	healthCounters = report.counters;
}


// What the outbox records of each packet: its meta's peer and its bytes.
struct Probe {
	uint8 lastPeer = 255;
	std::size_t count = 0;
	std::size_t lastLength = 0;
	std::array<uint8, 64> last{};
};


ResultStatus ProbeSend(void* owner, std::span<const uint8> packet, const VUB::AddressMeta& meta) {
	Probe& probe = *static_cast<Probe*>(owner);
	probe.lastPeer = meta.peer;
	probe.count++;
	probe.lastLength = packet.size();
	for (std::size_t index = 0; index < packet.size() && index < probe.last.size(); index++) {
		probe.last[index] = packet[index];
	}

	return ResultStatus::ok;
}


VUB::OutboxOf<VUB::AddressMeta> ProbeOutbox(Probe& probe) {
	return VUB::OutboxOf<VUB::AddressMeta>(&probe, &ProbeSend, nullptr, nullptr);
}


VUB::StackCounters ZeroCounters(void*) {
	return VUB::StackCounters{};
}


VUB::CountingOutboxOf<VUB::AddressMeta> CountingProbeOutbox(Probe& probe) {
	return VUB::CountingOutboxOf<VUB::AddressMeta>(&probe, &ProbeSend, nullptr, nullptr, nullptr, &ZeroCounters);
}


VUB::AddressMeta FromPeer(uint8 peer) {
	VUB::AddressMeta meta{};
	meta.peer = peer;
	return meta;
}


// The requester: two slots, a ping and a health request, and the addressed meta.
using PingPeerRequester = VUB::RequestsOf<PeerCommands, VUB::Handlers<>,
	VUB::RequestsOptions{.open = 2, .ping = true, .pingPadding = 16, .health = true, .healthBytes = 0}, VUB::AddressMeta>;

// The responder: ping and health answers with the counters; no tickets, since it serves no command.
using BuiltInPeerResponder = VUB::RequestsOf<PeerCommands, VUB::Handlers<>,
	VUB::RequestsOptions{.counted = true, .answerPing = true, .answerPadding = 16, .answerHealth = true, .answerHealthBytes = 0,
		.healthFn = &VUB::HealthFillHandler<&VUB::EncodeHealthBody<VUB::NoBody, &FillNothing>>}, VUB::AddressMeta>;


uint16 RequestNumber(const Probe& probe) {
	return static_cast<uint16>(probe.last[2] | (probe.last[3] << 8));
}


uint8 RequestTag(const Probe& probe) {
	return probe.last[4];
}


// A ping FINAL with code ok, status 0, and the stamp 0: a final taken at 500 us gives a round trip of 500 us.
std::array<uint8, 10> PingFinal(uint16 number, uint8 tag) {
	return {0x03, static_cast<uint8>(number & 0xFF), static_cast<uint8>(number >> 8), tag, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
}


// A health FINAL with code ok, status 0 and 28 zero counter bytes; the user body is empty.
std::array<uint8, 34> HealthFinal(uint16 number, uint8 tag) {
	std::array<uint8, 34> packet{};
	packet[0] = 0x03;
	packet[1] = static_cast<uint8>(number & 0xFF);
	packet[2] = static_cast<uint8>(number >> 8);
	packet[3] = tag;
	return packet;
}


// A ping REQUEST with number 5, tag 1, stamp 0x11223344 and no padding.
std::array<uint8, 9> PingRequest() {
	return {0x01, 0xF0, 0x05, 0x00, 0x01, 0x44, 0x33, 0x22, 0x11};
}


// A health REQUEST with number 6, tag 2.
std::array<uint8, 5> HealthRequest() {
	return {0x01, 0xF1, 0x06, 0x00, 0x02};
}


// A ping request names its peer: the packet's meta carries peer 1, and the final from peer 1 settles it with the reply's stamp.
void TestPingRequestNamesItsPeer() {
	pingResult = ResultStatus::invalidData;
	pingRoundTripUs = 0;
	PingPeerRequester layer;
	layer.SetSession(1);
	Probe probe;
	PingPeerRequester::Handle handle(layer, ProbeOutbox(probe));
	SIM_EXPECT(handle.template Ping<&OnPing>(1, 0) == ResultStatus::ok);
	layer.Process(0, ProbeOutbox(probe));
	SIM_EXPECT(probe.count == 1);
	SIM_EXPECT(probe.lastPeer == 1);
	SIM_EXPECT(probe.last[0] == 0x01);
	SIM_EXPECT(probe.last[1] == 0xF0);

	const std::array<uint8, 10> final = PingFinal(RequestNumber(probe), RequestTag(probe));
	SIM_EXPECT(layer.Take(FromPeer(1), std::span<const uint8>(final.data(), final.size())).IsOk());
	layer.Process(500, ProbeOutbox(probe));
	SIM_EXPECT(pingResult == ResultStatus::ok);
	SIM_EXPECT(pingRoundTripUs == 500);
}


// The same request does not take a final from another peer, even with the same number and tag; the peer-1 final then settles it.
void TestPingFinalIsTakenByItsPeer() {
	pingResult = ResultStatus::invalidData;
	PingPeerRequester layer;
	layer.SetSession(1);
	Probe probe;
	PingPeerRequester::Handle handle(layer, ProbeOutbox(probe));
	SIM_EXPECT(handle.template Ping<&OnPing>(1, 0) == ResultStatus::ok);
	layer.Process(0, ProbeOutbox(probe));
	const std::array<uint8, 10> final = PingFinal(RequestNumber(probe), RequestTag(probe));
	SIM_EXPECT(layer.Take(FromPeer(0), std::span<const uint8>(final.data(), final.size())).IsOk());
	layer.Process(1, ProbeOutbox(probe));
	SIM_EXPECT(pingResult == ResultStatus::invalidData);
	SIM_EXPECT(layer.Take(FromPeer(1), std::span<const uint8>(final.data(), final.size())).IsOk());
	layer.Process(2, ProbeOutbox(probe));
	SIM_EXPECT(pingResult == ResultStatus::ok);
}


// A health request names its peer, and its final matches that peer; the report carries the counters and result ok.
void TestHealthRequestNamesItsPeer() {
	healthResult = ResultStatus::invalidData;
	PingPeerRequester layer;
	layer.SetSession(1);
	Probe probe;
	PingPeerRequester::Handle handle(layer, ProbeOutbox(probe));
	SIM_EXPECT(handle.template Health<&OnHealth>(1) == ResultStatus::ok);
	layer.Process(0, ProbeOutbox(probe));
	SIM_EXPECT(probe.count == 1);
	SIM_EXPECT(probe.lastPeer == 1);
	SIM_EXPECT(probe.last[0] == 0x01);
	SIM_EXPECT(probe.last[1] == 0xF1);

	const std::array<uint8, 34> final = HealthFinal(RequestNumber(probe), RequestTag(probe));
	SIM_EXPECT(layer.Take(FromPeer(1), std::span<const uint8>(final.data(), final.size())).IsOk());
	layer.Process(1, ProbeOutbox(probe));
	SIM_EXPECT(healthResult == ResultStatus::ok);
	SIM_EXPECT(healthCounters.drops.layerError == 0);
}


// A ping answer names the peer that asked: the reply's meta carries peer 0, and the reply has the request's stamp and the status ok.
void TestPingAnswerNamesTheRequester() {
	BuiltInPeerResponder responder;
	Probe probe;
	const std::array<uint8, 9> request = PingRequest();
	SIM_EXPECT(responder.Take(FromPeer(0), std::span<const uint8>(request.data(), request.size())).IsOk());
	responder.Process(0, CountingProbeOutbox(probe));
	SIM_EXPECT(probe.count == 1);
	SIM_EXPECT(probe.lastPeer == 0);
	SIM_EXPECT(probe.lastLength == request.size() + 1);
	SIM_EXPECT(probe.last[0] == 0x03);
	SIM_EXPECT(probe.last[1] == 0x05);
	SIM_EXPECT(probe.last[4] == 0x00);
	SIM_EXPECT(probe.last[5] == 0x00);
	SIM_EXPECT(probe.last[6] == 0x44);
	SIM_EXPECT(probe.last[7] == 0x33);
	SIM_EXPECT(probe.last[8] == 0x22);
	SIM_EXPECT(probe.last[9] == 0x11);
}


// A health answer names the peer that asked and carries the 28 counter bytes.
void TestHealthAnswerNamesTheRequester() {
	BuiltInPeerResponder responder;
	Probe probe;
	const std::array<uint8, 5> request = HealthRequest();
	SIM_EXPECT(responder.Take(FromPeer(0), std::span<const uint8>(request.data(), request.size())).IsOk());
	responder.Process(0, CountingProbeOutbox(probe));
	SIM_EXPECT(probe.count == 1);
	SIM_EXPECT(probe.lastPeer == 0);
	SIM_EXPECT(probe.lastLength == 6 + 28);
	SIM_EXPECT(probe.last[0] == 0x03);
	SIM_EXPECT(probe.last[1] == 0x06);
	SIM_EXPECT(probe.last[4] == 0x00);
	SIM_EXPECT(probe.last[5] == 0x00);
	for (std::size_t index = 6; index < 34; index++) {
		SIM_EXPECT(probe.last[index] == 0x00);
	}
}


// A built-in reply that waits for a peer is dropped when the peer is freed: nothing is sent to the reused index.
void TestFreedPeerDropsTheWaitingBuiltInReply() {
	BuiltInPeerResponder responder;
	Probe probe;
	const std::array<uint8, 9> request = PingRequest();
	SIM_EXPECT(responder.Take(FromPeer(0), std::span<const uint8>(request.data(), request.size())).IsOk());
	responder.ResetPeer(0);
	responder.Process(0, CountingProbeOutbox(probe));
	SIM_EXPECT(probe.count == 0);
}


int main() {
	TestPingRequestNamesItsPeer();
	TestPingFinalIsTakenByItsPeer();
	TestHealthRequestNamesItsPeer();
	TestPingAnswerNamesTheRequester();
	TestHealthAnswerNamesTheRequester();
	TestFreedPeerDropsTheWaitingBuiltInReply();
	return SimFinish("TestVubBuiltInsPeers");
}
