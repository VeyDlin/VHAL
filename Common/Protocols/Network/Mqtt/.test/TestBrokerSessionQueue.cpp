// The messages of a kept session in the broker over FakeListener and a fake clock (MQTT 3.1.1 sections 3.1.2.4, 3.3.1.1, 4.3.2, 4.3.3, 4.4 and 4.6): an
// offline Clean Session 0 subscriber gets its queued messages in order on resume with fresh identifiers, an in-flight message is resent with DUP 1 and its
// identifier (QoS 1 and QoS 2 before and after PUBREC), a window of 2 queues the rest and each PUBACK sends the next one, a Clean Session 1 subscriber keeps the
// skip-and-count rule, the drops (QoS 0 and grant 0 are not stored, a full store drops an offline message, and a full store does not send to an online
// one), a Clean Session 1 reconnect discards the queue, a will to an offline session is queued, and a stored session with more in-flight messages than
// the window gives CONNACK 0x03 and is kept.
#include "FakeListener.h"
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/MemoryBrokerSessionStore.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>


static uint32 queueNowMs = 0U;


static uint32 QueueNowMs() {
	return queueNowMs;
}


using QueueListener = FakeListener<8U>;


// A broker with a window of four messages per client, and a store of four sessions with the defaults of eight messages and 512 bytes each.
using QueueBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<QueueListener>()
		.Clock<&QueueNowMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.SessionStore<Mqtt::MemoryBrokerSessionStore<4U, 4U, 32U, 4U>>();
}>;


// The same broker with a window of two messages, so that a third message waits in the store.
using WindowBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<QueueListener>()
		.Clock<&QueueNowMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 2U)
		.SessionStore<Mqtt::MemoryBrokerSessionStore<4U, 4U, 32U, 4U>>();
}>;


// The same broker with a store that keeps one message for each session, so that a second message does not fit.
using SmallStoreBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<QueueListener>()
		.Clock<&QueueNowMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.SessionStore<Mqtt::MemoryBrokerSessionStore<4U, 4U, 32U, 4U, 23U, 1U, 512U>>();
}>;


// The same broker with the will module on, so that a will is queued for an offline session.
using WillBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<QueueListener>()
		.Clock<&QueueNowMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.Will()
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.SessionStore<Mqtt::MemoryBrokerSessionStore<4U, 4U, 32U, 4U>>();
}>;


// Every transport of the listener reads the fake clock.
static void AttachClock(QueueListener& listener) {
	listener.clockMs = &queueNowMs;
	for (FakeTransport& transport : listener.connections) {
		transport.clockMs = &queueNowMs;
	}
}


static std::vector<uint8> Bytes(std::initializer_list<uint8> values) {
	return std::vector<uint8>(values);
}


static std::vector<uint8> Concat(const std::vector<uint8>& first, const std::vector<uint8>& second) {
	std::vector<uint8> joined = first;
	joined.insert(joined.end(), second.begin(), second.end());
	return joined;
}


static bool SameBytes(std::span<const uint8> actual, std::span<const uint8> expected) {
	return std::equal(actual.begin(), actual.end(), expected.begin(), expected.end());
}


// A CONNECT with the connect flags given (Clean Session at bit 1) and a Keep Alive of 60 seconds (MQTT 3.1.1 section 3.1.2.4).
static std::vector<uint8> Connect(std::string_view identifier, uint8 connectFlags) {
	std::vector<uint8> body = Bytes({ 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, connectFlags, 0x00U, 0x3CU, 0x00U, static_cast<uint8>(identifier.size()) });
	body.insert(body.end(), identifier.begin(), identifier.end());
	return Concat(Bytes({ 0x10U, static_cast<uint8>(body.size()) }), body);
}


static std::vector<uint8> ConnectCleanZero(std::string_view identifier) {
	return Connect(identifier, 0x00U);
}


static std::vector<uint8> ConnectCleanOne(std::string_view identifier) {
	return Connect(identifier, 0x02U);
}


// A CONNECT with the connect flags given, which carry the will flag and the will QoS (MQTT 3.1.1 sections 3.1.2.5 to 3.1.2.7), and a will topic and message.
static std::vector<uint8> ConnectWithWill(std::string_view identifier, std::string_view willTopic, std::string_view willMessage, uint8 connectFlags) {
	std::vector<uint8> body = Bytes({ 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, connectFlags, 0x00U, 0x3CU });
	body.push_back(static_cast<uint8>(identifier.size() >> 8U));
	body.push_back(static_cast<uint8>(identifier.size() & 0xFFU));
	body.insert(body.end(), identifier.begin(), identifier.end());
	body.push_back(static_cast<uint8>(willTopic.size() >> 8U));
	body.push_back(static_cast<uint8>(willTopic.size() & 0xFFU));
	body.insert(body.end(), willTopic.begin(), willTopic.end());
	body.push_back(static_cast<uint8>(willMessage.size() >> 8U));
	body.push_back(static_cast<uint8>(willMessage.size() & 0xFFU));
	body.insert(body.end(), willMessage.begin(), willMessage.end());
	return Concat(Bytes({ 0x10U, static_cast<uint8>(body.size()) }), body);
}


static std::vector<uint8> Connack(bool sessionPresent, uint8 code) {
	return Bytes({ 0x20U, 0x02U, static_cast<uint8>(sessionPresent ? 0x01U : 0x00U), code });
}


// A SUBSCRIBE of the filters, each with its Requested QoS (MQTT 3.1.1 section 3.8).
static std::vector<uint8> Subscribe(uint16 identifier, std::initializer_list<std::pair<std::string_view, uint8>> requests) {
	std::vector<uint8> body = Bytes({ static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
	for (const std::pair<std::string_view, uint8>& request : requests) {
		body.push_back(static_cast<uint8>(request.first.size() >> 8U));
		body.push_back(static_cast<uint8>(request.first.size() & 0xFFU));
		body.insert(body.end(), request.first.begin(), request.first.end());
		body.push_back(request.second);
	}

	return Concat(Bytes({ 0x82U, static_cast<uint8>(body.size()) }), body);
}


// A SUBACK with the packet identifier and the return codes (MQTT 3.1.1 section 3.9).
static std::vector<uint8> Suback(uint16 identifier, std::initializer_list<uint8> codes) {
	std::vector<uint8> body = Bytes({ static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
	body.insert(body.end(), codes.begin(), codes.end());
	return Concat(Bytes({ 0x90U, static_cast<uint8>(body.size()) }), body);
}


// A PUBLISH with the flags given (DUP in bit 3, QoS in bits 2 and 1, RETAIN in bit 0), the topic, the packet identifier when the QoS is above 0, and the
// payload (MQTT 3.1.1 section 3.3).
static std::vector<uint8> PublishBytes(uint8 flags, std::string_view topic, uint16 identifier, std::string_view payload) {
	std::vector<uint8> body = Bytes({ static_cast<uint8>(topic.size() >> 8U), static_cast<uint8>(topic.size() & 0xFFU) });
	body.insert(body.end(), topic.begin(), topic.end());
	if ((flags & 0x06U) != 0U) {
		body.push_back(static_cast<uint8>(identifier >> 8U));
		body.push_back(static_cast<uint8>(identifier & 0xFFU));
	}

	body.insert(body.end(), payload.begin(), payload.end());
	return Concat(Bytes({ static_cast<uint8>(0x30U | flags), static_cast<uint8>(body.size()) }), body);
}


// A PUBACK, a PUBREC, a PUBREL and a PUBCOMP with the packet identifier (MQTT 3.1.1 sections 3.4 to 3.7).
static std::vector<uint8> Puback(uint16 identifier) {
	return Bytes({ 0x40U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
}


static std::vector<uint8> Pubrec(uint16 identifier) {
	return Bytes({ 0x50U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
}


static std::vector<uint8> Pubrel(uint16 identifier) {
	return Bytes({ 0x62U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
}


// A DISCONNECT (MQTT 3.1.1 section 3.14). It closes the connection without a will.
static std::vector<uint8> Disconnect() {
	return Bytes({ 0xE0U, 0x00U });
}


// Queues the CONNECT of a client. Its connection is the next one that the listener hands out, and its index is returned.
static std::size_t ConnectClient(QueueListener& listener, const std::vector<uint8>& connect) {
	std::size_t index = listener.offeredCount;
	listener.Offer();
	listener.connections[index].Queue(connect);
	return index;
}


static void Queue(QueueListener& listener, std::size_t index, const std::vector<uint8>& bytes) {
	listener.connections[index].Queue(bytes);
}


// Serves the broker until the queued bytes are handled.
template <typename BrokerType>
static void Serve(BrokerType& broker) {
	VHAL_CHECK_EQ(broker.Poll(50U), ResultStatus::ok);
}


// A CONNECT with Clean Session 0 for a client that subscribes to the filters, then disconnects.
template <typename BrokerType>
static void ConnectSubscribeAndDisconnect(QueueListener& listener, BrokerType& broker, std::string_view identifier,
	std::initializer_list<std::pair<std::string_view, uint8>> requests) {
	std::size_t client = ConnectClient(listener, ConnectCleanZero(identifier));
	Serve(broker);
	Queue(listener, client, Subscribe(1U, requests));
	Serve(broker);
	Queue(listener, client, Disconnect());
	Serve(broker);
}


// The number of messages the store holds for a session, or 0 when the session is not stored.
template <typename BrokerType>
static std::size_t MessageCount(BrokerType& broker, std::string_view identifier) {
	std::optional<std::size_t> session = broker.GetSessionStore().Find(identifier);
	if (!session.has_value()) {
		return 0U;
	}

	return broker.GetSessionStore().GetMessageCount(*session);
}


// The window of a resumed client is the one of the messages in flight. An offline Clean Session 0 subscriber gets its queued messages in their order on
// the resume (MQTT 4.6), each with a fresh identifier and DUP 0. The window of four takes all three, so they are sent at once. The messages are queued
// while the subscriber is away, and the store keeps them, so the count is three before the resume.
static void TestOfflineQueueDeliversInOrderOnResume() {
	queueNowMs = 0U;
	QueueListener listener;
	AttachClock(listener);
	QueueBroker broker(listener);

	ConnectSubscribeAndDisconnect(listener, broker, "sub", { { "t", 1U } });
	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x02U, "t", 1U, "a"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x02U, "t", 2U, "b"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x02U, "t", 3U, "c"));
	Serve(broker);
	VHAL_CHECK_EQ(MessageCount(broker, "sub"), 3U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesQueuedOffline, 3U);

	std::size_t client = ConnectClient(listener, ConnectCleanZero("sub"));
	Serve(broker);
	const std::vector<uint8> expected = Concat(Connack(true, 0x00U), Concat(PublishBytes(0x02U, "t", 1U, "a"),
		Concat(PublishBytes(0x02U, "t", 2U, "b"), PublishBytes(0x02U, "t", 3U, "c"))));
	VHAL_CHECK(SameBytes(listener.connections[client].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDelivered, 3U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesResent, 0U);
	VHAL_CHECK_EQ(MessageCount(broker, "sub"), 3U);
}


// A QoS 1 message sent to an online Clean Session 0 subscriber with no PUBACK is sent again after a reconnect with DUP 1 and its identifier (MQTT-4.4.0-1,
// MQTT-3.3.1-1). The store keeps the message as awaitingAcknowledge until the PUBACK, which the client did not send.
static void TestInFlightQualityOneIsResentWithDupAfterReconnect() {
	queueNowMs = 0U;
	QueueListener listener;
	AttachClock(listener);
	QueueBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, ConnectCleanZero("q"));
	Serve(broker);
	Queue(listener, subscriber, Subscribe(1U, { { "q", 1U } }));
	Serve(broker);
	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
	Serve(broker);

	Queue(listener, publisher, PublishBytes(0x02U, "q", 5U, "pl"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(Connack(false, 0x00U), Concat(Suback(1U, { 0x01U }),
		PublishBytes(0x02U, "q", 1U, "pl")))));

	Queue(listener, subscriber, Disconnect());
	Serve(broker);
	std::size_t again = ConnectClient(listener, ConnectCleanZero("q"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[again].written, Concat(Connack(true, 0x00U), PublishBytes(0x0AU, "q", 1U, "pl"))));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesResent, 1U);
	VHAL_CHECK_EQ(MessageCount(broker, "q"), 1U);
}


// A QoS 2 message whose PUBREC did not come is sent again after a reconnect with DUP 1 and its identifier (MQTT-4.4.0-1, MQTT-3.3.1-1).
static void TestInFlightQualityTwoBeforePubrecIsResentWithDup() {
	queueNowMs = 0U;
	QueueListener listener;
	AttachClock(listener);
	QueueBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, ConnectCleanZero("q2"));
	Serve(broker);
	Queue(listener, subscriber, Subscribe(1U, { { "q", 2U } }));
	Serve(broker);
	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
	Serve(broker);

	Queue(listener, publisher, PublishBytes(0x04U, "q", 9U, "pl"));
	Serve(broker);
	Queue(listener, subscriber, Disconnect());
	Serve(broker);

	std::size_t again = ConnectClient(listener, ConnectCleanZero("q2"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[again].written, Concat(Connack(true, 0x00U), PublishBytes(0x0CU, "q", 1U, "pl"))));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesResent, 1U);
}


// A QoS 2 message whose PUBREC came, and whose PUBCOMP did not, is resent after a reconnect as a PUBREL with the same identifier (MQTT-4.4.0-1, section
// 4.3.3). The PUBLISH is not sent again, since the subscriber has its PUBREC.
static void TestInFlightQualityTwoAfterPubrecIsResentAsPubrel() {
	queueNowMs = 0U;
	QueueListener listener;
	AttachClock(listener);
	QueueBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, ConnectCleanZero("q3"));
	Serve(broker);
	Queue(listener, subscriber, Subscribe(1U, { { "q", 2U } }));
	Serve(broker);
	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
	Serve(broker);

	Queue(listener, publisher, PublishBytes(0x04U, "q", 9U, "pl"));
	Serve(broker);
	Queue(listener, subscriber, Pubrec(1U));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(Connack(false, 0x00U), Concat(Suback(1U, { 0x02U }),
		Concat(PublishBytes(0x04U, "q", 1U, "pl"), Pubrel(1U))))));

	Queue(listener, subscriber, Disconnect());
	Serve(broker);
	std::size_t again = ConnectClient(listener, ConnectCleanZero("q3"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[again].written, Concat(Connack(true, 0x00U), Pubrel(1U))));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesResent, 0U);
	VHAL_CHECK_EQ(MessageCount(broker, "q3"), 1U);
}


// With a window of two and five QoS 1 messages to an online Clean Session 0 subscriber, two are sent and three wait in the store. Each PUBACK sends the next
// one in order, and the identifiers go on from the window (MQTT 2.3.1). Nothing is dropped, so messagesWindowFull stays at 0.
static void TestWindowQueuesTheRestAndEachPubackSendsTheNext() {
	queueNowMs = 0U;
	QueueListener listener;
	AttachClock(listener);
	WindowBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, ConnectCleanZero("w"));
	Serve(broker);
	Queue(listener, subscriber, Subscribe(1U, { { "w", 1U } }));
	Serve(broker);
	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
	Serve(broker);

	Queue(listener, publisher, PublishBytes(0x02U, "w", 1U, "1"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x02U, "w", 2U, "2"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x02U, "w", 3U, "3"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x02U, "w", 4U, "4"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x02U, "w", 5U, "5"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(Connack(false, 0x00U), Concat(Suback(1U, { 0x01U }),
		Concat(PublishBytes(0x02U, "w", 1U, "1"), PublishBytes(0x02U, "w", 2U, "2"))))));
	VHAL_CHECK_EQ(MessageCount(broker, "w"), 5U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesWindowFull, 0U);

	Queue(listener, subscriber, Puback(1U));
	Serve(broker);
	Queue(listener, subscriber, Puback(2U));
	Serve(broker);
	Queue(listener, subscriber, Puback(3U));
	Serve(broker);
	const std::vector<uint8> expected = Concat(Connack(false, 0x00U), Concat(Suback(1U, { 0x01U }), Concat(PublishBytes(0x02U, "w", 1U, "1"),
		Concat(PublishBytes(0x02U, "w", 2U, "2"), Concat(PublishBytes(0x02U, "w", 3U, "3"), Concat(PublishBytes(0x02U, "w", 4U, "4"),
		PublishBytes(0x02U, "w", 5U, "5")))))));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK_EQ(MessageCount(broker, "w"), 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().acknowledgementsReceived, 3U);
}


// The same case with a Clean Session 1 subscriber keeps the rule of the window: two are sent, and the three others are skipped and counted (Broker.h,
// Quality of service). No store holds them, and a PUBACK sends nothing more.
static void TestCleanSessionOneKeepsTheSkipAndCount() {
	queueNowMs = 0U;
	QueueListener listener;
	AttachClock(listener);
	WindowBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, ConnectCleanOne("w1"));
	Serve(broker);
	Queue(listener, subscriber, Subscribe(1U, { { "w", 1U } }));
	Serve(broker);
	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
	Serve(broker);

	for (uint16 number = 1U; number <= 5U; number++) {
		Queue(listener, publisher, PublishBytes(0x02U, "w", number, "x"));
		Serve(broker);
	}

	Queue(listener, subscriber, Puback(1U));
	Serve(broker);
	const std::vector<uint8> expected = Concat(Connack(false, 0x00U), Concat(Suback(1U, { 0x01U }), Concat(PublishBytes(0x02U, "w", 1U, "x"),
		PublishBytes(0x02U, "w", 2U, "x"))));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesWindowFull, 3U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesQueuedOffline, 0U);
}


// A QoS 0 message is never stored: not for an offline session with a grant of 1, and not for a connected one (BrokerSessionStore.h, rule 10).
static void TestQualityZeroIsNeverStored() {
	queueNowMs = 0U;
	QueueListener listener;
	AttachClock(listener);
	QueueBroker broker(listener);

	ConnectSubscribeAndDisconnect(listener, broker, "z", { { "z", 1U } });
	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x00U, "z", 0U, "v"));
	Serve(broker);
	VHAL_CHECK_EQ(MessageCount(broker, "z"), 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesQueuedOffline, 0U);
}


// A message to an offline session whose stored grant is 0 is not stored: the lower of the message's QoS and the grant is QoS 0, and that is not kept.
static void TestOfflineGrantZeroIsNotStored() {
	queueNowMs = 0U;
	QueueListener listener;
	AttachClock(listener);
	QueueBroker broker(listener);

	ConnectSubscribeAndDisconnect(listener, broker, "g", { { "g", 0U } });
	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x02U, "g", 1U, "v"));
	Serve(broker);
	VHAL_CHECK_EQ(MessageCount(broker, "g"), 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesQueuedOffline, 0U);
}


// A store with one message per session: the first message to an offline session is queued, and the second does not fit. It is dropped for that session, and
// counted in messagesDroppedStoreFull. The first one is what the client gets on the resume.
static void TestFullStoreDropsTheOfflineMessage() {
	queueNowMs = 0U;
	QueueListener listener;
	AttachClock(listener);
	SmallStoreBroker broker(listener);

	ConnectSubscribeAndDisconnect(listener, broker, "f", { { "f", 1U } });
	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x02U, "f", 1U, "1"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x02U, "f", 2U, "2"));
	Serve(broker);
	VHAL_CHECK_EQ(MessageCount(broker, "f"), 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesQueuedOffline, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDroppedStoreFull, 1U);

	std::size_t client = ConnectClient(listener, ConnectCleanZero("f"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[client].written, Concat(Connack(true, 0x00U), PublishBytes(0x02U, "f", 1U, "1"))));
}


// A store that is full for an online session does not send the message to it: the message is not sent, and it is counted in messagesDroppedStoreFull.
// The first message, which the store holds in flight, is sent as usual (BrokerSessionStore.h, rule 11 and Sessions).
static void TestFullStoreForAnOnlineSessionDoesNotSendTheMessage() {
	queueNowMs = 0U;
	QueueListener listener;
	AttachClock(listener);
	SmallStoreBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, ConnectCleanZero("o"));
	Serve(broker);
	Queue(listener, subscriber, Subscribe(1U, { { "o", 1U } }));
	Serve(broker);
	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
	Serve(broker);

	Queue(listener, publisher, PublishBytes(0x02U, "o", 1U, "1"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x02U, "o", 2U, "2"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(Connack(false, 0x00U), Concat(Suback(1U, { 0x01U }),
		PublishBytes(0x02U, "o", 1U, "1")))));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDroppedStoreFull, 1U);
	VHAL_CHECK_EQ(MessageCount(broker, "o"), 1U);
}


// A Clean Session 1 CONNECT for the identifier of a kept session discards its queue (MQTT-3.1.2-6): the store holds nothing for it afterwards, and the
// CONNACK has Session Present 0.
static void TestCleanSessionOneReconnectDiscardsTheQueue() {
	queueNowMs = 0U;
	QueueListener listener;
	AttachClock(listener);
	QueueBroker broker(listener);

	ConnectSubscribeAndDisconnect(listener, broker, "d", { { "d", 1U } });
	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x02U, "d", 1U, "1"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x02U, "d", 2U, "2"));
	Serve(broker);
	VHAL_CHECK_EQ(MessageCount(broker, "d"), 2U);

	std::size_t client = ConnectClient(listener, ConnectCleanOne("d"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[client].written, Connack(false, 0x00U)));
	VHAL_CHECK(!broker.GetSessionStore().Find("d").has_value());
	VHAL_CHECK_EQ(MessageCount(broker, "d"), 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsDiscarded, 1U);
}


// A will at QoS 1 whose client closes is published to an offline Clean Session 0 subscriber, and it is queued for it (MQTT 3.1.2.5 and 4.4). The subscriber
// gets it on its resume with its identifier and DUP 0. The will's client is Clean Session 1, so it keeps no session of its own.
static void TestWillAtQualityOneIsQueuedForAnOfflineSession() {
	queueNowMs = 0U;
	QueueListener listener;
	AttachClock(listener);
	WillBroker broker(listener);

	ConnectSubscribeAndDisconnect(listener, broker, "wsub", { { "wt", 1U } });
	std::size_t willClient = ConnectClient(listener, ConnectWithWill("wc", "wt", "bye", 0x0EU));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[willClient].written, Connack(false, 0x00U)));

	listener.connections[willClient].CloseFromPeer();
	Serve(broker);
	VHAL_CHECK_EQ(broker.GetStatistics().willsPublished, 1U);
	VHAL_CHECK_EQ(MessageCount(broker, "wsub"), 1U);

	std::size_t client = ConnectClient(listener, ConnectCleanZero("wsub"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[client].written, Concat(Connack(true, 0x00U), PublishBytes(0x02U, "wt", 1U, "bye"))));
}


// A stored session with more messages in flight than the window has room for is refused with CONNACK 0x03 and closed, and the store keeps it as it was
// (Sessions, and BrokerSessionStore.h, rule 16). The store is filled through its own API before the CONNECT, with three messages in flight, and the
// window of this broker is two. This is the one way the build can change between boots: a store written with a larger window is read by a smaller one.
static void TestMoreInFlightThanTheWindowRefusesTheResume() {
	queueNowMs = 0U;
	QueueListener listener;
	AttachClock(listener);
	WindowBroker broker(listener);

	Result<std::size_t> created = broker.GetSessionStore().Create("x");
	VHAL_CHECK(created.IsOk());
	std::size_t session = created.Value();
	const std::array<uint8, 1U> payload{ { 0x70U } };
	for (uint16 number = 1U; number <= 3U; number++) {
		Mqtt::BrokerMessage message;
		message.quality = Mqtt::QualityOfService::AtLeastOnce;
		message.topic = "x/t";
		message.payload = std::span<const uint8>(payload);
		VHAL_CHECK_EQ(broker.GetSessionStore().AddMessage(session, message), ResultStatus::ok);
		VHAL_CHECK_EQ(broker.GetSessionStore().MarkMessageSent(session, number - 1U, number, Mqtt::BrokerMessageState::awaitingAcknowledge), ResultStatus::ok);
	}

	std::size_t client = ConnectClient(listener, ConnectCleanZero("x"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[client].written, Connack(false, 0x03U)));
	VHAL_CHECK(!listener.connections[client].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsRefused, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().refused, 1U);
	VHAL_CHECK(broker.GetSessionStore().Find("x") == session);
	VHAL_CHECK_EQ(broker.GetSessionStore().GetMessageCount(session), 3U);
	VHAL_CHECK_EQ(broker.GetSessionStore().GetInFlightMessageCount(session), 3U);
}


int main() {
	TestOfflineQueueDeliversInOrderOnResume();
	TestInFlightQualityOneIsResentWithDupAfterReconnect();
	TestInFlightQualityTwoBeforePubrecIsResentWithDup();
	TestInFlightQualityTwoAfterPubrecIsResentAsPubrel();
	TestWindowQueuesTheRestAndEachPubackSendsTheNext();
	TestCleanSessionOneKeepsTheSkipAndCount();
	TestQualityZeroIsNeverStored();
	TestOfflineGrantZeroIsNotStored();
	TestFullStoreDropsTheOfflineMessage();
	TestFullStoreForAnOnlineSessionDoesNotSendTheMessage();
	TestCleanSessionOneReconnectDiscardsTheQueue();
	TestWillAtQualityOneIsQueuedForAnOfflineSession();
	TestMoreInFlightThanTheWindowRefusesTheResume();
	return VhalCheck::Finish("TestBrokerSessionQueue");
}
