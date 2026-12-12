// The client's session store (ClientSessionStore.h): the concept at compile time, with a type that misses each member; ConnectionSessionStore on
// its own, the order kept, the states, a removal from the middle, a full store, the inbound identifiers and Clear; the empty-class cases; and a
// client with a store of the test's own, which records every call. One QoS 1 and one QoS 2 flow, outbound and inbound, run on that client and
// on a client with the default store: the bytes on the wire and the outcomes must be the same, and the calls must be the ones of the design.
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/ClientSessionStore.h>
#include <Protocols/Network/Mqtt/ConnectionSessionStore.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>


static uint32 fakeNowMs = 0U;


static uint32 FakeNowMs() {
	return fakeNowMs;
}


// A store that has every member of the concept except the one that Missing names: 0 is AddOutbound, 1 GetOutboundState, 2 SetOutboundState,
// 3 RemoveOutbound, 4 GetOutboundCount, 5 GetOutbound, 6 AddInbound, 7 HasInbound, 8 RemoveInbound and 9 Clear. With -1 it has all of them. Each
// member is constrained on Missing, so the member that Missing names is not there at all.
template <int Missing>
class PartialStore {
public:
	static constexpr bool keepsSession = false;


	ResultStatus AddOutbound(const Mqtt::OutboundEntry&) requires (Missing != 0) {
		return ResultStatus::ok;
	}


	std::optional<Mqtt::OutboundState> GetOutboundState(uint16) const requires (Missing != 1) {
		return std::nullopt;
	}


	void SetOutboundState(uint16, Mqtt::OutboundState) requires (Missing != 2) {
	}


	void RemoveOutbound(uint16) requires (Missing != 3) {
	}


	std::size_t GetOutboundCount() const requires (Missing != 4) {
		return 0U;
	}


	Mqtt::OutboundEntry GetOutbound(std::size_t) const requires (Missing != 5) {
		return Mqtt::OutboundEntry{};
	}


	ResultStatus AddInbound(uint16) requires (Missing != 6) {
		return ResultStatus::ok;
	}


	bool HasInbound(uint16) const requires (Missing != 7) {
		return false;
	}


	void RemoveInbound(uint16) requires (Missing != 8) {
	}


	void Clear() requires (Missing != 9) {
	}
};


// A store whose AddOutbound returns bool, not ResultStatus.
class BoolAddStore : public PartialStore<-1> {
public:
	bool AddOutbound(const Mqtt::OutboundEntry&) {
		return true;
	}
};


// A store whose keepsSession is an int, not a bool.
class IntKeepsSessionStore : public PartialStore<-1> {
public:
	static constexpr int keepsSession = 0;
};


static_assert(Mqtt::ClientSessionStore<PartialStore<-1>>, "PartialStore with every member must satisfy Mqtt::ClientSessionStore");
static_assert(!Mqtt::ClientSessionStore<PartialStore<0>>, "a store without AddOutbound must not satisfy Mqtt::ClientSessionStore");
static_assert(!Mqtt::ClientSessionStore<PartialStore<1>>, "a store without GetOutboundState must not satisfy Mqtt::ClientSessionStore");
static_assert(!Mqtt::ClientSessionStore<PartialStore<2>>, "a store without SetOutboundState must not satisfy Mqtt::ClientSessionStore");
static_assert(!Mqtt::ClientSessionStore<PartialStore<3>>, "a store without RemoveOutbound must not satisfy Mqtt::ClientSessionStore");
static_assert(!Mqtt::ClientSessionStore<PartialStore<4>>, "a store without GetOutboundCount must not satisfy Mqtt::ClientSessionStore");
static_assert(!Mqtt::ClientSessionStore<PartialStore<5>>, "a store without GetOutbound must not satisfy Mqtt::ClientSessionStore");
static_assert(!Mqtt::ClientSessionStore<PartialStore<6>>, "a store without AddInbound must not satisfy Mqtt::ClientSessionStore");
static_assert(!Mqtt::ClientSessionStore<PartialStore<7>>, "a store without HasInbound must not satisfy Mqtt::ClientSessionStore");
static_assert(!Mqtt::ClientSessionStore<PartialStore<8>>, "a store without RemoveInbound must not satisfy Mqtt::ClientSessionStore");
static_assert(!Mqtt::ClientSessionStore<PartialStore<9>>, "a store without Clear must not satisfy Mqtt::ClientSessionStore");
static_assert(!Mqtt::ClientSessionStore<BoolAddStore>, "a store whose AddOutbound returns bool must not satisfy Mqtt::ClientSessionStore");
static_assert(!Mqtt::ClientSessionStore<IntKeepsSessionStore>, "a store whose keepsSession is not a bool must not satisfy Mqtt::ClientSessionStore");
static_assert(!Mqtt::ClientSessionStore<int>, "an int must not satisfy Mqtt::ClientSessionStore");
static_assert(Mqtt::ClientSessionStore<Mqtt::ConnectionSessionStore<4U, 4U>>, "ConnectionSessionStore must satisfy Mqtt::ClientSessionStore");


// The empty-class cases, and the sizes of the default store: an inbound part or a state array with a count of 0 takes no RAM.
static_assert(std::is_empty_v<Mqtt::ConnectionSessionStore<0U, 0U>>, "a ConnectionSessionStore with both counts at 0 must be an empty class");
static_assert(sizeof(Mqtt::ConnectionSessionStore<4U, 0U>) == 4U * sizeof(uint16), "QoS 1 only: the identifiers and no state array and no inbound part");
static_assert(sizeof(Mqtt::ConnectionSessionStore<0U, 4U>) == 4U * sizeof(uint16), "the inbound identifiers and nothing else");
static_assert(sizeof(Mqtt::ConnectionSessionStore<4U, 4U>) == 4U * sizeof(uint16) + 4U * sizeof(Mqtt::OutboundState) + 4U * sizeof(uint16),
	"QoS 2: the outbound identifiers, the states, and the inbound identifiers");
static_assert(!Mqtt::ConnectionSessionStore<4U, 4U>::keepsSession, "the default store must not keep the session");


// An outbound entry with the state given. The store keeps no copy of the topic and the payload, so they are left empty here.
static Mqtt::OutboundEntry EntryOf(uint16 identifier, Mqtt::OutboundState state) {
	Mqtt::OutboundEntry entry;
	entry.packetIdentifier = identifier;
	entry.state = state;
	entry.quality = state == Mqtt::OutboundState::AwaitingAcknowledge ? Mqtt::QualityOfService::AtLeastOnce : Mqtt::QualityOfService::ExactlyOnce;
	return entry;
}


static void TestOutboundEntriesKeepTheOrderOfAdd() {
	Mqtt::ConnectionSessionStore<4U, 4U> store;
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::OutboundState::AwaitingAcknowledge)), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(2U, Mqtt::OutboundState::AwaitingReceived)), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(3U, Mqtt::OutboundState::AwaitingAcknowledge)), ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetOutboundCount(), static_cast<std::size_t>(3U));

	Mqtt::OutboundEntry first = store.GetOutbound(0U);
	VHAL_CHECK_EQ(first.packetIdentifier, static_cast<uint16>(1U));
	VHAL_CHECK(first.state == Mqtt::OutboundState::AwaitingAcknowledge);
	VHAL_CHECK(first.quality == Mqtt::QualityOfService::AtLeastOnce);
	VHAL_CHECK(first.topic.empty());
	VHAL_CHECK(first.payload.empty());

	Mqtt::OutboundEntry second = store.GetOutbound(1U);
	VHAL_CHECK_EQ(second.packetIdentifier, static_cast<uint16>(2U));
	VHAL_CHECK(second.state == Mqtt::OutboundState::AwaitingReceived);
	VHAL_CHECK(second.quality == Mqtt::QualityOfService::ExactlyOnce);

	VHAL_CHECK_EQ(store.GetOutbound(2U).packetIdentifier, static_cast<uint16>(3U));
	VHAL_CHECK_EQ(store.GetOutbound(3U).packetIdentifier, static_cast<uint16>(0U));
}


static void TestStatesAreSetAndRead() {
	Mqtt::ConnectionSessionStore<4U, 4U> store;
	store.AddOutbound(EntryOf(1U, Mqtt::OutboundState::AwaitingAcknowledge));
	store.AddOutbound(EntryOf(2U, Mqtt::OutboundState::AwaitingReceived));

	std::optional<Mqtt::OutboundState> state = store.GetOutboundState(2U);
	VHAL_CHECK(state.has_value());
	VHAL_CHECK(state.value() == Mqtt::OutboundState::AwaitingReceived);

	store.SetOutboundState(2U, Mqtt::OutboundState::AwaitingComplete);
	state = store.GetOutboundState(2U);
	VHAL_CHECK(state.has_value());
	VHAL_CHECK(state.value() == Mqtt::OutboundState::AwaitingComplete);
	VHAL_CHECK(store.GetOutbound(1U).state == Mqtt::OutboundState::AwaitingComplete);

	state = store.GetOutboundState(1U);
	VHAL_CHECK(state.has_value());
	VHAL_CHECK(state.value() == Mqtt::OutboundState::AwaitingAcknowledge);

	VHAL_CHECK(!store.GetOutboundState(9U).has_value());
	store.SetOutboundState(9U, Mqtt::OutboundState::AwaitingComplete);
	VHAL_CHECK_EQ(store.GetOutboundCount(), static_cast<std::size_t>(2U));
}


static void TestRemoveFromTheMiddleKeepsTheOrder() {
	Mqtt::ConnectionSessionStore<4U, 4U> store;
	store.AddOutbound(EntryOf(1U, Mqtt::OutboundState::AwaitingAcknowledge));
	store.AddOutbound(EntryOf(2U, Mqtt::OutboundState::AwaitingReceived));
	store.AddOutbound(EntryOf(3U, Mqtt::OutboundState::AwaitingReceived));
	store.SetOutboundState(3U, Mqtt::OutboundState::AwaitingComplete);

	store.RemoveOutbound(2U);
	VHAL_CHECK_EQ(store.GetOutboundCount(), static_cast<std::size_t>(2U));
	VHAL_CHECK_EQ(store.GetOutbound(0U).packetIdentifier, static_cast<uint16>(1U));
	VHAL_CHECK_EQ(store.GetOutbound(1U).packetIdentifier, static_cast<uint16>(3U));
	VHAL_CHECK(store.GetOutbound(1U).state == Mqtt::OutboundState::AwaitingComplete);
	VHAL_CHECK(!store.GetOutboundState(2U).has_value());

	store.RemoveOutbound(7U);
	VHAL_CHECK_EQ(store.GetOutboundCount(), static_cast<std::size_t>(2U));

	store.RemoveOutbound(1U);
	VHAL_CHECK_EQ(store.GetOutboundCount(), static_cast<std::size_t>(1U));
	VHAL_CHECK_EQ(store.GetOutbound(0U).packetIdentifier, static_cast<uint16>(3U));
	VHAL_CHECK(store.GetOutbound(0U).state == Mqtt::OutboundState::AwaitingComplete);
}


static void TestRefusesZeroAndHeldIdentifiers() {
	Mqtt::ConnectionSessionStore<4U, 4U> store;
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(0U, Mqtt::OutboundState::AwaitingAcknowledge)), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(5U, Mqtt::OutboundState::AwaitingAcknowledge)), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(5U, Mqtt::OutboundState::AwaitingReceived)), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(store.GetOutboundCount(), static_cast<std::size_t>(1U));
	VHAL_CHECK(store.GetOutbound(0U).state == Mqtt::OutboundState::AwaitingAcknowledge);
}


static void TestFullStoreReturnsFilledAndRecoversAfterARemove() {
	Mqtt::ConnectionSessionStore<2U, 0U> store;
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::OutboundState::AwaitingAcknowledge)), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(2U, Mqtt::OutboundState::AwaitingAcknowledge)), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(3U, Mqtt::OutboundState::AwaitingAcknowledge)), ResultStatus::filled);
	VHAL_CHECK_EQ(store.GetOutboundCount(), static_cast<std::size_t>(2U));

	store.RemoveOutbound(1U);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(3U, Mqtt::OutboundState::AwaitingAcknowledge)), ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetOutbound(0U).packetIdentifier, static_cast<uint16>(2U));
	VHAL_CHECK_EQ(store.GetOutbound(1U).packetIdentifier, static_cast<uint16>(3U));
}


static void TestInboundIdentifiers() {
	Mqtt::ConnectionSessionStore<4U, 4U> store;
	VHAL_CHECK_EQ(store.AddInbound(5U), ResultStatus::ok);
	VHAL_CHECK(store.HasInbound(5U));
	VHAL_CHECK(!store.HasInbound(6U));
	VHAL_CHECK(!store.HasInbound(0U));
	VHAL_CHECK_EQ(store.AddInbound(5U), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(store.AddInbound(0U), ResultStatus::invalidParameter);

	VHAL_CHECK_EQ(store.AddInbound(6U), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddInbound(7U), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddInbound(8U), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddInbound(10U), ResultStatus::filled);

	store.RemoveInbound(6U);
	VHAL_CHECK(!store.HasInbound(6U));
	VHAL_CHECK_EQ(store.AddInbound(10U), ResultStatus::ok);
	store.RemoveInbound(0U);
	VHAL_CHECK(store.HasInbound(10U));
	VHAL_CHECK(store.HasInbound(5U));
}


static void TestClearRemovesEverything() {
	Mqtt::ConnectionSessionStore<4U, 4U> store;
	store.AddOutbound(EntryOf(1U, Mqtt::OutboundState::AwaitingAcknowledge));
	store.AddInbound(5U);
	store.Clear();

	VHAL_CHECK_EQ(store.GetOutboundCount(), static_cast<std::size_t>(0U));
	VHAL_CHECK(!store.GetOutboundState(1U).has_value());
	VHAL_CHECK(!store.HasInbound(5U));
	VHAL_CHECK_EQ(store.AddInbound(5U), ResultStatus::ok);
}


// Without the inbound part there is no state array: every entry is AwaitingAcknowledge, and a Set of another state has nothing to keep.
static void TestQualityOneStoreHasNoStateArray() {
	Mqtt::ConnectionSessionStore<4U, 0U> store;
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::OutboundState::AwaitingAcknowledge)), ResultStatus::ok);
	store.SetOutboundState(1U, Mqtt::OutboundState::AwaitingReceived);
	VHAL_CHECK(store.GetOutboundState(1U).value() == Mqtt::OutboundState::AwaitingAcknowledge);
	VHAL_CHECK(store.GetOutbound(0U).quality == Mqtt::QualityOfService::AtLeastOnce);
	VHAL_CHECK_EQ(store.AddInbound(3U), ResultStatus::filled);
	VHAL_CHECK(!store.HasInbound(3U));
}


// Without the outbound part nothing is held, and the inbound part works on its own.
static void TestInboundOnlyStore() {
	Mqtt::ConnectionSessionStore<0U, 2U> store;
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::OutboundState::AwaitingAcknowledge)), ResultStatus::filled);
	VHAL_CHECK_EQ(store.GetOutboundCount(), static_cast<std::size_t>(0U));
	VHAL_CHECK_EQ(store.AddInbound(3U), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddInbound(4U), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddInbound(5U), ResultStatus::filled);
	VHAL_CHECK(store.HasInbound(4U));
}


// The name of a state, as the recorded calls spell it.
static const char* StateName(Mqtt::OutboundState state) {
	if (state == Mqtt::OutboundState::AwaitingAcknowledge) {
		return "AwaitingAcknowledge";
	}

	if (state == Mqtt::OutboundState::AwaitingReceived) {
		return "AwaitingReceived";
	}

	return "AwaitingComplete";
}


// Every call that the recording store received, one line each, in the order of the calls.
static std::vector<std::string> storeCalls;


// A store of the test's own. It keeps a copy of the topic and the payload of each outbound entry, and it writes each call into storeCalls.
// It is the store that a user writes: the members of ClientSessionStore.h, and keepsSession false.
class RecordingStore {
public:
	static constexpr bool keepsSession = false;


private:
	struct Held {
		uint16 packetIdentifier = 0U;
		Mqtt::QualityOfService quality = Mqtt::QualityOfService::AtMostOnce;
		Mqtt::OutboundState state = Mqtt::OutboundState::AwaitingAcknowledge;
		bool retain = false;
		std::string topic;
		std::vector<uint8> payload;
	};

	std::vector<Held> outbound;
	std::vector<uint16> inbound;


public:
	ResultStatus AddOutbound(const Mqtt::OutboundEntry& entry) {
		storeCalls.push_back("AddOutbound " + std::to_string(entry.packetIdentifier) + " " + StateName(entry.state) + " " + std::string(entry.topic) + " " +
			std::to_string(entry.payload.size()));
		Held held;
		held.packetIdentifier = entry.packetIdentifier;
		held.quality = entry.quality;
		held.state = entry.state;
		held.retain = entry.retain;
		held.topic = std::string(entry.topic);
		held.payload.assign(entry.payload.begin(), entry.payload.end());
		outbound.push_back(held);
		return ResultStatus::ok;
	}


	std::optional<Mqtt::OutboundState> GetOutboundState(uint16 packetIdentifier) const {
		storeCalls.push_back("GetOutboundState " + std::to_string(packetIdentifier));
		std::size_t index = FindHeld(packetIdentifier);
		if (index == outbound.size()) {
			return std::nullopt;
		}

		return outbound[index].state;
	}


	void SetOutboundState(uint16 packetIdentifier, Mqtt::OutboundState state) {
		storeCalls.push_back("SetOutboundState " + std::to_string(packetIdentifier) + " " + StateName(state));
		std::size_t index = FindHeld(packetIdentifier);
		if (index != outbound.size()) {
			outbound[index].state = state;
		}
	}


	void RemoveOutbound(uint16 packetIdentifier) {
		storeCalls.push_back("RemoveOutbound " + std::to_string(packetIdentifier));
		std::size_t index = FindHeld(packetIdentifier);
		if (index != outbound.size()) {
			outbound.erase(outbound.begin() + static_cast<std::ptrdiff_t>(index));
		}
	}


	std::size_t GetOutboundCount() const {
		storeCalls.push_back("GetOutboundCount");
		return outbound.size();
	}


	Mqtt::OutboundEntry GetOutbound(std::size_t index) const {
		storeCalls.push_back("GetOutbound " + std::to_string(index));
		Mqtt::OutboundEntry entry;
		if (index < outbound.size()) {
			const Held& held = outbound[index];
			entry.packetIdentifier = held.packetIdentifier;
			entry.quality = held.quality;
			entry.state = held.state;
			entry.retain = held.retain;
			entry.topic = std::string_view(held.topic);
			entry.payload = std::span<const uint8>(held.payload);
		}

		return entry;
	}


	ResultStatus AddInbound(uint16 packetIdentifier) {
		storeCalls.push_back("AddInbound " + std::to_string(packetIdentifier));
		inbound.push_back(packetIdentifier);
		return ResultStatus::ok;
	}


	bool HasInbound(uint16 packetIdentifier) const {
		storeCalls.push_back("HasInbound " + std::to_string(packetIdentifier));
		return FindInbound(packetIdentifier) != inbound.size();
	}


	void RemoveInbound(uint16 packetIdentifier) {
		storeCalls.push_back("RemoveInbound " + std::to_string(packetIdentifier));
		std::size_t index = FindInbound(packetIdentifier);
		if (index != inbound.size()) {
			inbound.erase(inbound.begin() + static_cast<std::ptrdiff_t>(index));
		}
	}


	void Clear() {
		storeCalls.push_back("Clear");
		outbound.clear();
		inbound.clear();
	}


private:
	std::size_t FindHeld(uint16 packetIdentifier) const {
		for (std::size_t index = 0U; index < outbound.size(); index++) {
			if (outbound[index].packetIdentifier == packetIdentifier) {
				return index;
			}
		}

		return outbound.size();
	}


	std::size_t FindInbound(uint16 packetIdentifier) const {
		for (std::size_t index = 0U; index < inbound.size(); index++) {
			if (inbound[index] == packetIdentifier) {
				return index;
			}
		}

		return inbound.size();
	}
};


static_assert(Mqtt::ClientSessionStore<RecordingStore>, "RecordingStore must satisfy Mqtt::ClientSessionStore");


// The client with QoS 2 and the default store, and the same client with the store of the test. Both have an in-flight count of 4.
using DefaultClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<FakeTransport>()
		.MaxPacketSize(256U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.Clock<&FakeNowMs>();
}>;


using RecordingClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<FakeTransport>()
		.MaxPacketSize(256U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.SessionStore<RecordingStore>()
		.Clock<&FakeNowMs>();
}>;


// The client with QoS 1 and the default store, with a window of 4 entries.
using WindowClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<FakeTransport>()
		.MaxPacketSize(256U)
		.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U)
		.Clock<&FakeNowMs>();
}>;


// One outcome of a delivery handler, and one dispatched topic, of the flows below.
struct DeliveryRecord {
	uint16 identifier = 0U;
	ResultStatus status = ResultStatus::ok;
};


static std::vector<DeliveryRecord> flowDeliveries;
static std::vector<std::string> flowDispatched;


static void RecordFlowDelivery(uint16 identifier, ResultStatus status) {
	flowDeliveries.push_back(DeliveryRecord{ identifier, status });
}


template <typename ClientType>
static void RecordFlowMessage(const typename ClientType::Message& message) {
	flowDispatched.push_back(std::string(message.topic));
}


// What one flow left behind: the bytes the client wrote, the outcomes of its outbound messages, and the topics it dispatched.
struct FlowResult {
	std::vector<uint8> written;
	std::vector<DeliveryRecord> deliveries;
	std::vector<std::string> dispatched;
};


// The CONNACK with return code 0, and the packets of the server, in the bytes of MQTT 3.1.1 (sections 3.2, 3.4, 3.5, 3.6, 3.7 and 3.3).
static std::vector<uint8> ConnackOk() {
	return std::vector<uint8>{ 0x20U, 0x02U, 0x00U, 0x00U };
}


static std::vector<uint8> PubackOf(uint16 identifier) {
	return std::vector<uint8>{ 0x40U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) };
}


static std::vector<uint8> PubrecOf(uint16 identifier) {
	return std::vector<uint8>{ 0x50U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) };
}


static std::vector<uint8> PubrelOf(uint16 identifier) {
	return std::vector<uint8>{ 0x62U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) };
}


static std::vector<uint8> PubcompOf(uint16 identifier) {
	return std::vector<uint8>{ 0x70U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) };
}


// A QoS 2 PUBLISH of the server on topic "in" with identifier 9 and the payload 0x55 (MQTT 3.1.1 section 3.3): Remaining Length 7.
static std::vector<uint8> ServerPublishQoSTwo() {
	return std::vector<uint8>{ 0x34U, 0x07U, 0x00U, 0x02U, 'i', 'n', 0x00U, 0x09U, 0x55U };
}


// The flow: a QoS 1 PUBLISH (identifier 1) and a QoS 2 PUBLISH (identifier 2), the PUBACK of the first and the PUBREC and PUBCOMP of the second,
// then the QoS 2 PUBLISH of the server (identifier 9) and its PUBREL, then a Disconnect. The server's packets are queued in the order of the
// flow, so Flush and Poll read them in turn.
template <typename ClientType>
static FlowResult RunFlow() {
	flowDeliveries.clear();
	flowDispatched.clear();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	transport.Queue(PubackOf(1U));
	transport.Queue(PubrecOf(2U));
	transport.Queue(PubcompOf(2U));
	transport.Queue(ServerPublishQoSTwo());
	transport.Queue(PubrelOf(9U));

	ClientType client(transport);
	client.SetDeliveryHandler(&RecordFlowDelivery);
	client.SetMessageHandler(&RecordFlowMessage<ClientType>);
	typename ClientType::ConnectOptions options;
	options.clientIdentifier = "abc";
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, options), ResultStatus::ok);

	std::array<uint8, 2> firstPayload{ 0x41U, 0x42U };
	typename ClientType::PublishOptions atLeastOnce;
	atLeastOnce.quality = Mqtt::QualityOfService::AtLeastOnce;
	Result<uint16> first = client.Publish("t", std::span<const uint8>(firstPayload), atLeastOnce);
	VHAL_CHECK(!first.IsErr());
	VHAL_CHECK_EQ(first.Value(), static_cast<uint16>(1U));

	std::array<uint8, 1> secondPayload{ 0x43U };
	typename ClientType::PublishOptions exactlyOnce;
	exactlyOnce.quality = Mqtt::QualityOfService::ExactlyOnce;
	Result<uint16> second = client.Publish("t", std::span<const uint8>(secondPayload), exactlyOnce);
	VHAL_CHECK(!second.IsErr());
	VHAL_CHECK_EQ(second.Value(), static_cast<uint16>(2U));

	VHAL_CHECK_EQ(client.Flush(1000U), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Disconnect(), ResultStatus::ok);

	FlowResult result;
	result.written = transport.written;
	result.deliveries = flowDeliveries;
	result.dispatched = flowDispatched;
	return result;
}


// The store calls of the flow with RecordingClient, in the order that the design gives. Each outbound identifier is looked up before it is taken.
// Flush counts the outbound entries before the wait and after each packet it handles, so each acknowledgement is followed by a count. The
// server's QoS 2 PUBLISH is looked up and added, its PUBREL removes it, and the Disconnect reports nothing and clears the store.
static std::vector<std::string> ExpectedFlowCalls() {
	return std::vector<std::string>{
		"GetOutboundState 1",
		"AddOutbound 1 AwaitingAcknowledge t 2",
		"GetOutboundState 2",
		"AddOutbound 2 AwaitingReceived t 1",
		"GetOutboundCount",
		"GetOutboundState 1",
		"RemoveOutbound 1",
		"GetOutboundCount",
		"GetOutboundState 2",
		"SetOutboundState 2 AwaitingComplete",
		"GetOutboundCount",
		"GetOutboundState 2",
		"RemoveOutbound 2",
		"GetOutboundCount",
		"HasInbound 9",
		"AddInbound 9",
		"RemoveInbound 9",
		"GetOutboundCount",
		"Clear",
	};
}


static void CheckSameDeliveries(const std::vector<DeliveryRecord>& actual, const std::vector<DeliveryRecord>& expected) {
	VHAL_CHECK_EQ(actual.size(), expected.size());
	for (std::size_t index = 0U; index < actual.size() && index < expected.size(); index++) {
		VHAL_CHECK_EQ(actual[index].identifier, expected[index].identifier);
		VHAL_CHECK_EQ(actual[index].status, expected[index].status);
	}
}


// The flow on the client with the store of the test: the bytes and the outcomes are those of the default store, and the calls are the design's.
static void TestCustomStoreFlowMatchesDefaultStore() {
	FlowResult byDefault = RunFlow<DefaultClient>();
	storeCalls.clear();
	FlowResult byRecording = RunFlow<RecordingClient>();

	VHAL_CHECK(byRecording.written == byDefault.written);
	VHAL_CHECK(!byRecording.written.empty());
	CheckSameDeliveries(byRecording.deliveries, byDefault.deliveries);
	VHAL_CHECK(byRecording.dispatched == byDefault.dispatched);
	VHAL_CHECK_EQ(byRecording.dispatched.size(), static_cast<std::size_t>(1U));

	std::vector<DeliveryRecord> expectedDeliveries{ DeliveryRecord{ 1U, ResultStatus::ok }, DeliveryRecord{ 2U, ResultStatus::ok } };
	CheckSameDeliveries(byRecording.deliveries, expectedDeliveries);
	VHAL_CHECK(storeCalls == ExpectedFlowCalls());
}


// A close with an entry in flight: the entry is reported with noConnection, through the store's own calls, and the store is cleared. The bytes
// are those of the default store, which reports the same entry.
static void TestCloseReportsEntriesThroughTheStore() {
	std::vector<uint8> expectedWritten;
	std::vector<DeliveryRecord> expectedDeliveries;
	{
		FakeTransport transport;
		transport.clockMs = &fakeNowMs;
		transport.Queue(ConnackOk());
		DefaultClient client(transport);
		client.SetDeliveryHandler(&RecordFlowDelivery);
		flowDeliveries.clear();
		typename DefaultClient::ConnectOptions options;
		options.clientIdentifier = "abc";
		VHAL_CHECK_EQ(client.Connect("broker", 1883U, options), ResultStatus::ok);
		std::array<uint8, 2> payload{ 0x41U, 0x42U };
		typename DefaultClient::PublishOptions atLeastOnce;
		atLeastOnce.quality = Mqtt::QualityOfService::AtLeastOnce;
		VHAL_CHECK(!client.Publish("t", std::span<const uint8>(payload), atLeastOnce).IsErr());
		VHAL_CHECK_EQ(client.Disconnect(), ResultStatus::ok);
		expectedWritten = transport.written;
		expectedDeliveries = flowDeliveries;
	}

	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	RecordingClient client(transport);
	client.SetDeliveryHandler(&RecordFlowDelivery);
	flowDeliveries.clear();
	storeCalls.clear();
	typename RecordingClient::ConnectOptions options;
	options.clientIdentifier = "abc";
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, options), ResultStatus::ok);
	std::array<uint8, 2> payload{ 0x41U, 0x42U };
	typename RecordingClient::PublishOptions atLeastOnce;
	atLeastOnce.quality = Mqtt::QualityOfService::AtLeastOnce;
	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(payload), atLeastOnce).IsErr());
	VHAL_CHECK_EQ(client.Disconnect(), ResultStatus::ok);

	VHAL_CHECK(transport.written == expectedWritten);
	CheckSameDeliveries(flowDeliveries, expectedDeliveries);
	VHAL_CHECK_EQ(flowDeliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK_EQ(flowDeliveries[0].status, ResultStatus::noConnection);

	std::vector<std::string> expectedCalls{
		"GetOutboundState 1",
		"AddOutbound 1 AwaitingAcknowledge t 2",
		"GetOutboundCount",
		"GetOutbound 0",
		"RemoveOutbound 1",
		"GetOutboundCount",
		"Clear",
	};
	VHAL_CHECK(storeCalls == expectedCalls);
}


// A full window sends nothing, and the identifier that it did not use is the next one: a PUBLISH after the PUBACK of the first entry takes 5.
static void TestFilledWindowSendsNothingAndKeepsTheIdentifier() {
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	transport.Queue(PubackOf(1U));
	WindowClient client(transport);
	typename WindowClient::ConnectOptions options;
	options.clientIdentifier = "abc";
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, options), ResultStatus::ok);

	std::array<uint8, 1> payload{ 0x41U };
	typename WindowClient::PublishOptions atLeastOnce;
	atLeastOnce.quality = Mqtt::QualityOfService::AtLeastOnce;
	for (uint16 expected = 1U; expected <= 4U; expected++) {
		Result<uint16> sent = client.Publish("t", std::span<const uint8>(payload), atLeastOnce);
		VHAL_CHECK(!sent.IsErr());
		VHAL_CHECK_EQ(sent.Value(), expected);
	}

	std::size_t writesBefore = transport.written.size();
	Result<uint16> refused = client.Publish("t", std::span<const uint8>(payload), atLeastOnce);
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK(refused.Error() == ResultStatus::filled);
	VHAL_CHECK_EQ(transport.written.size(), writesBefore);

	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	Result<uint16> next = client.Publish("t", std::span<const uint8>(payload), atLeastOnce);
	VHAL_CHECK(!next.IsErr());
	VHAL_CHECK_EQ(next.Value(), static_cast<uint16>(5U));
}


int main() {
	TestOutboundEntriesKeepTheOrderOfAdd();
	TestStatesAreSetAndRead();
	TestRemoveFromTheMiddleKeepsTheOrder();
	TestRefusesZeroAndHeldIdentifiers();
	TestFullStoreReturnsFilledAndRecoversAfterARemove();
	TestInboundIdentifiers();
	TestClearRemovesEverything();
	TestQualityOneStoreHasNoStateArray();
	TestInboundOnlyStore();
	TestCustomStoreFlowMatchesDefaultStore();
	TestCloseReportsEntriesThroughTheStore();
	TestFilledWindowSendsNothingAndKeepsTheIdentifier();
	return VhalCheck::Finish("TestClientSessionStore");
}
