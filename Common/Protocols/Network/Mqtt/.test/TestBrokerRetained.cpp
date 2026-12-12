// The retained messages of the MQTT broker over FakeListener and a fake clock (MQTT 3.1.1 section 3.3.1.3 and section 3.8.4): a retained PUBLISH is
// stored and sent to a later subscriber with RETAIN 1, an established subscriber gets RETAIN 0, an empty payload deletes and is still routed, a
// wildcard gets every match in store order, $SYS is stored but not sent to #, a refused filter gets nothing, a replaced subscription gets the
// messages again, a full store still routes and counts the miss, a message larger than MaxPacketSize is skipped, the application's Publish with
// retain, the statistics, and a broker without a store keeps nothing. The size of a broker without a store is checked at the end.
#include "FakeListener.h"
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/MemoryRetainedStore.h>
#include <Protocols/Network/Mqtt/RetainedStore.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>


static uint32 retainedNowMs = 0U;


static uint32 RetainedNowMs() {
	return retainedNowMs;
}


// A store that the broker holds by value, and that keeps its messages in a static store which the test fills and clears. It shows that a user's
// store can hold a reference to storage that the user owns, and still satisfy the concept.
class SharedRetainedStore {
public:
	ResultStatus Store(std::string_view topic, std::span<const uint8> payload, Mqtt::QualityOfService quality) {
		return Shared().Store(topic, payload, quality);
	}


	std::size_t GetCount() const {
		return Shared().GetCount();
	}


	Mqtt::RetainedMessage Get(std::size_t index) const {
		return Shared().Get(index);
	}


	void Clear() {
		Shared().Clear();
	}


	static Mqtt::MemoryRetainedStore<4U, 32U, 64U>& Shared() {
		static Mqtt::MemoryRetainedStore<4U, 32U, 64U> store;
		return store;
	}
};


static_assert(Mqtt::RetainedStore<SharedRetainedStore>, "SharedRetainedStore must satisfy RetainedStore");


using RetainedListener = FakeListener<4U>;


// The broker of most tests: eight messages of 32 bytes of topic and 64 of payload, and eight subscriptions.
using RetainedBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<RetainedListener>()
		.Clock<&RetainedNowMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.Retained<Mqtt::MemoryRetainedStore<8U, 32U, 64U>>();
}>;


// A store of two messages, for a full store.
using FullRetainedBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<RetainedListener>()
		.Clock<&RetainedNowMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.Retained<Mqtt::MemoryRetainedStore<2U, 32U, 64U>>();
}>;


// One subscription in all, so that a second client's filter is refused by a full pool.
using OneSubscriptionRetainedBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<RetainedListener>()
		.Clock<&RetainedNowMs>()
		.MaxClients(4U)
		.Subscriptions(1U, 32U)
		.IdleWait(1U)
		.Retained<Mqtt::MemoryRetainedStore<8U, 32U, 64U>>();
}>;


// A packet of 40 bytes at most, with the store that the test fills.
using SmallPacketRetainedBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<RetainedListener>()
		.Clock<&RetainedNowMs>()
		.MaxClients(4U)
		.MaxPacketSize(40U)
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.Retained<SharedRetainedStore>();
}>;


// A broker with the module off, which is the default. Its size is the tripwire below.
using PlainBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<RetainedListener>().Clock<&RetainedNowMs>();
}>;


static_assert(std::is_empty_v<Mqtt::NoRetainedStore>, "The module-off store must be an empty class");


// The size of a broker without a store, measured at ee29e9f (the broker before retained messages) on a 64-bit host with GCC 15.2: 3232 bytes
// with the default settings over FakeListener<4>. The module-off broker must keep it, since a module that is off costs nothing. The number is a
// tripwire, and a change of the broker core updates it in the same commit.
static_assert(sizeof(void*) != 8U || sizeof(PlainBroker) == 3232U, "MQTT: a broker without a retained store must keep its size of 3232 bytes");
static_assert(sizeof(void*) != 8U || sizeof(RetainedBroker) > sizeof(PlainBroker), "MQTT: a broker with a retained store must hold it");


static void AttachClock(RetainedListener& listener) {
	listener.clockMs = &retainedNowMs;
	for (FakeTransport& transport : listener.connections) {
		transport.clockMs = &retainedNowMs;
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


static std::span<const uint8> AsBytes(std::string_view text) {
	return std::span<const uint8>(reinterpret_cast<const uint8*>(text.data()), text.size());
}


// A CONNECT with Clean Session 1 and a Keep Alive of 60 seconds, for the identifier given.
static std::vector<uint8> Connect(std::string_view identifier) {
	std::vector<uint8> body = Bytes({ 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, 0x02U, 0x00U, 0x3CU, 0x00U, static_cast<uint8>(identifier.size()) });
	body.insert(body.end(), identifier.begin(), identifier.end());
	return Concat(Bytes({ 0x10U, static_cast<uint8>(body.size()) }), body);
}


// CONNACK 0x00 with Session Present 0.
static std::vector<uint8> ConnackAccepted() {
	return Bytes({ 0x20U, 0x02U, 0x00U, 0x00U });
}


// A SUBSCRIBE of the filters, each with Requested QoS 0 (MQTT 3.1.1 section 3.8).
static std::vector<uint8> Subscribe(uint16 identifier, std::initializer_list<std::string_view> filters) {
	std::vector<uint8> body = Bytes({ static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
	for (std::string_view filter : filters) {
		body.push_back(static_cast<uint8>(filter.size() >> 8U));
		body.push_back(static_cast<uint8>(filter.size() & 0xFFU));
		body.insert(body.end(), filter.begin(), filter.end());
		body.push_back(0x00U);
	}

	return Concat(Bytes({ 0x82U, static_cast<uint8>(body.size()) }), body);
}


// A SUBACK with the packet identifier and the return codes (MQTT 3.1.1 section 3.9).
static std::vector<uint8> Suback(uint16 identifier, std::initializer_list<uint8> codes) {
	std::vector<uint8> body = Bytes({ static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
	body.insert(body.end(), codes.begin(), codes.end());
	return Concat(Bytes({ 0x90U, static_cast<uint8>(body.size()) }), body);
}


// A PUBLISH with the flags given (QoS and RETAIN), the topic, the packet identifier when the QoS is above 0, and the payload (section 3.3).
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


// Queues the CONNECT of a client. Its connection is the next one that the listener hands out.
static std::size_t ConnectClient(RetainedListener& listener, std::string_view identifier) {
	std::size_t index = listener.offeredCount;
	listener.Offer();
	listener.connections[index].Queue(Connect(identifier));
	return index;
}


// Queues bytes on the connection of a client.
static void Queue(RetainedListener& listener, std::size_t index, const std::vector<uint8>& bytes) {
	listener.connections[index].Queue(bytes);
}


// Serves the broker until the queued bytes are handled. The idle wait moves the clock, so the pass ends.
template <typename BrokerType>
static void Serve(BrokerType& broker) {
	VHAL_CHECK_EQ(broker.Poll(50U), ResultStatus::ok);
}


// A retained PUBLISH is stored, and a subscriber that comes later gets it with RETAIN 1, with its bytes (MQTT-3.3.1-5 and MQTT-3.3.1-8).
static void TestRetainedPublishIsStoredAndSentToALaterSubscriber() {
	retainedNowMs = 0U;
	RetainedListener listener;
	AttachClock(listener);
	RetainedBroker broker(listener);

	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x01U, "sensor/temp", 0U, "21"));
	Serve(broker);
	VHAL_CHECK_EQ(broker.GetStatistics().retainedStored, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDelivered, 0U);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(5U, { "sensor/#" }));
	Serve(broker);

	const std::vector<uint8> expected = Concat(Concat(ConnackAccepted(), Suback(5U, { 0x00U })), PublishBytes(0x01U, "sensor/temp", 0U, "21"));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().retainedSent, 1U);
}


// A client that is already subscribed gets a retained PUBLISH as an ordinary message, with RETAIN 0 (MQTT-3.3.1-9). The message is stored too.
static void TestEstablishedSubscriberGetsRetainZero() {
	retainedNowMs = 0U;
	RetainedListener listener;
	AttachClock(listener);
	RetainedBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { "x/y" }));
	Serve(broker);

	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x01U, "x/y", 0U, "v"));
	Serve(broker);

	const std::vector<uint8> expected = Concat(Concat(ConnackAccepted(), Suback(1U, { 0x00U })), PublishBytes(0x00U, "x/y", 0U, "v"));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().retainedStored, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().retainedSent, 0U);
}


// An empty retained payload removes the topic's message (MQTT-3.3.1-10, MQTT-3.3.1-11), and the PUBLISH is still routed to the subscribers
// that match (MQTT-3.3.1-10). A later subscriber gets nothing.
static void TestEmptyRetainedPayloadDeletesAndIsRouted() {
	retainedNowMs = 0U;
	RetainedListener listener;
	AttachClock(listener);
	RetainedBroker broker(listener);

	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x01U, "d/e", 0U, "1"));
	Serve(broker);

	std::size_t first = ConnectClient(listener, "first");
	Queue(listener, first, Subscribe(2U, { "d/e" }));
	Serve(broker);

	Queue(listener, publisher, PublishBytes(0x01U, "d/e", 0U, ""));
	Serve(broker);

	std::size_t second = ConnectClient(listener, "second");
	Queue(listener, second, Subscribe(4U, { "d/e" }));
	Serve(broker);

	const std::vector<uint8> firstExpected = Concat(
		Concat(Concat(ConnackAccepted(), Suback(2U, { 0x00U })), PublishBytes(0x01U, "d/e", 0U, "1")),
		PublishBytes(0x00U, "d/e", 0U, ""));
	VHAL_CHECK(SameBytes(listener.connections[first].written, firstExpected));
	VHAL_CHECK(SameBytes(listener.connections[second].written, Concat(ConnackAccepted(), Suback(4U, { 0x00U }))));
	VHAL_CHECK_EQ(broker.GetStatistics().retainedDeleted, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().retainedStored, 1U);
}


// A wildcard subscription gets each retained message that matches, in the order the store holds them. A message that does not match is not sent.
static void TestWildcardSubscriptionGetsEveryRetainedMatch() {
	retainedNowMs = 0U;
	RetainedListener listener;
	AttachClock(listener);
	RetainedBroker broker(listener);

	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x01U, "w/a", 0U, "1"));
	Queue(listener, publisher, PublishBytes(0x01U, "w/b", 0U, "2"));
	Queue(listener, publisher, PublishBytes(0x01U, "other", 0U, "3"));
	Serve(broker);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(3U, { "w/#" }));
	Serve(broker);

	const std::vector<uint8> expected = Concat(
		Concat(Concat(ConnackAccepted(), Suback(3U, { 0x00U })), PublishBytes(0x01U, "w/a", 0U, "1")),
		PublishBytes(0x01U, "w/b", 0U, "2"));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().retainedStored, 3U);
	VHAL_CHECK_EQ(broker.GetStatistics().retainedSent, 2U);
}


// A topic that starts with $ is stored, but a filter that starts with # does not match it (MQTT-4.7.2-1). Its own filter gets it.
static void TestSysTopicIsStoredButNotSentToHash() {
	retainedNowMs = 0U;
	RetainedListener listener;
	AttachClock(listener);
	RetainedBroker broker(listener);

	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x01U, "$SYS/broker/uptime", 0U, "9"));
	Queue(listener, publisher, PublishBytes(0x01U, "plain", 0U, "p"));
	Serve(broker);

	std::size_t hash = ConnectClient(listener, "hash");
	Queue(listener, hash, Subscribe(4U, { "#" }));
	Serve(broker);

	std::size_t sys = ConnectClient(listener, "sys");
	Queue(listener, sys, Subscribe(5U, { "$SYS/broker/uptime" }));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[hash].written, Concat(Concat(ConnackAccepted(), Suback(4U, { 0x00U })), PublishBytes(0x01U, "plain", 0U, "p"))));
	VHAL_CHECK(SameBytes(listener.connections[sys].written, Concat(Concat(ConnackAccepted(), Suback(5U, { 0x00U })), PublishBytes(0x01U, "$SYS/broker/uptime", 0U, "9"))));
	VHAL_CHECK_EQ(broker.GetStatistics().retainedStored, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().retainedSent, 2U);
}


// A filter that gets 0x80 gets no retained message, even when one matches it (MQTT-3.8.4-5). Here the pool has one entry, which the first client
// holds, so the second client's filter is refused by the full pool.
static void TestRefusedFilterGetsNothing() {
	retainedNowMs = 0U;
	RetainedListener listener;
	AttachClock(listener);
	OneSubscriptionRetainedBroker broker(listener);

	std::size_t first = ConnectClient(listener, "first");
	Queue(listener, first, Subscribe(1U, { "a" }));
	Serve(broker);

	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x01U, "b/x", 0U, "1"));
	Serve(broker);

	std::size_t second = ConnectClient(listener, "second");
	Queue(listener, second, Subscribe(2U, { "b/#" }));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[second].written, Concat(ConnackAccepted(), Suback(2U, { 0x80U }))));
	VHAL_CHECK_EQ(broker.GetStatistics().subscribeRefusals, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().retainedSent, 0U);
}


// A SUBSCRIBE of a filter that is identical to an existing one replaces it, and the retained messages that match are sent again (MQTT-3.8.4-3).
static void TestReplacedSubscriptionGetsTheRetainedMessagesAgain() {
	retainedNowMs = 0U;
	RetainedListener listener;
	AttachClock(listener);
	RetainedBroker broker(listener);

	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x01U, "rep/x", 0U, "1"));
	Serve(broker);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { "rep/#" }));
	Serve(broker);
	Queue(listener, subscriber, Subscribe(2U, { "rep/#" }));
	Serve(broker);

	const std::vector<uint8> retained = PublishBytes(0x01U, "rep/x", 0U, "1");
	const std::vector<uint8> expected = Concat(
		Concat(Concat(Concat(ConnackAccepted(), Suback(1U, { 0x00U })), retained), Suback(2U, { 0x00U })),
		retained);
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().retainedSent, 2U);
}


// A full store does not keep a new topic, but it still routes the message to the subscribers, and it counts the miss. The topic then has no
// retained message, so a later subscriber gets nothing for it.
static void TestFullStoreStillRoutesAndCountsTheMiss() {
	retainedNowMs = 0U;
	RetainedListener listener;
	AttachClock(listener);
	FullRetainedBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { "f/#" }));
	Serve(broker);

	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x01U, "f/1", 0U, "a"));
	Queue(listener, publisher, PublishBytes(0x01U, "f/2", 0U, "b"));
	Queue(listener, publisher, PublishBytes(0x01U, "f/3", 0U, "c"));
	Serve(broker);

	const std::vector<uint8> expected = Concat(
		Concat(Concat(Concat(ConnackAccepted(), Suback(1U, { 0x00U })), PublishBytes(0x00U, "f/1", 0U, "a")), PublishBytes(0x00U, "f/2", 0U, "b")),
		PublishBytes(0x00U, "f/3", 0U, "c"));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().retainedStored, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().retainedStoreMisses, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesReceived, 3U);

	std::size_t later = ConnectClient(listener, "later");
	Queue(listener, later, Subscribe(3U, { "f/3" }));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[later].written, Concat(ConnackAccepted(), Suback(3U, { 0x00U }))));
}


// The counts of the store: a new message, a replace, a delete, a message that does not fit, and the sends on a subscription.
static void TestStatisticsCountTheRetainedMessages() {
	retainedNowMs = 0U;
	RetainedListener listener;
	AttachClock(listener);
	FullRetainedBroker broker(listener);

	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x01U, "s/a", 0U, "1"));
	Queue(listener, publisher, PublishBytes(0x01U, "s/b", 0U, "2"));
	Queue(listener, publisher, PublishBytes(0x01U, "s/a", 0U, "3"));
	Queue(listener, publisher, PublishBytes(0x01U, "s/b", 0U, ""));
	Queue(listener, publisher, PublishBytes(0x01U, "s/c", 0U, "4"));
	Queue(listener, publisher, PublishBytes(0x01U, "s/d", 0U, "5"));
	Serve(broker);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(6U, { "s/#" }));
	Serve(broker);

	const FullRetainedBroker::Statistics statistics = broker.GetStatistics();
	VHAL_CHECK_EQ(statistics.retainedStored, 4U);
	VHAL_CHECK_EQ(statistics.retainedDeleted, 1U);
	VHAL_CHECK_EQ(statistics.retainedStoreMisses, 1U);
	VHAL_CHECK_EQ(statistics.retainedSent, 2U);
	VHAL_CHECK_EQ(statistics.retainedSkipped, 0U);
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written,
		Concat(Concat(Concat(ConnackAccepted(), Suback(6U, { 0x00U })), PublishBytes(0x01U, "s/a", 0U, "3")), PublishBytes(0x01U, "s/c", 0U, "4"))));
}


// A retained message whose whole packet is larger than MaxPacketSize is skipped and counted, and the others are sent (section 3.3). Such a
// message can only come from a store that was filled from outside the broker, so the test fills the shared store first.
static void TestRetainedMessageLargerThanPacketIsSkipped() {
	retainedNowMs = 0U;
	SharedRetainedStore::Shared().Clear();
	const std::string large(40U, 'x');
	VHAL_CHECK(SharedRetainedStore::Shared().Store("big/one", AsBytes(large), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	VHAL_CHECK(SharedRetainedStore::Shared().Store("big/two", AsBytes("x"), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);

	RetainedListener listener;
	AttachClock(listener);
	SmallPacketRetainedBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(6U, { "big/#" }));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(Concat(ConnackAccepted(), Suback(6U, { 0x00U })), PublishBytes(0x01U, "big/two", 0U, "x"))));
	VHAL_CHECK_EQ(broker.GetStatistics().retainedSkipped, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().retainedSent, 1U);
	SharedRetainedStore::Shared().Clear();
}


// The application's Publish with retain keeps the message as a client's PUBLISH with RETAIN 1 does, and an empty payload removes it. A Publish
// without retain keeps nothing.
static void TestApplicationPublishWithRetain() {
	retainedNowMs = 0U;
	RetainedListener listener;
	AttachClock(listener);
	RetainedBroker broker(listener);

	VHAL_CHECK(broker.Publish("app/state", AsBytes("on"), true) == ResultStatus::ok);
	VHAL_CHECK(broker.Publish("app/plain", AsBytes("x")) == ResultStatus::ok);
	VHAL_CHECK_EQ(broker.GetStatistics().retainedStored, 1U);
	VHAL_CHECK(broker.Publish("app/#", AsBytes("x"), true) == ResultStatus::invalidData);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(7U, { "app/#" }));
	Serve(broker);
	VHAL_CHECK(broker.Publish("app/state", std::span<const uint8>(), true) == ResultStatus::ok);

	std::size_t later = ConnectClient(listener, "later");
	Queue(listener, later, Subscribe(8U, { "app/#" }));
	Serve(broker);

	const std::vector<uint8> expected = Concat(
		Concat(Concat(ConnackAccepted(), Suback(7U, { 0x00U })), PublishBytes(0x01U, "app/state", 0U, "on")),
		PublishBytes(0x00U, "app/state", 0U, ""));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK(SameBytes(listener.connections[later].written, Concat(ConnackAccepted(), Suback(8U, { 0x00U }))));
	VHAL_CHECK_EQ(broker.GetStatistics().retainedDeleted, 1U);
}


// A broker without a store routes a retained PUBLISH as an ordinary one, with RETAIN 0, and keeps nothing: a later subscriber gets no message.
static void TestWithoutStoreRetainIsRoutedAndNotKept() {
	retainedNowMs = 0U;
	RetainedListener listener;
	AttachClock(listener);
	PlainBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { "ns/#" }));
	Serve(broker);

	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x01U, "ns/x", 0U, "1"));
	Serve(broker);

	std::size_t later = ConnectClient(listener, "later");
	Queue(listener, later, Subscribe(2U, { "ns/x" }));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(Concat(ConnackAccepted(), Suback(1U, { 0x00U })), PublishBytes(0x00U, "ns/x", 0U, "1"))));
	VHAL_CHECK(SameBytes(listener.connections[later].written, Concat(ConnackAccepted(), Suback(2U, { 0x00U }))));
}


int main() {
	TestRetainedPublishIsStoredAndSentToALaterSubscriber();
	TestEstablishedSubscriberGetsRetainZero();
	TestEmptyRetainedPayloadDeletesAndIsRouted();
	TestWildcardSubscriptionGetsEveryRetainedMatch();
	TestSysTopicIsStoredButNotSentToHash();
	TestRefusedFilterGetsNothing();
	TestReplacedSubscriptionGetsTheRetainedMessagesAgain();
	TestFullStoreStillRoutesAndCountsTheMiss();
	TestStatisticsCountTheRetainedMessages();
	TestRetainedMessageLargerThanPacketIsSkipped();
	TestApplicationPublishWithRetain();
	TestWithoutStoreRetainIsRoutedAndNotKept();
	return VhalCheck::Finish("TestBrokerRetained");
}
