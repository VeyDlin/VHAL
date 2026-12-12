// The session resume of the client over FakeTransport and a fake clock (MQTT 3.1.1 sections 3.1.2.4, 3.2.2.2, 4.1, 4.3.3, 4.4 and 4.6). The
// MemorySessionStore on its own: the copies, the order after a removal, outOfRange, full and Clear. Then the resume: a QoS 1 PUBLISH resent with DUP
// after a peer close; QoS 2 entries in both states, resumed in their order; Session Present 0 reported and cleared; a Clean Session 1 Connect that
// discards the kept session; the subscriptions kept across a Clean Session 0 close and cleared by Clean Session 1, and a SUBSCRIBE that got no
// SUBACK; a Disconnect with Clean Session 0; the default store with Clean Session 0; the inbound QoS 2 identifiers across a reconnect; a write
// that fails during the resend; the identifiers that skip the kept entries after the wrap; and the size against the default store.
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/ClientSessionStore.h>
#include <Protocols/Network/Mqtt/ConnectionSessionStore.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/MemorySessionStore.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <vector>


static uint32 fakeNowMs = 0U;


static uint32 FakeNowMs() {
	return fakeNowMs;
}


static uint8 HighByte(uint16 value) {
	return static_cast<uint8>(value >> 8U);
}


static uint8 LowByte(uint16 value) {
	return static_cast<uint8>(value & 0xFFU);
}


static std::vector<uint8> Bytes(std::initializer_list<uint8> values) {
	return std::vector<uint8>(values);
}


// The bytes of several parts, one after the other.
static std::vector<uint8> Join(std::initializer_list<std::vector<uint8>> parts) {
	std::vector<uint8> joined;
	for (const std::vector<uint8>& part : parts) {
		joined.insert(joined.end(), part.begin(), part.end());
	}

	return joined;
}


// The bytes that a transport holds after the given position, for a test that checks the writes of one call.
static std::vector<uint8> WrittenSince(const FakeTransport& transport, std::size_t position) {
	return std::vector<uint8>(transport.written.begin() + static_cast<std::ptrdiff_t>(position), transport.written.end());
}


static std::span<const uint8> SpanOf(const std::vector<uint8>& bytes) {
	return std::span<const uint8>(bytes);
}


// A CONNACK with return code 0 and no Session Present (MQTT 3.1.1 section 3.2.2).
static std::vector<uint8> ConnackOk() {
	return Bytes({ 0x20U, 0x02U, 0x00U, 0x00U });
}


// A CONNACK with return code 0 and Session Present 1 (MQTT 3.1.1 section 3.2.2.2).
static std::vector<uint8> ConnackSessionPresent() {
	return Bytes({ 0x20U, 0x02U, 0x01U, 0x00U });
}


// The CONNECT of the default options with Clean Session 1, client identifier "abc" and Keep Alive 60 (MQTT 3.1.1 section 3.1, 17 bytes).
static std::vector<uint8> DefaultConnect() {
	return Bytes({ 0x10U, 0x0FU, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, 0x02U, 0x00U, 0x3CU, 0x00U, 0x03U, 'a', 'b', 'c' });
}


// The CONNECT with Clean Session 0 and the same identifier and Keep Alive (MQTT 3.1.2.4, the flag is bit 1 of the connect flags).
static std::vector<uint8> KeptConnect() {
	return Bytes({ 0x10U, 0x0FU, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, 0x00U, 0x00U, 0x3CU, 0x00U, 0x03U, 'a', 'b', 'c' });
}


// A DISCONNECT (MQTT 3.1.1 section 3.14).
static std::vector<uint8> DisconnectBytes() {
	return Bytes({ 0xE0U, 0x00U });
}


// A PUBACK with the Packet Identifier given (MQTT 3.1.1 section 3.4).
static std::vector<uint8> PubackBytes(uint16 identifier) {
	return Bytes({ 0x40U, 0x02U, HighByte(identifier), LowByte(identifier) });
}


// A PUBREC with the Packet Identifier given (MQTT 3.1.1 section 3.5).
static std::vector<uint8> PubrecBytes(uint16 identifier) {
	return Bytes({ 0x50U, 0x02U, HighByte(identifier), LowByte(identifier) });
}


// A PUBREL with the Packet Identifier given, with the flags 0010 (MQTT 3.1.1 section 3.6).
static std::vector<uint8> PubrelBytes(uint16 identifier) {
	return Bytes({ 0x62U, 0x02U, HighByte(identifier), LowByte(identifier) });
}


// A PUBCOMP with the Packet Identifier given (MQTT 3.1.1 section 3.7).
static std::vector<uint8> PubcompBytes(uint16 identifier) {
	return Bytes({ 0x70U, 0x02U, HighByte(identifier), LowByte(identifier) });
}


// A PUBLISH at QoS 0 with the topic and the payload given, and no flags (MQTT 3.1.1 section 3.3).
static std::vector<uint8> PublishAtMostOnce(std::string_view topic, std::initializer_list<uint8> payload) {
	std::vector<uint8> bytes = { 0x30U, static_cast<uint8>(2U + topic.size() + payload.size()), HighByte(static_cast<uint16>(topic.size())),
		LowByte(static_cast<uint16>(topic.size())) };
	for (char character : topic) {
		bytes.push_back(static_cast<uint8>(character));
	}

	bytes.insert(bytes.end(), payload.begin(), payload.end());
	return bytes;
}


// A PUBLISH with the flags given (the low nibble of the first byte: DUP in bit 3, the QoS in bits 2 and 1, RETAIN in bit 0), on topic with
// its Packet Identifier and payload (MQTT 3.1.1 section 3.3). The Remaining Length is the topic with its length, the identifier and the payload.
static std::vector<uint8> PublishWithIdentifier(uint8 flags, std::string_view topic, uint16 identifier, std::initializer_list<uint8> payload) {
	std::vector<uint8> bytes = { static_cast<uint8>(0x30U | flags), static_cast<uint8>(2U + topic.size() + 2U + payload.size()),
		HighByte(static_cast<uint16>(topic.size())), LowByte(static_cast<uint16>(topic.size())) };
	for (char character : topic) {
		bytes.push_back(static_cast<uint8>(character));
	}

	bytes.push_back(HighByte(identifier));
	bytes.push_back(LowByte(identifier));
	bytes.insert(bytes.end(), payload.begin(), payload.end());
	return bytes;
}


// A SUBACK with the codes given (MQTT 3.1.1 section 3.9).
static std::vector<uint8> SubackBytes(uint16 identifier, std::initializer_list<uint8> codes) {
	std::vector<uint8> bytes = { 0x90U, static_cast<uint8>(2U + codes.size()), HighByte(identifier), LowByte(identifier) };
	bytes.insert(bytes.end(), codes.begin(), codes.end());
	return bytes;
}


// The client of the resume tests: QoS 2 with four entries, four subscriptions, and a RAM store that keeps the session.
using ResumeClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<FakeTransport>()
		.MaxPacketSize(256U)
		.Subscriptions(4U, 64U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.SessionStore<Mqtt::MemorySessionStore<4U, 4U, 32U, 64U>>()
		.Clock<&FakeNowMs>();
}>;


// The same client with the default store, which ends the session with each connection.
using DefaultClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<FakeTransport>()
		.MaxPacketSize(256U)
		.Subscriptions(4U, 64U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.Clock<&FakeNowMs>();
}>;


// A transport whose write fails at the write given (1 is the CONNECT of a Connect). The other writes are those of FakeTransport.
class FailingWriteTransport : public FakeTransport {
public:
	int writesSeen = 0;
	int failingWrite = 0;


	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs) {
		writesSeen++;
		if (writesSeen == failingWrite) {
			return ResultStatus::timeout;
		}

		return FakeTransport::Write(bytes, timeoutMs);
	}
};


static_assert(Mqtt::Transport<FailingWriteTransport>, "FailingWriteTransport must satisfy Mqtt::Transport");


// The client of the write failure test: the resume client over FailingWriteTransport.
using FailingClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<FailingWriteTransport>()
		.MaxPacketSize(256U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.SessionStore<Mqtt::MemorySessionStore<4U, 4U, 32U, 64U>>()
		.Clock<&FakeNowMs>();
}>;


// The options of a Connect with the Clean Session flag given and the client identifier "abc" (the default Keep Alive).
template <typename ClientType>
static typename ClientType::ConnectOptions OptionsOf(bool cleanSession) {
	typename ClientType::ConnectOptions options;
	options.clientIdentifier = "abc";
	options.cleanSession = cleanSession;
	return options;
}


template <typename ClientType>
static typename ClientType::PublishOptions OptionsAt(Mqtt::QualityOfService quality) {
	typename ClientType::PublishOptions options;
	options.quality = quality;
	return options;
}


// One outcome that the delivery handler received.
struct DeliveryRecord {
	uint16 identifier = 0U;
	ResultStatus status = ResultStatus::ok;
};


static std::vector<DeliveryRecord> deliveries;
static uint32 oldHandlerCalls = 0U;
static uint32 catchAllCalls = 0U;


static void RecordDelivery(uint16 identifier, ResultStatus status) {
	deliveries.push_back(DeliveryRecord{ identifier, status });
}


// The subscription handler of the tests that subscribe before a close, and the catch-all handler.
static void CountOldHandler(const ResumeClient::Message&) {
	oldHandlerCalls++;
}


static void CountCatchAll(const ResumeClient::Message&) {
	catchAllCalls++;
}


static void CountDefaultOldHandler(const DefaultClient::Message&) {
	oldHandlerCalls++;
}


// Sets the counters and the deliveries back to zero, at the start of each test.
static void ResetCounters() {
	fakeNowMs = 0U;
	deliveries.clear();
	oldHandlerCalls = 0U;
	catchAllCalls = 0U;
}


// The entry that the MemorySessionStore tests add. Its state follows its quality, as the client sets it.
static Mqtt::OutboundEntry EntryOf(uint16 identifier, Mqtt::QualityOfService quality, std::string_view topic, std::span<const uint8> payload) {
	Mqtt::OutboundEntry entry;
	entry.packetIdentifier = identifier;
	entry.quality = quality;
	entry.state = quality == Mqtt::QualityOfService::ExactlyOnce ? Mqtt::OutboundState::AwaitingReceived : Mqtt::OutboundState::AwaitingAcknowledge;
	entry.topic = topic;
	entry.payload = payload;
	return entry;
}


// The store of the test is in RAM, and the copies of the topic and the payload must outlive the caller's buffers.
static void TestMemoryStoreCopiesSurviveTheCallersBuffers() {
	Mqtt::MemorySessionStore<4U, 4U, 32U, 64U> store;
	std::string topic = "a/b";
	std::vector<uint8> payload = { 1U, 2U, 3U };
	Mqtt::OutboundEntry entry = EntryOf(1U, Mqtt::QualityOfService::AtLeastOnce, topic, SpanOf(payload));
	entry.retain = true;
	VHAL_CHECK_EQ(store.AddOutbound(entry), ResultStatus::ok);

	topic[0] = 'x';
	payload[0] = 9U;
	Mqtt::OutboundEntry kept = store.GetOutbound(0U);
	VHAL_CHECK(kept.topic == "a/b");
	VHAL_CHECK(kept.payload.size() == 3U);
	VHAL_CHECK(kept.payload[0] == 1U);
	VHAL_CHECK(kept.payload[2] == 3U);
	VHAL_CHECK(kept.retain);
	VHAL_CHECK(kept.quality == Mqtt::QualityOfService::AtLeastOnce);
	VHAL_CHECK(kept.state == Mqtt::OutboundState::AwaitingAcknowledge);
	VHAL_CHECK_EQ(kept.packetIdentifier, static_cast<uint16>(1U));
}


// The order of the entries is the order of AddOutbound, and a removal from the middle keeps the order of the others.
static void TestMemoryStoreKeepsTheOrderAfterRemove() {
	Mqtt::MemorySessionStore<4U, 4U, 32U, 64U> store;
	std::vector<uint8> payload = { 7U };
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::QualityOfService::AtLeastOnce, "one", SpanOf(payload))), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(2U, Mqtt::QualityOfService::ExactlyOnce, "two", SpanOf(payload))), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(3U, Mqtt::QualityOfService::AtLeastOnce, "three", SpanOf(payload))), ResultStatus::ok);
	store.RemoveOutbound(2U);
	VHAL_CHECK_EQ(store.GetOutboundCount(), static_cast<std::size_t>(2U));
	VHAL_CHECK_EQ(store.GetOutbound(0U).packetIdentifier, static_cast<uint16>(1U));
	VHAL_CHECK(store.GetOutbound(0U).topic == "one");
	VHAL_CHECK_EQ(store.GetOutbound(1U).packetIdentifier, static_cast<uint16>(3U));
	VHAL_CHECK(store.GetOutbound(1U).topic == "three");
	VHAL_CHECK(!store.GetOutboundState(2U).has_value());
	VHAL_CHECK(store.GetOutbound(2U).topic.empty());
}


// A topic or a payload one byte too large is outOfRange and kept nothing. A full store is filled, identifier 0 and a held identifier are
// invalidParameter, and Clear empties both the outbound and the inbound entries.
static void TestMemoryStoreOutOfRangeFullAndClear() {
	Mqtt::MemorySessionStore<4U, 4U, 32U, 64U> store;
	std::string longTopic(33U, 't');
	std::vector<uint8> longPayload(65U, 0x55U);
	std::vector<uint8> payload = { 1U };
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::QualityOfService::AtLeastOnce, longTopic, SpanOf(payload))), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::QualityOfService::AtLeastOnce, "a", SpanOf(longPayload))), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(store.GetOutboundCount(), static_cast<std::size_t>(0U));

	std::string fullTopic(32U, 't');
	std::vector<uint8> fullPayload(64U, 0x55U);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::QualityOfService::AtLeastOnce, fullTopic, SpanOf(fullPayload))), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(0U, Mqtt::QualityOfService::AtLeastOnce, "a", SpanOf(payload))), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::QualityOfService::AtLeastOnce, "a", SpanOf(payload))), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(2U, Mqtt::QualityOfService::AtLeastOnce, "b", SpanOf(payload))), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(3U, Mqtt::QualityOfService::AtLeastOnce, "c", SpanOf(payload))), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(4U, Mqtt::QualityOfService::AtLeastOnce, "d", SpanOf(payload))), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(5U, Mqtt::QualityOfService::AtLeastOnce, "e", SpanOf(payload))), ResultStatus::filled);
	VHAL_CHECK_EQ(store.GetOutboundCount(), static_cast<std::size_t>(4U));

	VHAL_CHECK_EQ(store.AddInbound(7U), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddInbound(8U), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddInbound(9U), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddInbound(10U), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddInbound(11U), ResultStatus::filled);
	VHAL_CHECK_EQ(store.AddInbound(0U), ResultStatus::invalidParameter);

	store.Clear();
	VHAL_CHECK_EQ(store.GetOutboundCount(), static_cast<std::size_t>(0U));
	VHAL_CHECK(!store.GetOutboundState(1U).has_value());
	VHAL_CHECK(!store.HasInbound(7U));
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::QualityOfService::AtLeastOnce, "a", SpanOf(payload))), ResultStatus::ok);
}


// A QoS 1 PUBLISH is sent, the peer closes the connection, and the client resumes with Session Present 1. The PUBLISH goes out again with DUP 1,
// and the rest of its bytes are the same. Its PUBACK then frees the entry with ok (MQTT-4.4.0-1, MQTT-3.3.1-1).
static void TestQoSOneIsResentWithDupAfterPeerClose() {
	ResetCounters();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	ResumeClient client(transport);
	client.SetDeliveryHandler(&RecordDelivery);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(false)), ResultStatus::ok);
	VHAL_CHECK(transport.written == KeptConnect());

	std::vector<uint8> payload = { 1U, 2U, 3U };
	Result<uint16> first = client.Publish("a/b", SpanOf(payload), OptionsAt<ResumeClient>(Mqtt::QualityOfService::AtLeastOnce));
	VHAL_CHECK_EQ(first.Value(), static_cast<uint16>(1U));

	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	VHAL_CHECK(deliveries.empty());

	transport.peerClosed = false;
	transport.Queue(ConnackSessionPresent());
	transport.Queue(PubackBytes(1U));
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(false)), ResultStatus::ok);
	VHAL_CHECK(transport.written == Join({ KeptConnect(), PublishWithIdentifier(0x02U, "a/b", 1U, { 1U, 2U, 3U }), KeptConnect(),
		PublishWithIdentifier(0x0AU, "a/b", 1U, { 1U, 2U, 3U }) }));

	VHAL_CHECK_EQ(client.Flush(1000U), ResultStatus::ok);
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK_EQ(deliveries[0].identifier, static_cast<uint16>(1U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::ok);
}


// Four entries in the order they were sent: a QoS 2 PUBLISH waits for its PUBREC, a QoS 1 PUBLISH waits for its PUBACK, and a QoS 2 PUBLISH
// has its PUBREC and waits for its PUBCOMP. After a resume with Session Present 1 the PUBLISH with DUP, the PUBLISH with DUP, and the PUBREL go
// out in that order, and then each entry is acknowledged in its own way (MQTT-4.6.0-1, MQTT-4.4.0-1).
static void TestQoSTwoEntriesResumeInTheirOrder() {
	ResetCounters();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	ResumeClient client(transport);
	client.SetDeliveryHandler(&RecordDelivery);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(false)), ResultStatus::ok);

	std::vector<uint8> nine = { 9U };
	std::vector<uint8> eight = { 8U };
	std::vector<uint8> seven = { 7U };
	Result<uint16> first = client.Publish("a/b", SpanOf(nine), OptionsAt<ResumeClient>(Mqtt::QualityOfService::ExactlyOnce));
	Result<uint16> second = client.Publish("a/b", SpanOf(eight), OptionsAt<ResumeClient>(Mqtt::QualityOfService::AtLeastOnce));
	Result<uint16> third = client.Publish("a/b", SpanOf(seven), OptionsAt<ResumeClient>(Mqtt::QualityOfService::ExactlyOnce));
	VHAL_CHECK_EQ(first.Value(), static_cast<uint16>(1U));
	VHAL_CHECK_EQ(second.Value(), static_cast<uint16>(2U));
	VHAL_CHECK_EQ(third.Value(), static_cast<uint16>(3U));

	transport.Queue(PubrecBytes(3U));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK(transport.written == Join({ KeptConnect(), PublishWithIdentifier(0x04U, "a/b", 1U, { 9U }),
		PublishWithIdentifier(0x02U, "a/b", 2U, { 8U }), PublishWithIdentifier(0x04U, "a/b", 3U, { 7U }), PubrelBytes(3U) }));

	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	transport.peerClosed = false;
	transport.Queue(ConnackSessionPresent());
	std::vector<uint8> beforeReconnect = transport.written;
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(false)), ResultStatus::ok);
	VHAL_CHECK(transport.written == Join({ beforeReconnect, KeptConnect(), PublishWithIdentifier(0x0CU, "a/b", 1U, { 9U }),
		PublishWithIdentifier(0x0AU, "a/b", 2U, { 8U }), PubrelBytes(3U) }));

	transport.Queue(PubackBytes(2U));
	transport.Queue(PubcompBytes(3U));
	transport.Queue(PubrecBytes(1U));
	transport.Queue(PubcompBytes(1U));
	VHAL_CHECK_EQ(client.Flush(1000U), ResultStatus::ok);
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(3U));
	VHAL_CHECK_EQ(deliveries[0].identifier, static_cast<uint16>(2U));
	VHAL_CHECK_EQ(deliveries[1].identifier, static_cast<uint16>(3U));
	VHAL_CHECK_EQ(deliveries[2].identifier, static_cast<uint16>(1U));
	VHAL_CHECK(deliveries[2].status == ResultStatus::ok);
}


// Session Present 0 (MQTT 3.1.1 section 3.2.2.2): the kept entries are reported with noConnection in their order, nothing is resent, and the
// subscriptions are cleared, so a message for the old filter goes to the catch-all.
static void TestSessionPresentZeroReportsAndClearsTheSession() {
	ResetCounters();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	ResumeClient client(transport);
	client.SetDeliveryHandler(&RecordDelivery);
	client.SetMessageHandler(&CountCatchAll);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(false)), ResultStatus::ok);

	transport.Queue(SubackBytes(1U, { 0x00U }));
	VHAL_CHECK_EQ(client.Subscribe("a/b", &CountOldHandler), ResultStatus::ok);
	std::vector<uint8> one = { 1U };
	std::vector<uint8> four = { 4U };
	Result<uint16> second = client.Publish("a/b", SpanOf(one), OptionsAt<ResumeClient>(Mqtt::QualityOfService::AtLeastOnce));
	Result<uint16> third = client.Publish("a/b", SpanOf(four), OptionsAt<ResumeClient>(Mqtt::QualityOfService::ExactlyOnce));
	VHAL_CHECK_EQ(second.Value(), static_cast<uint16>(2U));
	VHAL_CHECK_EQ(third.Value(), static_cast<uint16>(3U));

	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	VHAL_CHECK(deliveries.empty());

	transport.peerClosed = false;
	transport.Queue(ConnackOk());
	std::size_t before = transport.written.size();
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(false)), ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, before) == KeptConnect());
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(2U));
	VHAL_CHECK_EQ(deliveries[0].identifier, static_cast<uint16>(2U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::noConnection);
	VHAL_CHECK_EQ(deliveries[1].identifier, static_cast<uint16>(3U));
	VHAL_CHECK(deliveries[1].status == ResultStatus::noConnection);
	VHAL_CHECK_EQ(client.Flush(0U), ResultStatus::ok);

	transport.Queue(PublishAtMostOnce("a/b", { 6U }));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(catchAllCalls, 1U);
	VHAL_CHECK_EQ(oldHandlerCalls, 0U);
}


// A kept session belongs to the server and the identity that made it (ClientSessionStore.h, rule 8). A Connect with Clean Session 0 to another
// host, with another Client Identifier, or with another User Name discards it before CONNECT is sent: the entries are reported with
// noConnection, the subscriptions are cleared, and nothing is resent, even when the CONNACK has Session Present 1.
static void TestKeptSessionIsNotResentToAnotherIdentity() {
	for (int change = 0; change < 3; change++) {
		ResetCounters();
		FakeTransport transport;
		transport.clockMs = &fakeNowMs;
		transport.Queue(ConnackOk());
		ResumeClient client(transport);
		client.SetDeliveryHandler(&RecordDelivery);
		client.SetMessageHandler(&CountCatchAll);
		VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(false)), ResultStatus::ok);

		transport.Queue(SubackBytes(1U, { 0x00U }));
		VHAL_CHECK_EQ(client.Subscribe("a/b", &CountOldHandler), ResultStatus::ok);
		std::vector<uint8> one = { 1U };
		Result<uint16> sent = client.Publish("a/b", SpanOf(one), OptionsAt<ResumeClient>(Mqtt::QualityOfService::AtLeastOnce));
		VHAL_CHECK_EQ(sent.Value(), static_cast<uint16>(2U));

		transport.CloseFromPeer();
		VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
		VHAL_CHECK(deliveries.empty());

		transport.peerClosed = false;
		transport.Queue(ConnackSessionPresent());
		std::size_t before = transport.written.size();
		ResumeClient::ConnectOptions options = OptionsOf<ResumeClient>(false);
		const char* host = "broker";
		if (change == 0) {
			host = "other";
		} else if (change == 1) {
			options.clientIdentifier = "xyz";
		} else {
			options.userName = std::string_view("u");
		}

		VHAL_CHECK_EQ(client.Connect(host, 1883U, options), ResultStatus::ok);
		std::vector<uint8> written = WrittenSince(transport, before);
		VHAL_CHECK(!written.empty());
		VHAL_CHECK_EQ(written[0], static_cast<uint8>(0x10U));
		VHAL_CHECK_EQ(written.size(), static_cast<std::size_t>(written[1]) + 2U);
		VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
		VHAL_CHECK_EQ(deliveries[0].identifier, static_cast<uint16>(2U));
		VHAL_CHECK(deliveries[0].status == ResultStatus::noConnection);
		VHAL_CHECK_EQ(client.Flush(0U), ResultStatus::ok);

		transport.Queue(PublishAtMostOnce("a/b", { 6U }));
		VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
		VHAL_CHECK_EQ(catchAllCalls, 1U);
		VHAL_CHECK_EQ(oldHandlerCalls, 0U);
	}
}


// A Connect with Clean Session 1 discards the session that the client holds before CONNECT is sent (MQTT-3.1.2-6): the kept entry is reported
// with noConnection, the subscriptions are cleared, and nothing is resent.
static void TestCleanSessionOneDiscardsTheKeptSession() {
	ResetCounters();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	ResumeClient client(transport);
	client.SetDeliveryHandler(&RecordDelivery);
	client.SetMessageHandler(&CountCatchAll);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(false)), ResultStatus::ok);

	transport.Queue(SubackBytes(1U, { 0x00U }));
	VHAL_CHECK_EQ(client.Subscribe("a/b", &CountOldHandler), ResultStatus::ok);
	std::vector<uint8> one = { 1U };
	Result<uint16> second = client.Publish("a/b", SpanOf(one), OptionsAt<ResumeClient>(Mqtt::QualityOfService::AtLeastOnce));
	VHAL_CHECK_EQ(second.Value(), static_cast<uint16>(2U));

	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	VHAL_CHECK(deliveries.empty());

	transport.peerClosed = false;
	transport.Queue(ConnackOk());
	std::size_t before = transport.written.size();
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(true)), ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, before) == DefaultConnect());
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK_EQ(deliveries[0].identifier, static_cast<uint16>(2U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::noConnection);

	transport.Queue(PublishAtMostOnce("a/b", { 6U }));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(catchAllCalls, 1U);
	VHAL_CHECK_EQ(oldHandlerCalls, 0U);
}


// A subscription of a Clean Session 0 connection is kept across the close: the server keeps it too (MQTT-3.1.2-5). After the resume with Session
// Present 1, a message for the filter reaches the old handler, and not the catch-all.
static void TestSubscriptionIsKeptAcrossCleanSessionZeroClose() {
	ResetCounters();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	ResumeClient client(transport);
	client.SetMessageHandler(&CountCatchAll);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(false)), ResultStatus::ok);

	transport.Queue(SubackBytes(1U, { 0x00U }));
	VHAL_CHECK_EQ(client.Subscribe("a/b", &CountOldHandler), ResultStatus::ok);
	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);

	transport.peerClosed = false;
	transport.Queue(ConnackSessionPresent());
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(false)), ResultStatus::ok);
	transport.Queue(PublishAtMostOnce("a/b", { 6U }));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(oldHandlerCalls, 1U);
	VHAL_CHECK_EQ(catchAllCalls, 0U);
}


// A SUBSCRIBE that got no SUBACK before the timeout closed the connection: the server may hold that subscription, so the slot is kept with
// Clean Session 0 (MQTT 3.1.1 section 3.8.4).
static void TestSubscribeWithoutSubackIsKeptAcrossCleanSessionZeroClose() {
	ResetCounters();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	ResumeClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(false)), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Subscribe("a/b", &CountOldHandler, Mqtt::QualityOfService::AtMostOnce, 1000U), ResultStatus::timeout);
	VHAL_CHECK(!client.IsConnected());

	transport.Queue(ConnackSessionPresent());
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(false)), ResultStatus::ok);
	transport.Queue(PublishAtMostOnce("a/b", { 6U }));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(oldHandlerCalls, 1U);
}


// A subscription of a Clean Session 1 connection is cleared by the close, and the next Connect with Clean Session 1 finds no subscription.
static void TestSubscriptionIsClearedByCleanSessionOne() {
	ResetCounters();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	ResumeClient client(transport);
	client.SetMessageHandler(&CountCatchAll);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(true)), ResultStatus::ok);

	transport.Queue(SubackBytes(1U, { 0x00U }));
	VHAL_CHECK_EQ(client.Subscribe("a/b", &CountOldHandler), ResultStatus::ok);
	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);

	transport.peerClosed = false;
	transport.Queue(ConnackOk());
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(true)), ResultStatus::ok);
	transport.Queue(PublishAtMostOnce("a/b", { 6U }));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(oldHandlerCalls, 0U);
	VHAL_CHECK_EQ(catchAllCalls, 1U);
}


// Disconnect with Clean Session 0 sends DISCONNECT and closes, and the session is kept, so the resume after it resends the QoS 1 entry.
static void TestDisconnectWithCleanSessionZeroKeepsTheSession() {
	ResetCounters();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	ResumeClient client(transport);
	client.SetDeliveryHandler(&RecordDelivery);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(false)), ResultStatus::ok);

	std::vector<uint8> one = { 1U };
	Result<uint16> published = client.Publish("a/b", SpanOf(one), OptionsAt<ResumeClient>(Mqtt::QualityOfService::AtLeastOnce));
	VHAL_CHECK_EQ(published.Value(), static_cast<uint16>(1U));
	VHAL_CHECK_EQ(client.Disconnect(), ResultStatus::ok);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(deliveries.empty());

	transport.Queue(ConnackSessionPresent());
	transport.Queue(PubackBytes(1U));
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(false)), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Flush(1000U), ResultStatus::ok);
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::ok);
	VHAL_CHECK(transport.written == Join({ KeptConnect(), PublishWithIdentifier(0x02U, "a/b", 1U, { 1U }), DisconnectBytes(), KeptConnect(),
		PublishWithIdentifier(0x0AU, "a/b", 1U, { 1U }) }));
}


// The default store with Clean Session 0: it keeps no copies and no session, so the close reports the entry with noConnection and clears the
// store, and the resume sends nothing. The subscription is kept, as for every store with Clean Session 0 (ClientSessionStore.h, rule 7 and the
// subscription rule of Client.h).
static void TestDefaultStoreCleanSessionZeroReportsAndClears() {
	ResetCounters();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	DefaultClient client(transport);
	client.SetDeliveryHandler(&RecordDelivery);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<DefaultClient>(false)), ResultStatus::ok);

	transport.Queue(SubackBytes(1U, { 0x00U }));
	VHAL_CHECK_EQ(client.Subscribe("a/b", &CountDefaultOldHandler), ResultStatus::ok);
	std::vector<uint8> one = { 1U };
	Result<uint16> published = client.Publish("a/b", SpanOf(one), OptionsAt<DefaultClient>(Mqtt::QualityOfService::AtLeastOnce));
	VHAL_CHECK_EQ(published.Value(), static_cast<uint16>(2U));

	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK_EQ(deliveries[0].identifier, static_cast<uint16>(2U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::noConnection);

	transport.peerClosed = false;
	transport.Queue(ConnackSessionPresent());
	std::size_t before = transport.written.size();
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<DefaultClient>(false)), ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, before) == KeptConnect());

	transport.Queue(PublishAtMostOnce("a/b", { 6U }));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(oldHandlerCalls, 1U);
}


// The inbound QoS 2 identifier is kept across a reconnect with Clean Session 0. The server's PUBLISH with that identifier, resent after the
// resume, gets a PUBREC and no second dispatch, and its PUBREL gets a PUBCOMP and frees the identifier (MQTT 3.1.1 section 4.3.3).
static void TestInboundQoSTwoIdentifierIsKeptAcrossReconnect() {
	ResetCounters();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	ResumeClient client(transport);
	client.SetMessageHandler(&CountCatchAll);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(false)), ResultStatus::ok);

	transport.Queue(PublishWithIdentifier(0x04U, "a/b", 7U, { 5U }));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(catchAllCalls, 1U);
	VHAL_CHECK(transport.written == Join({ KeptConnect(), PubrecBytes(7U) }));

	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	transport.peerClosed = false;

	transport.Queue(ConnackSessionPresent());
	transport.Queue(PublishWithIdentifier(0x0CU, "a/b", 7U, { 5U }));
	transport.Queue(PubrelBytes(7U));
	transport.Queue(PubrelBytes(7U));
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(false)), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(catchAllCalls, 1U);
	VHAL_CHECK(transport.written == Join({ KeptConnect(), PubrecBytes(7U), KeptConnect(), PubrecBytes(7U), PubcompBytes(7U), PubcompBytes(7U) }));
}


// A write that fails during the resend: Connect returns the error, the connection is closed, and the entries are still kept, so the next resume
// sends the PUBLISH again (MQTT 3.1.1 section 4.4). Write 1 is the CONNECT of the Connect, and write 2 is the head of the resent PUBLISH.
static void TestWriteFailureDuringResendKeepsTheEntries() {
	ResetCounters();
	FailingWriteTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	FailingClient client(transport);
	client.SetDeliveryHandler(&RecordDelivery);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<FailingClient>(false)), ResultStatus::ok);

	std::vector<uint8> one = { 1U };
	Result<uint16> published = client.Publish("a/b", SpanOf(one), OptionsAt<FailingClient>(Mqtt::QualityOfService::AtLeastOnce));
	VHAL_CHECK_EQ(published.Value(), static_cast<uint16>(1U));
	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	transport.peerClosed = false;

	transport.writesSeen = 0;
	transport.failingWrite = 2;
	transport.Queue(ConnackSessionPresent());
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<FailingClient>(false)), ResultStatus::timeout);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(deliveries.empty());

	transport.writesSeen = 0;
	transport.failingWrite = 0;
	transport.Queue(ConnackSessionPresent());
	std::size_t before = transport.written.size();
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<FailingClient>(false)), ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, before) == Join({ KeptConnect(), PublishWithIdentifier(0x0AU, "a/b", 1U, { 1U }) }));
}


// One QoS 1 PUBLISH, published and acknowledged, for the identifier loop of the test below.
static uint16 PublishAndAcknowledge(ResumeClient& client, FakeTransport& transport) {
	std::vector<uint8> payload = { 1U };
	Result<uint16> published = client.Publish("a/b", SpanOf(payload), OptionsAt<ResumeClient>(Mqtt::QualityOfService::AtLeastOnce));
	uint16 identifier = published.Value();
	transport.Queue(PubackBytes(identifier));
	(void)client.Poll(0U);
	return identifier;
}


// The identifiers skip the kept entries after a reconnect (MQTT 3.1.1 section 2.3.1). The counter is run to its wrap with each PUBLISH acknowledged,
// then two entries are left in flight at 65535 and 1. After the resume, the counter passes them and takes 2, which no entry holds.
static void TestIdentifiersSkipTheKeptEntriesAfterTheWrap() {
	ResetCounters();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	ResumeClient client(transport);
	client.SetDeliveryHandler(&RecordDelivery);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(false)), ResultStatus::ok);

	uint16 last = 0U;
	for (uint32 count = 0U; count < 65534U; count++) {
		last = PublishAndAcknowledge(client, transport);
	}

	VHAL_CHECK_EQ(last, static_cast<uint16>(65534U));
	std::vector<uint8> one = { 1U };
	Result<uint16> highest = client.Publish("a/b", SpanOf(one), OptionsAt<ResumeClient>(Mqtt::QualityOfService::AtLeastOnce));
	Result<uint16> lowest = client.Publish("a/b", SpanOf(one), OptionsAt<ResumeClient>(Mqtt::QualityOfService::AtLeastOnce));
	VHAL_CHECK_EQ(highest.Value(), static_cast<uint16>(65535U));
	VHAL_CHECK_EQ(lowest.Value(), static_cast<uint16>(1U));

	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	transport.peerClosed = false;
	transport.Queue(ConnackSessionPresent());
	std::size_t before = transport.written.size();
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ResumeClient>(false)), ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, before) == Join({ KeptConnect(), PublishWithIdentifier(0x0AU, "a/b", 65535U, { 1U }),
		PublishWithIdentifier(0x0AU, "a/b", 1U, { 1U }) }));

	uint16 identifierInLoop = 0U;
	for (uint32 count = 2U; count <= 65534U; count++) {
		identifierInLoop = PublishAndAcknowledge(client, transport);
		VHAL_CHECK(identifierInLoop != 65535U);
		VHAL_CHECK(identifierInLoop != 1U);
	}

	VHAL_CHECK_EQ(identifierInLoop, static_cast<uint16>(65534U));
	Result<uint16> afterSkip = client.Publish("a/b", SpanOf(one), OptionsAt<ResumeClient>(Mqtt::QualityOfService::AtLeastOnce));
	VHAL_CHECK_EQ(afterSkip.Value(), static_cast<uint16>(2U));
}


// The size of a client with the RAM store is the size of the default store plus the store's copies: its topics and payloads of the bounds.
static_assert(sizeof(void*) != 8U || sizeof(ResumeClient) >= sizeof(DefaultClient) + 4U * 32U + 4U * 64U,
	"MQTT: a client with MemorySessionStore must be larger than the default store by the copies of the store");
static_assert(sizeof(Mqtt::MemorySessionStore<4U, 4U, 32U, 64U>) >= 4U * (32U + 64U),
	"MQTT: MemorySessionStore must hold its topic and payload copies");


int main() {
	TestMemoryStoreCopiesSurviveTheCallersBuffers();
	TestMemoryStoreKeepsTheOrderAfterRemove();
	TestMemoryStoreOutOfRangeFullAndClear();
	TestQoSOneIsResentWithDupAfterPeerClose();
	TestQoSTwoEntriesResumeInTheirOrder();
	TestSessionPresentZeroReportsAndClearsTheSession();
	TestKeptSessionIsNotResentToAnotherIdentity();
	TestCleanSessionOneDiscardsTheKeptSession();
	TestSubscriptionIsKeptAcrossCleanSessionZeroClose();
	TestSubscribeWithoutSubackIsKeptAcrossCleanSessionZeroClose();
	TestSubscriptionIsClearedByCleanSessionOne();
	TestDisconnectWithCleanSessionZeroKeepsTheSession();
	TestDefaultStoreCleanSessionZeroReportsAndClears();
	TestInboundQoSTwoIdentifierIsKeptAcrossReconnect();
	TestWriteFailureDuringResendKeepsTheEntries();
	TestIdentifiersSkipTheKeptEntriesAfterTheWrap();
	return VhalCheck::Finish("TestClientResume");
}
