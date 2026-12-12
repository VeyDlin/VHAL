// The subscriptions of the MQTT client over FakeTransport and a fake clock: the SUBSCRIBE and UNSUBSCRIBE bytes, the SUBACK return codes and
// the wrong SUBACK, the timeout, a PUBLISH before the SUBACK, a repeated filter, a full table, a filter that is too long or invalid, the
// dispatch to overlapping filters and to the catch-all, an Unsubscribe of an unknown filter, a PUBLISH between UNSUBSCRIBE and UNSUBACK,
// the table cleared by Disconnect and by a peer close, the reentrancy of a message handler, the keep-alive during a long wait, and the size
// of a client without subscriptions.
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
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


static std::vector<uint8> Concat(const std::vector<uint8>& first, const std::vector<uint8>& second) {
	std::vector<uint8> joined = first;
	joined.insert(joined.end(), second.begin(), second.end());
	return joined;
}


// The CONNECT of SubOptions: client identifier "abc", Clean Session 1 and Keep Alive 60 (MQTT 3.1.1 section 3.1, 17 bytes).
static std::vector<uint8> DefaultConnect() {
	return Bytes({ 0x10U, 0x0FU, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, 0x02U, 0x00U, 0x3CU, 0x00U, 0x03U, 'a', 'b', 'c' });
}


// A CONNACK with return code 0 and no Session Present (MQTT 3.1.1 section 3.2).
static std::vector<uint8> Connack() {
	return Bytes({ 0x20U, 0x02U, 0x00U, 0x00U });
}


// The SUBSCRIBE of one filter at QoS 0 (MQTT 3.1.1 section 3.8.3): the fixed header 0x82, the Packet Identifier, the filter, and the QoS byte.
static std::vector<uint8> SubscribeBytes(uint16 identifier, std::string_view filter) {
	std::vector<uint8> bytes = { 0x82U, static_cast<uint8>(2U + 2U + filter.size() + 1U), HighByte(identifier), LowByte(identifier),
		HighByte(static_cast<uint16>(filter.size())), LowByte(static_cast<uint16>(filter.size())) };
	for (char character : filter) {
		bytes.push_back(static_cast<uint8>(character));
	}

	bytes.push_back(0x00U);
	return bytes;
}


// The UNSUBSCRIBE of one filter (MQTT 3.1.1 section 3.10.3): the fixed header 0xA2, the Packet Identifier and the filter.
static std::vector<uint8> UnsubscribeBytes(uint16 identifier, std::string_view filter) {
	std::vector<uint8> bytes = { 0xA2U, static_cast<uint8>(2U + 2U + filter.size()), HighByte(identifier), LowByte(identifier),
		HighByte(static_cast<uint16>(filter.size())), LowByte(static_cast<uint16>(filter.size())) };
	for (char character : filter) {
		bytes.push_back(static_cast<uint8>(character));
	}

	return bytes;
}


// A SUBACK with the Packet Identifier and the return codes given (MQTT 3.1.1 section 3.9).
static std::vector<uint8> SubackBytes(uint16 identifier, std::initializer_list<uint8> codes) {
	std::vector<uint8> bytes = { 0x90U, static_cast<uint8>(2U + codes.size()), HighByte(identifier), LowByte(identifier) };
	bytes.insert(bytes.end(), codes.begin(), codes.end());
	return bytes;
}


// An UNSUBACK with the Packet Identifier given (MQTT 3.1.1 section 3.11).
static std::vector<uint8> UnsubackBytes(uint16 identifier) {
	return Bytes({ 0xB0U, 0x02U, HighByte(identifier), LowByte(identifier) });
}


// A PUBLISH at QoS 0 with no retain flag (MQTT 3.1.1 section 3.3).
static std::vector<uint8> PublishBytes(std::string_view topic, std::initializer_list<uint8> payload) {
	std::vector<uint8> bytes = { 0x30U, static_cast<uint8>(2U + topic.size() + payload.size()), HighByte(static_cast<uint16>(topic.size())),
		LowByte(static_cast<uint16>(topic.size())) };
	for (char character : topic) {
		bytes.push_back(static_cast<uint8>(character));
	}

	bytes.insert(bytes.end(), payload.begin(), payload.end());
	return bytes;
}


static std::vector<uint8> PingResponseBytes() {
	return Bytes({ 0xD0U, 0x00U });
}


static std::vector<uint8> DisconnectBytes() {
	return Bytes({ 0xE0U, 0x00U });
}


// The fake transport with the server's answers to the client's packets. Each PINGREQ is answered by a PINGRESP at once. When
// subackAfterPings is above 0, the SUBACK of the last SUBSCRIBE is queued after that many PINGREQ packets, so a wait lasts through them.
class AnsweringTransport : public FakeTransport {
public:
	int pingRequests = 0;
	int subackAfterPings = 0;


private:
	uint16 lastSubscribeIdentifier = 0U;


public:
	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs) {
		ResultStatus status = FakeTransport::Write(bytes, timeoutMs);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (bytes.size() == 2U && bytes[0] == 0xC0U) {
			pingRequests++;
			Queue(PingResponseBytes());
			if (subackAfterPings > 0 && pingRequests == subackAfterPings) {
				Queue(SubackBytes(lastSubscribeIdentifier, { 0x00U }));
			}
		}

		if (bytes.size() >= 4U && bytes[0] == 0x82U) {
			lastSubscribeIdentifier = static_cast<uint16>((static_cast<uint16>(bytes[2]) << 8U) | bytes[3]);
		}

		return ResultStatus::ok;
	}
};


static_assert(Mqtt::Transport<AnsweringTransport>, "AnsweringTransport must satisfy Mqtt::Transport");


// The client with subscriptions: four slots, each filter at most 64 bytes.
using SubClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Transport<AnsweringTransport>().MaxPacketSize(256U).Subscriptions(4U, 64U).Clock<&FakeNowMs>();
}>;


// A client with no subscriptions, which is the client of the publish path alone.
using PlainClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().MaxPacketSize(256U).Clock<&FakeNowMs>();
}>;


// The same client with four subscriptions of 64 bytes, to compare the size of the table with the size of the client without one.
using FourSlotClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().MaxPacketSize(256U).Subscriptions(4U, 64U).Clock<&FakeNowMs>();
}>;


// The size of a client without subscriptions, measured at 1ea679d (the client core before Subscribe was added) on a 64-bit host with GCC
// 15.2: 608 bytes. Every field of the client is of a fixed size, so the value does not depend on the compiler on a 64-bit host. The
// table of Subscriptions(4, 64) must cost at least its four filters. The 608 is a tripwire for modules that are off: a module that adds
// a byte to a client that does not use it fails here. A change of the core itself updates the number in the same commit.
static_assert(std::is_empty_v<Mqtt::SubscriptionTable<Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().Clock<&FakeNowMs>();
}>::HandlerType, 0U, 64U>>, "MQTT: the table of zero subscriptions must be an empty class");
static_assert(sizeof(void*) != 8U || sizeof(PlainClient) == 608U, "MQTT: a client without subscriptions must keep its size of 608 bytes");
static_assert(sizeof(FourSlotClient) >= sizeof(PlainClient) + 4U * 64U, "MQTT: four slots of 64 bytes must cost at least 4 x 64 bytes");


static std::array<int, 6> handlerCalls{};
static std::string lastTopic;
static std::vector<uint8> lastPayload;


// A handler that counts its calls. Index 5 is used for the catch-all of SetMessageHandler.
template <std::size_t Index>
static void CountHandler(const SubClient::Message& message) {
	handlerCalls[Index]++;
	lastTopic.assign(message.topic);
	lastPayload.assign(message.payload.begin(), message.payload.end());
}


static void ResetCounts() {
	handlerCalls.fill(0);
	lastTopic.clear();
	lastPayload.clear();
}


static SubClient::ConnectOptions SubOptions() {
	SubClient::ConnectOptions options;
	options.clientIdentifier = "abc";
	return options;
}


// The results of the calls that a handler makes, and the client they are made on.
static SubClient* reentrantClient = nullptr;
static ResultStatus reentrantSubscribe = ResultStatus::ok;
static ResultStatus reentrantUnsubscribe = ResultStatus::ok;
static ResultStatus reentrantPoll = ResultStatus::ok;
static ResultStatus reentrantConnect = ResultStatus::ok;
static ResultStatus reentrantPublish = ResultStatus::ok;
static ResultStatus reentrantDisconnect = ResultStatus::ok;
static constexpr std::array<uint8, 2> replyPayload{ 1U, 2U };


// The handler that calls Subscribe, Unsubscribe, Poll and Connect. Each one must return busy.
static void CallEveryBlockedCallFromHandler(const SubClient::Message& message) {
	handlerCalls[0]++;
	lastTopic.assign(message.topic);
	reentrantSubscribe = reentrantClient->Subscribe("other/x", &CountHandler<1>);
	reentrantUnsubscribe = reentrantClient->Unsubscribe("a/b");
	reentrantPoll = reentrantClient->Poll(0U);
	reentrantConnect = reentrantClient->Connect("broker", 1883U, SubOptions());
}


// The handler that calls Publish. The reply goes out while the message is still being dispatched.
static void PublishFromHandler(const SubClient::Message& message) {
	handlerCalls[0]++;
	lastTopic.assign(message.topic);
	reentrantPublish = reentrantClient->Publish("reply", std::span<const uint8>(replyPayload));
}


// The handler that calls Disconnect.
static void DisconnectFromHandler(const SubClient::Message& message) {
	handlerCalls[0]++;
	lastTopic.assign(message.topic);
	reentrantDisconnect = reentrantClient->Disconnect();
}


static void AttachClock(FakeTransport& transport) {
	transport.clockMs = &fakeNowMs;
}


// Subscribe with the answer that the SUBACK brings, and the bytes the connection has sent before it.
static void TestSubscribeAndUnsubscribeSendTheSpecBytes() {
	fakeNowMs = 0U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.Queue(Connack());
	transport.Queue(SubackBytes(1U, { 0x00U }));
	transport.Queue(UnsubackBytes(2U));
	SubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Subscribe("news/#", &CountHandler<0>), ResultStatus::ok);
	std::vector<uint8> afterSubscribe = Concat(DefaultConnect(), SubscribeBytes(1U, "news/#"));
	VHAL_CHECK(transport.written == afterSubscribe);

	VHAL_CHECK_EQ(client.Unsubscribe("news/#"), ResultStatus::ok);
	std::vector<uint8> afterUnsubscribe = Concat(afterSubscribe, UnsubscribeBytes(2U, "news/#"));
	VHAL_CHECK(transport.written == afterUnsubscribe);
}


// A SUBACK with 0x80 is a nack: the slot is freed, the connection stays open, and the filter is no longer subscribed.
static void TestSubackFailureIsNackAndFreesTheSlot() {
	fakeNowMs = 0U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.Queue(Connack());
	transport.Queue(SubackBytes(1U, { 0x80U }));
	transport.Queue(SubackBytes(2U, { 0x00U }));
	SubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Subscribe("x/y", &CountHandler<0>), ResultStatus::nack);
	VHAL_CHECK(client.IsConnected());

	std::size_t writesBefore = static_cast<std::size_t>(transport.writeCount);
	VHAL_CHECK_EQ(client.Unsubscribe("x/y"), ResultStatus::notFound);
	VHAL_CHECK_EQ(static_cast<std::size_t>(transport.writeCount), writesBefore);

	VHAL_CHECK_EQ(client.Subscribe("x/y", &CountHandler<0>), ResultStatus::ok);
}


// A SUBACK that grants QoS 1 or 2 to a QoS 0 request is a protocol error, and the connection closes (MQTT-3.8.4-5 and -6).
static void TestGrantedQualityAboveRequestedIsProtocolError() {
	fakeNowMs = 0U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.Queue(Connack());
	transport.Queue(SubackBytes(1U, { 0x01U }));
	SubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Subscribe("a/b", &CountHandler<0>), ResultStatus::protocolError);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());

	AnsweringTransport secondTransport;
	AttachClock(secondTransport);
	secondTransport.Queue(Connack());
	secondTransport.Queue(SubackBytes(1U, { 0x02U }));
	SubClient secondClient(secondTransport);
	VHAL_CHECK_EQ(secondClient.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);

	VHAL_CHECK_EQ(secondClient.Subscribe("a/b", &CountHandler<0>), ResultStatus::protocolError);
	VHAL_CHECK(!secondClient.IsConnected());
}


// A SUBACK with another Packet Identifier, or a SUBACK with two return codes for one filter, is a protocol error (MQTT-3.8.4-2 and -5).
static void TestWrongSubackIdentifierOrCountIsProtocolError() {
	fakeNowMs = 0U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.Queue(Connack());
	transport.Queue(SubackBytes(7U, { 0x00U }));
	SubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Subscribe("a/b", &CountHandler<0>), ResultStatus::protocolError);
	VHAL_CHECK(!client.IsConnected());

	AnsweringTransport secondTransport;
	AttachClock(secondTransport);
	secondTransport.Queue(Connack());
	secondTransport.Queue(SubackBytes(1U, { 0x00U, 0x00U }));
	SubClient secondClient(secondTransport);
	VHAL_CHECK_EQ(secondClient.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);

	VHAL_CHECK_EQ(secondClient.Subscribe("a/b", &CountHandler<0>), ResultStatus::protocolError);
	VHAL_CHECK(!secondClient.IsConnected());
}


// No SUBACK in time: the wait returns timeout after 500 ms, the connection closes, and the table is cleared, so a later Unsubscribe is
// notFound after a new Connect.
static void TestSubscribeTimeoutClosesAndClearsTheTable() {
	fakeNowMs = 1000U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.Queue(Connack());
	SubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Subscribe("a/b", &CountHandler<0>, 500U), ResultStatus::timeout);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK_EQ(fakeNowMs, 1500U);

	transport.Queue(Connack());
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Unsubscribe("a/b"), ResultStatus::notFound);
}


// A PUBLISH that the server sends before the SUBACK reaches the new handler (MQTT 3.1.1 section 3.8.4).
static void TestPublishBeforeSubackReachesTheNewHandler() {
	fakeNowMs = 0U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.Queue(Connack());
	transport.Queue(PublishBytes("news/x", { 9U, 8U, 7U }));
	transport.Queue(SubackBytes(1U, { 0x00U }));
	SubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);
	ResetCounts();

	VHAL_CHECK_EQ(client.Subscribe("news/#", &CountHandler<0>), ResultStatus::ok);
	VHAL_CHECK_EQ(handlerCalls[0], 1);
	VHAL_CHECK(lastTopic == "news/x");
	VHAL_CHECK(lastPayload == std::vector<uint8>({ 9U, 8U, 7U }));
}


// A SUBSCRIBE for a filter that is already subscribed replaces the handler and is sent again (MQTT 3.1.1 section 3.8.4).
static void TestSameFilterTwiceReplacesTheHandlerAndSendsAgain() {
	fakeNowMs = 0U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.Queue(Connack());
	transport.Queue(SubackBytes(1U, { 0x00U }));
	transport.Queue(SubackBytes(2U, { 0x00U }));
	transport.Queue(PublishBytes("a/b", { 1U }));
	SubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);
	ResetCounts();

	VHAL_CHECK_EQ(client.Subscribe("a/b", &CountHandler<0>), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Subscribe("a/b", &CountHandler<1>), ResultStatus::ok);
	std::vector<uint8> expected = Concat(Concat(DefaultConnect(), SubscribeBytes(1U, "a/b")), SubscribeBytes(2U, "a/b"));
	VHAL_CHECK(transport.written == expected);

	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(handlerCalls[0], 0);
	VHAL_CHECK_EQ(handlerCalls[1], 1);
}


// With the four slots in use, a fifth Subscribe returns filled and sends nothing.
static void TestFullTableIsFilledAndSendsNothing() {
	fakeNowMs = 0U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.Queue(Connack());
	for (uint16 identifier = 1U; identifier <= 4U; identifier++) {
		transport.Queue(SubackBytes(identifier, { 0x00U }));
	}

	SubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Subscribe("a", &CountHandler<0>), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Subscribe("b", &CountHandler<0>), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Subscribe("c", &CountHandler<0>), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Subscribe("d", &CountHandler<0>), ResultStatus::ok);

	std::size_t writesBefore = static_cast<std::size_t>(transport.writeCount);
	VHAL_CHECK_EQ(client.Subscribe("e", &CountHandler<0>), ResultStatus::filled);
	VHAL_CHECK_EQ(static_cast<std::size_t>(transport.writeCount), writesBefore);
}


// A filter longer than 64 bytes (65 against 64), an invalid filter, an empty one and a missing handler return their error with nothing
// sent. A filter of exactly 64 bytes is accepted.
static void TestLongOrInvalidFilterSendsNothing() {
	fakeNowMs = 0U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.Queue(Connack());
	transport.Queue(SubackBytes(1U, { 0x00U }));
	SubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);
	std::size_t writesBefore = static_cast<std::size_t>(transport.writeCount);

	std::string longFilter(65U, 'a');
	std::string exactFilter(64U, 'a');
	VHAL_CHECK_EQ(client.Subscribe(longFilter, &CountHandler<0>), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(client.Subscribe("a#", &CountHandler<0>), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(client.Subscribe("", &CountHandler<0>), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(client.Subscribe("a/b", nullptr), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(static_cast<std::size_t>(transport.writeCount), writesBefore);

	VHAL_CHECK_EQ(client.Subscribe(exactFilter, &CountHandler<0>), ResultStatus::ok);
}


// A message that matches two overlapping filters goes to each handler once, and not to the catch-all (MQTT 3.1.1 section 3.3.5).
static void TestOverlappingFiltersEachHandlerOnce() {
	fakeNowMs = 0U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.Queue(Connack());
	transport.Queue(SubackBytes(1U, { 0x00U }));
	transport.Queue(SubackBytes(2U, { 0x00U }));
	transport.Queue(PublishBytes("a/b", { 5U }));
	SubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);
	ResetCounts();
	client.SetMessageHandler(&CountHandler<5>);

	VHAL_CHECK_EQ(client.Subscribe("a/+", &CountHandler<0>), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Subscribe("a/#", &CountHandler<1>), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(handlerCalls[0], 1);
	VHAL_CHECK_EQ(handlerCalls[1], 1);
	VHAL_CHECK_EQ(handlerCalls[5], 0);
}


// A message that matches no subscription goes to the catch-all. With no catch-all it is dropped, and Poll still returns ok.
static void TestNoMatchGoesToCatchAllOrIsDropped() {
	fakeNowMs = 0U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.Queue(Connack());
	transport.Queue(SubackBytes(1U, { 0x00U }));
	transport.Queue(PublishBytes("z", { 1U }));
	transport.Queue(PublishBytes("z", { 2U }));
	SubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);
	ResetCounts();
	client.SetMessageHandler(&CountHandler<5>);
	VHAL_CHECK_EQ(client.Subscribe("x/y", &CountHandler<0>), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(handlerCalls[0], 0);
	VHAL_CHECK_EQ(handlerCalls[5], 2);

	client.SetMessageHandler(nullptr);
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(handlerCalls[5], 2);
	VHAL_CHECK(client.IsConnected());
}


// Unsubscribe of a filter that is not subscribed returns notFound, and nothing is sent.
static void TestUnsubscribeUnknownFilterSendsNothing() {
	fakeNowMs = 0U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.Queue(Connack());
	SubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Unsubscribe("never/x"), ResultStatus::notFound);
	VHAL_CHECK(transport.written == DefaultConnect());
}


// A PUBLISH that arrives between UNSUBSCRIBE and UNSUBACK still reaches the handler, because the server may deliver until then (MQTT
// 3.1.1 section 3.10.4). After the UNSUBACK the filter is gone, and a later PUBLISH is not delivered to it.
static void TestPublishBetweenUnsubscribeAndUnsubackReachesHandler() {
	fakeNowMs = 0U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.Queue(Connack());
	transport.Queue(SubackBytes(1U, { 0x00U }));
	transport.Queue(PublishBytes("a/b", { 4U }));
	transport.Queue(UnsubackBytes(2U));
	SubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);
	ResetCounts();
	VHAL_CHECK_EQ(client.Subscribe("a/b", &CountHandler<0>), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Unsubscribe("a/b"), ResultStatus::ok);
	VHAL_CHECK_EQ(handlerCalls[0], 1);
	VHAL_CHECK(lastPayload == std::vector<uint8>({ 4U }));

	transport.Queue(PublishBytes("a/b", { 6U }));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(handlerCalls[0], 1);
	VHAL_CHECK(transport.chunks.empty());
}


// Disconnect clears the table, and so does a peer close. After each, a new Connect has no subscriptions.
static void TestTableIsClearedByDisconnectAndByPeerClose() {
	fakeNowMs = 0U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.Queue(Connack());
	transport.Queue(SubackBytes(1U, { 0x00U }));
	SubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Subscribe("a/b", &CountHandler<0>), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Disconnect(), ResultStatus::ok);
	transport.Queue(Connack());
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Unsubscribe("a/b"), ResultStatus::notFound);

	transport.Queue(SubackBytes(2U, { 0x00U }));
	VHAL_CHECK_EQ(client.Subscribe("a/b", &CountHandler<0>), ResultStatus::ok);
	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	VHAL_CHECK(!client.IsConnected());

	transport.Queue(Connack());
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Unsubscribe("a/b"), ResultStatus::notFound);
}


// A handler that calls Subscribe, Unsubscribe, Poll or Connect gets busy from each, nothing is sent, and the subscription that was
// being dispatched stays as it was.
static void TestBlockedCallsFromHandlerAreBusyAndChangeNothing() {
	fakeNowMs = 0U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.Queue(Connack());
	transport.Queue(SubackBytes(1U, { 0x00U }));
	transport.Queue(PublishBytes("a/b", { 1U }));
	SubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);
	ResetCounts();
	VHAL_CHECK_EQ(client.Subscribe("a/b", &CallEveryBlockedCallFromHandler), ResultStatus::ok);
	reentrantClient = &client;
	std::size_t writesBefore = static_cast<std::size_t>(transport.writeCount);

	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(handlerCalls[0], 1);
	VHAL_CHECK_EQ(reentrantSubscribe, ResultStatus::busy);
	VHAL_CHECK_EQ(reentrantUnsubscribe, ResultStatus::busy);
	VHAL_CHECK_EQ(reentrantPoll, ResultStatus::busy);
	VHAL_CHECK_EQ(reentrantConnect, ResultStatus::busy);
	VHAL_CHECK_EQ(static_cast<std::size_t>(transport.writeCount), writesBefore);
	VHAL_CHECK(client.IsConnected());

	VHAL_CHECK_EQ(client.Unsubscribe("other/x"), ResultStatus::notFound);
	transport.Queue(UnsubackBytes(2U));
	VHAL_CHECK_EQ(client.Unsubscribe("a/b"), ResultStatus::ok);
}


// Publish from a handler sends its reply, and Disconnect from a handler closes the connection. The loop then stops: the second PUBLISH
// stays in the transport unread, and it is not dispatched.
static void TestPublishFromHandlerIsSentAndDisconnectFromHandlerStopsTheLoop() {
	fakeNowMs = 0U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.Queue(Connack());
	transport.Queue(SubackBytes(1U, { 0x00U }));
	transport.Queue(PublishBytes("a/b", { 1U }));
	SubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);
	ResetCounts();
	VHAL_CHECK_EQ(client.Subscribe("a/b", &PublishFromHandler), ResultStatus::ok);
	reentrantClient = &client;

	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(reentrantPublish, ResultStatus::ok);
	std::vector<uint8> expected = Concat(Concat(DefaultConnect(), SubscribeBytes(1U, "a/b")), PublishBytes("reply", { 1U, 2U }));
	VHAL_CHECK(transport.written == expected);
	VHAL_CHECK(client.IsConnected());
}


static void TestDisconnectFromHandlerStopsTheLoop() {
	fakeNowMs = 0U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.Queue(Connack());
	transport.Queue(SubackBytes(1U, { 0x00U }));
	transport.Queue(PublishBytes("a/b", { 1U }));
	transport.Queue(PublishBytes("a/b", { 2U }));
	SubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);
	ResetCounts();
	VHAL_CHECK_EQ(client.Subscribe("a/b", &DisconnectFromHandler), ResultStatus::ok);
	reentrantClient = &client;

	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	VHAL_CHECK_EQ(reentrantDisconnect, ResultStatus::ok);
	VHAL_CHECK_EQ(handlerCalls[0], 1);
	VHAL_CHECK_EQ(transport.chunks.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(transport.written == Concat(Concat(DefaultConnect(), SubscribeBytes(1U, "a/b")), DisconnectBytes()));
	VHAL_CHECK_EQ(client.Unsubscribe("a/b"), ResultStatus::noConnection);
}


// A SUBSCRIBE waits through three keep-alive periods of 1 s: each PINGREQ is answered, and the SUBACK comes after the third. The wait
// ends at 4000 ms, when the SUBACK arrives, and no time-out closes the connection.
static void TestKeepAliveIsServedDuringLongSubscribeWait() {
	fakeNowMs = 1000U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.subackAfterPings = 3;
	transport.Queue(Connack());
	SubClient client(transport);
	SubClient::ConnectOptions options = SubOptions();
	options.keepAliveSeconds = 1U;
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, options), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Subscribe("news/#", &CountHandler<0>), ResultStatus::ok);
	VHAL_CHECK_EQ(transport.pingRequests, 3);
	VHAL_CHECK_EQ(fakeNowMs, 4000U);
	VHAL_CHECK(client.IsConnected());
}


// A SUBACK or UNSUBACK that nothing awaits is a protocol error, with or without a subscription table.
static void TestUnsolicitedAcknowledgementsAreProtocolErrors() {
	fakeNowMs = 0U;
	AnsweringTransport transport;
	AttachClock(transport);
	transport.Queue(Connack());
	transport.Queue(SubackBytes(1U, { 0x00U }));
	SubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, SubOptions()), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::protocolError);
	VHAL_CHECK(!client.IsConnected());

	FakeTransport plainTransport;
	AttachClock(plainTransport);
	plainTransport.Queue(Connack());
	plainTransport.Queue(UnsubackBytes(1U));
	PlainClient plainClient(plainTransport);
	PlainClient::ConnectOptions plainOptions;
	plainOptions.clientIdentifier = "abc";
	VHAL_CHECK_EQ(plainClient.Connect("broker", 1883U, plainOptions), ResultStatus::ok);
	VHAL_CHECK_EQ(plainClient.Poll(0U), ResultStatus::protocolError);
	VHAL_CHECK(!plainClient.IsConnected());
}


// Subscribe and Unsubscribe when not connected return noConnection, and send nothing.
static void TestSubscribeWhenNotConnectedIsNoConnection() {
	fakeNowMs = 0U;
	AnsweringTransport transport;
	AttachClock(transport);
	SubClient client(transport);

	VHAL_CHECK_EQ(client.Subscribe("a/b", &CountHandler<0>), ResultStatus::noConnection);
	VHAL_CHECK_EQ(client.Unsubscribe("a/b"), ResultStatus::noConnection);
	VHAL_CHECK_EQ(transport.writeCount, 0);
}


int main() {
	TestSubscribeAndUnsubscribeSendTheSpecBytes();
	TestSubackFailureIsNackAndFreesTheSlot();
	TestGrantedQualityAboveRequestedIsProtocolError();
	TestWrongSubackIdentifierOrCountIsProtocolError();
	TestSubscribeTimeoutClosesAndClearsTheTable();
	TestPublishBeforeSubackReachesTheNewHandler();
	TestSameFilterTwiceReplacesTheHandlerAndSendsAgain();
	TestFullTableIsFilledAndSendsNothing();
	TestLongOrInvalidFilterSendsNothing();
	TestOverlappingFiltersEachHandlerOnce();
	TestNoMatchGoesToCatchAllOrIsDropped();
	TestUnsubscribeUnknownFilterSendsNothing();
	TestPublishBetweenUnsubscribeAndUnsubackReachesHandler();
	TestTableIsClearedByDisconnectAndByPeerClose();
	TestBlockedCallsFromHandlerAreBusyAndChangeNothing();
	TestPublishFromHandlerIsSentAndDisconnectFromHandlerStopsTheLoop();
	TestDisconnectFromHandlerStopsTheLoop();
	TestKeepAliveIsServedDuringLongSubscribeWait();
	TestUnsolicitedAcknowledgementsAreProtocolErrors();
	TestSubscribeWhenNotConnectedIsNoConnection();
	return VhalCheck::Finish("TestClientSubscribe");
}
