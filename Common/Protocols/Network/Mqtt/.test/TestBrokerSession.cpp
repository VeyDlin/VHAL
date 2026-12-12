// The session store of the MQTT broker over FakeListener and a fake clock (MQTT 3.1.1 sections 3.1.2.4, 3.1.4, 3.2.2.2, 4.1 and 4.3.3): the CONNECT matrix
// with each CONNACK byte, a Clean Session 0 subscription kept across a reconnect and the same with Clean Session 1, an UNSUBSCRIBE that removes the stored
// filter, a QoS 2 identifier held across a reconnect (resent, not routed again, answered with PUBREC, then released with PUBCOMP), a Clean Session 0
// takeover that resumes the session, the refusals of a full store and of a full pool with the session kept intact, a broker without a store that keeps
// nothing and has the same size, and the empty Client Identifier, which still gets CONNACK 0x02.
#include "FakeListener.h"
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/MemoryBrokerSessionStore.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>


static uint32 sessionNowMs = 0U;


static uint32 SessionNowMs() {
	return sessionNowMs;
}


// The listener of every broker here: four connections, which the test offers one at a time, in the order of the calls to Offer.
using SessionListener = FakeListener<8U>;


// A broker with a session store of two sessions, each with up to four subscriptions and two held identifiers, and a pool of eight subscriptions.
using SessionBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<SessionListener>()
		.Clock<&SessionNowMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 2U)
		.SessionStore<Mqtt::MemoryBrokerSessionStore<2U, 4U, 32U, 2U>>();
}>;


// The same broker with a pool of two subscriptions, so that a stored session with two filters cannot be restored while another client holds one.
using SmallPoolBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<SessionListener>()
		.Clock<&SessionNowMs>()
		.MaxClients(4U)
		.Subscriptions(2U, 32U)
		.IdleWait(1U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 2U)
		.SessionStore<Mqtt::MemoryBrokerSessionStore<2U, 4U, 32U, 2U>>();
}>;


// The same broker without SessionStore(), which keeps no session. Its statistics have no session counts.
using PlainBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<SessionListener>()
		.Clock<&SessionNowMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 2U);
}>;


// The statistics of a broker without a store that keeps sessions have the counts of the QoS 1 and QoS 2 modules only, which is 18 counts (the same as
// before the session store), and the broker with a store has seven more: the four session counts and the three message counts of part B.
static_assert(sizeof(void*) != 8U || sizeof(PlainBroker::Statistics) == 18U * sizeof(uint32),
	"MQTT: a broker without a session store has no session counts");
static_assert(sizeof(void*) != 8U || sizeof(SessionBroker::Statistics) == 25U * sizeof(uint32),
	"MQTT: a broker with a session store has the seven session counts more");


// Every transport of the listener reads the fake clock.
static void AttachClock(SessionListener& listener) {
	listener.clockMs = &sessionNowMs;
	for (FakeTransport& transport : listener.connections) {
		transport.clockMs = &sessionNowMs;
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


// A CONNECT with the connect flags given (MQTT 3.1.1 section 3.1.2.4 for Clean Session at bit 1) and a Keep Alive of 60 seconds.
static std::vector<uint8> Connect(std::string_view identifier, uint8 connectFlags) {
	std::vector<uint8> body = Bytes({ 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, connectFlags, 0x00U, 0x3CU, 0x00U, static_cast<uint8>(identifier.size()) });
	body.insert(body.end(), identifier.begin(), identifier.end());
	return Concat(Bytes({ 0x10U, static_cast<uint8>(body.size()) }), body);
}


// A CONNECT with Clean Session 0 (flags 0x00), which keeps its session (section 3.1.2.4).
static std::vector<uint8> ConnectCleanZero(std::string_view identifier) {
	return Connect(identifier, 0x00U);
}


// A CONNECT with Clean Session 1 (flags 0x02).
static std::vector<uint8> ConnectCleanOne(std::string_view identifier) {
	return Connect(identifier, 0x02U);
}


// A CONNACK with the Session Present flag and the return code given (MQTT 3.1.1 section 3.2).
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


// An UNSUBSCRIBE of one filter (MQTT 3.1.1 section 3.10).
static std::vector<uint8> Unsubscribe(uint16 identifier, std::string_view filter) {
	std::vector<uint8> body = Bytes({ static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU),
		static_cast<uint8>(filter.size() >> 8U), static_cast<uint8>(filter.size() & 0xFFU) });
	body.insert(body.end(), filter.begin(), filter.end());
	return Concat(Bytes({ 0xA2U, static_cast<uint8>(body.size()) }), body);
}


// An UNSUBACK with the packet identifier (MQTT 3.1.1 section 3.11).
static std::vector<uint8> Unsuback(uint16 identifier) {
	return Bytes({ 0xB0U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
}


// A SUBACK with the packet identifier and the return codes (MQTT 3.1.1 section 3.9).
static std::vector<uint8> Suback(uint16 identifier, std::initializer_list<uint8> codes) {
	std::vector<uint8> body = Bytes({ static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
	body.insert(body.end(), codes.begin(), codes.end());
	return Concat(Bytes({ 0x90U, static_cast<uint8>(body.size()) }), body);
}


// A PUBLISH with the flags given (QoS and RETAIN, with DUP in bit 3), the topic, the packet identifier when the QoS is above 0, and the payload (section 3.3).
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


// A PUBREC, a PUBREL and a PUBCOMP with the packet identifier (MQTT 3.1.1 sections 3.5 to 3.7).
static std::vector<uint8> Pubrec(uint16 identifier) {
	return Bytes({ 0x50U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
}


static std::vector<uint8> Pubrel(uint16 identifier) {
	return Bytes({ 0x62U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
}


static std::vector<uint8> Pubcomp(uint16 identifier) {
	return Bytes({ 0x70U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
}


// A DISCONNECT (MQTT 3.1.1 section 3.14). It closes the connection without a will.
static std::vector<uint8> Disconnect() {
	return Bytes({ 0xE0U, 0x00U });
}


// Queues the CONNECT of a client. Its connection is the next one that the listener hands out, and its index is returned.
static std::size_t ConnectClient(SessionListener& listener, const std::vector<uint8>& connect) {
	std::size_t index = listener.offeredCount;
	listener.Offer();
	listener.connections[index].Queue(connect);
	return index;
}


// Queues bytes on the connection of a client.
static void Queue(SessionListener& listener, std::size_t index, const std::vector<uint8>& bytes) {
	listener.connections[index].Queue(bytes);
}


// Serves the broker until the queued bytes are handled.
template <typename BrokerType>
static void Serve(BrokerType& broker) {
	VHAL_CHECK_EQ(broker.Poll(50U), ResultStatus::ok);
}


// The subscriptions of a session of the store, as the filter and the QoS granted for each, in the order of the store.
template <typename BrokerType>
static std::vector<std::string> StoredFilters(BrokerType& broker, std::string_view identifier) {
	std::vector<std::string> filters;
	std::optional<std::size_t> session = broker.GetSessionStore().Find(identifier);
	if (session.has_value()) {
		broker.GetSessionStore().ForEachSubscription(*session, [&filters](std::string_view filter, Mqtt::QualityOfService granted) {
			static_cast<void>(granted);
			filters.push_back(std::string(filter));
		});
	}

	return filters;
}


// A CONNECT with Clean Session 0 for a client that subscribes to the filters, then disconnects. Its connection is closed by the DISCONNECT.
template <typename BrokerType>
static void ConnectSubscribeAndDisconnect(SessionListener& listener, BrokerType& broker, std::string_view identifier,
	std::initializer_list<std::pair<std::string_view, uint8>> requests) {
	std::size_t client = ConnectClient(listener, ConnectCleanZero(identifier));
	Serve(broker);
	Queue(listener, client, Subscribe(1U, requests));
	Serve(broker);
	Queue(listener, client, Disconnect());
	Serve(broker);
}


// A Clean Session 0 subscription is kept across a reconnect: the client gets the message to its filter on the new connection, with no new SUBSCRIBE,
// and its CONNACK has Session Present 1 (MQTT-3.2.2-2).
static void TestCleanSessionZeroSubscriptionIsDeliveredAfterReconnect() {
	sessionNowMs = 0U;
	SessionListener listener;
	AttachClock(listener);
	SessionBroker broker(listener);

	ConnectSubscribeAndDisconnect(listener, broker, "keep", { { "t/#", 0U } });
	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
	Serve(broker);

	std::size_t client = ConnectClient(listener, ConnectCleanZero("keep"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x00U, "t/x", 0U, "pl"));
	Serve(broker);

	const std::vector<uint8> expected = Concat(Connack(true, 0x00U), PublishBytes(0x00U, "t/x", 0U, "pl"));
	VHAL_CHECK(SameBytes(listener.connections[client].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsResumed, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsCreated, 1U);
}


// A CONNECT with Clean Session 1 for the same identifier discards the stored session (MQTT-3.1.2-6): its CONNACK has Session Present 0, the old filter
// does not get the message, and the store holds nothing for the identifier.
static void TestCleanSessionOneDiscardsTheStoredSubscription() {
	sessionNowMs = 0U;
	SessionListener listener;
	AttachClock(listener);
	SessionBroker broker(listener);

	ConnectSubscribeAndDisconnect(listener, broker, "drop", { { "t/#", 0U } });
	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
	Serve(broker);

	std::size_t client = ConnectClient(listener, ConnectCleanOne("drop"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x00U, "t/x", 0U, "pl"));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[client].written, Connack(false, 0x00U)));
	VHAL_CHECK(!broker.GetSessionStore().Find("drop").has_value());
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsDiscarded, 1U);
}


// The CONNECT matrix, with each CONNACK byte: Clean Session 1 with no stored session is Session Present 0, and Clean Session 0 with none creates one
// with Session Present 0 (MQTT-3.2.2-3). Clean Session 0 with a stored session is Session Present 1 (MQTT-3.2.2-2), and Clean Session 1 with one is 0.
static void TestConnectMatrixCheckEachConnackByte() {
	sessionNowMs = 0U;
	SessionListener listener;
	AttachClock(listener);
	SessionBroker broker(listener);

	std::size_t cleanOneNone = ConnectClient(listener, ConnectCleanOne("one"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[cleanOneNone].written, Connack(false, 0x00U)));
	VHAL_CHECK(!broker.GetSessionStore().Find("one").has_value());

	std::size_t cleanZeroNone = ConnectClient(listener, ConnectCleanZero("zero"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[cleanZeroNone].written, Connack(false, 0x00U)));
	VHAL_CHECK(broker.GetSessionStore().Find("zero").has_value());

	Queue(listener, cleanZeroNone, Disconnect());
	Serve(broker);
	std::size_t cleanZeroStored = ConnectClient(listener, ConnectCleanZero("zero"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[cleanZeroStored].written, Connack(true, 0x00U)));

	Queue(listener, cleanZeroStored, Disconnect());
	Serve(broker);
	std::size_t cleanOneStored = ConnectClient(listener, ConnectCleanOne("zero"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[cleanOneStored].written, Connack(false, 0x00U)));
	VHAL_CHECK(!broker.GetSessionStore().Find("zero").has_value());

	VHAL_CHECK_EQ(broker.GetStatistics().sessionsCreated, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsResumed, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsDiscarded, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsRefused, 0U);
}


// An UNSUBSCRIBE while connected removes the filter from the stored session too, so the reconnect does not get it, and the other filter is still there.
static void TestUnsubscribeRemovesTheStoredFilter() {
	sessionNowMs = 0U;
	SessionListener listener;
	AttachClock(listener);
	SessionBroker broker(listener);

	std::size_t client = ConnectClient(listener, ConnectCleanZero("un"));
	Serve(broker);
	Queue(listener, client, Subscribe(1U, { { "a/1", 0U }, { "a/2", 0U } }));
	Serve(broker);
	Queue(listener, client, Unsubscribe(2U, "a/1"));
	Serve(broker);
	Queue(listener, client, Disconnect());
	Serve(broker);

	const std::vector<std::string> stored = StoredFilters(broker, "un");
	VHAL_CHECK_EQ(stored.size(), 1U);
	VHAL_CHECK(stored[0] == "a/2");

	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
	Serve(broker);
	std::size_t again = ConnectClient(listener, ConnectCleanZero("un"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x00U, "a/1", 0U, "x"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x00U, "a/2", 0U, "y"));
	Serve(broker);

	const std::vector<uint8> expected = Concat(Connack(true, 0x00U), PublishBytes(0x00U, "a/2", 0U, "y"));
	VHAL_CHECK(SameBytes(listener.connections[again].written, expected));
	VHAL_CHECK(SameBytes(listener.connections[client].written, Concat(Connack(false, 0x00U),
		Concat(Suback(1U, { 0x00U, 0x00U }), Unsuback(2U)))));
}


// A QoS 2 identifier that a Clean Session 0 client holds across a disconnect: the resend of its PUBLISH with DUP is answered with PUBREC again and is not
// routed again (MQTT-4.3.3-2), and the PUBREL then frees it and gets a PUBCOMP.
static void TestInboundQualityTwoIdentifierIsHeldAcrossAReconnect() {
	sessionNowMs = 0U;
	SessionListener listener;
	AttachClock(listener);
	SessionBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, ConnectCleanOne("sub"));
	Serve(broker);
	Queue(listener, subscriber, Subscribe(1U, { { "q", 2U } }));
	Serve(broker);

	std::size_t publisher = ConnectClient(listener, ConnectCleanZero("pub"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x04U, "q", 9U, "pl"));
	Serve(broker);
	Queue(listener, publisher, Disconnect());
	Serve(broker);
	VHAL_CHECK(!listener.connections[publisher].IsOpen());
	VHAL_CHECK(broker.GetSessionStore().Find("pub").has_value());

	std::size_t again = ConnectClient(listener, ConnectCleanZero("pub"));
	Serve(broker);
	Queue(listener, again, PublishBytes(0x0CU, "q", 9U, "pl"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[again].written, Concat(Connack(true, 0x00U), Pubrec(9U))));

	// The subscriber got the message once: the resend was not routed again.
	const std::vector<uint8> expected = Concat(Connack(false, 0x00U), Concat(Suback(1U, { 0x02U }), PublishBytes(0x04U, "q", 1U, "pl")));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));

	Queue(listener, again, Pubrel(9U));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[again].written, Concat(Connack(true, 0x00U), Concat(Pubrec(9U), Pubcomp(9U)))));
	std::optional<std::size_t> session = broker.GetSessionStore().Find("pub");
	VHAL_CHECK(session.has_value());
	VHAL_CHECK(!broker.GetSessionStore().IsInboundHeld(*session, 9U));
	VHAL_CHECK_EQ(broker.GetStatistics().duplicatesNotRouted, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesAcceptedAtQualityTwo, 1U);
}


// A Clean Session 0 CONNECT for an identifier that is connected takes the connection over (MQTT-3.1.4-2). The old connection is closed with nothing more
// sent, and the new one resumes the session, so its subscription gets the message (MQTT-3.2.2-2).
static void TestCleanSessionZeroTakeoverResumesTheSession() {
	sessionNowMs = 0U;
	SessionListener listener;
	AttachClock(listener);
	SessionBroker broker(listener);

	std::size_t older = ConnectClient(listener, ConnectCleanZero("take"));
	Serve(broker);
	Queue(listener, older, Subscribe(1U, { { "x", 0U } }));
	Serve(broker);

	std::size_t newer = ConnectClient(listener, ConnectCleanZero("take"));
	Serve(broker);
	VHAL_CHECK(!listener.connections[older].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[newer].written, Connack(true, 0x00U)));

	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x00U, "x", 0U, "z"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[newer].written, Concat(Connack(true, 0x00U), PublishBytes(0x00U, "x", 0U, "z"))));
	VHAL_CHECK(SameBytes(listener.connections[older].written, Concat(Connack(false, 0x00U), Suback(1U, { 0x00U }))));
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsResumed, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().refused, 0U);
}


// A store that is full refuses a new Clean Session 0 client with CONNACK 0x03, closes it, and counts it in sessionsRefused and in refused.
static void TestFullStoreRefusesANewCleanSessionZeroClient() {
	sessionNowMs = 0U;
	SessionListener listener;
	AttachClock(listener);
	SessionBroker broker(listener);

	std::size_t first = ConnectClient(listener, ConnectCleanZero("a"));
	Serve(broker);
	std::size_t second = ConnectClient(listener, ConnectCleanZero("b"));
	Serve(broker);
	std::size_t third = ConnectClient(listener, ConnectCleanZero("c"));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[first].written, Connack(false, 0x00U)));
	VHAL_CHECK(SameBytes(listener.connections[second].written, Connack(false, 0x00U)));
	VHAL_CHECK(SameBytes(listener.connections[third].written, Connack(false, 0x03U)));
	VHAL_CHECK(!listener.connections[third].IsOpen());
	VHAL_CHECK(!broker.GetSessionStore().Find("c").has_value());
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsRefused, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().refused, 1U);
}


// A pool that is full on restore refuses the Clean Session 0 client with CONNACK 0x03, rolls back the entries that the restore made, and keeps the stored
// session intact. When the pool has room again, the same client resumes it with both filters.
static void TestFullPoolOnRestoreRefusesAndKeepsTheSession() {
	sessionNowMs = 0U;
	SessionListener listener;
	AttachClock(listener);
	SmallPoolBroker broker(listener);

	ConnectSubscribeAndDisconnect(listener, broker, "a", { { "x/1", 0U }, { "x/2", 0U } });

	std::size_t other = ConnectClient(listener, ConnectCleanZero("b"));
	Serve(broker);
	Queue(listener, other, Subscribe(1U, { { "y/1", 0U } }));
	Serve(broker);

	std::size_t refused = ConnectClient(listener, ConnectCleanZero("a"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[refused].written, Connack(false, 0x03U)));
	VHAL_CHECK(!listener.connections[refused].IsOpen());
	VHAL_CHECK(StoredFilters(broker, "a").size() == 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsRefused, 1U);

	Queue(listener, other, Disconnect());
	Serve(broker);
	std::size_t resumed = ConnectClient(listener, ConnectCleanZero("a"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[resumed].written, Connack(true, 0x00U)));
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsResumed, 1U);
}


// A broker without a store that keeps sessions: a Clean Session 0 client gets Session Present 0, nothing is kept after its close, and its subscription
// does not get the message after a reconnect, as before the module was built.
static void TestBrokerWithoutAStoreKeepsNothing() {
	sessionNowMs = 0U;
	SessionListener listener;
	AttachClock(listener);
	PlainBroker broker(listener);

	std::size_t client = ConnectClient(listener, ConnectCleanZero("gone"));
	Serve(broker);
	Queue(listener, client, Subscribe(1U, { { "k", 0U } }));
	Serve(broker);
	Queue(listener, client, Disconnect());
	Serve(broker);

	std::size_t again = ConnectClient(listener, ConnectCleanZero("gone"));
	Serve(broker);
	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x00U, "k", 0U, "v"));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[again].written, Connack(false, 0x00U)));
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().accepted, 3U);
}


// The empty Client Identifier with Clean Session 0 is still refused with CONNACK 0x02 before the store is looked at (MQTT-3.1.3-8).
static void TestEmptyIdentifierWithCleanSessionZeroIsStillRefused() {
	sessionNowMs = 0U;
	SessionListener listener;
	AttachClock(listener);
	SessionBroker broker(listener);

	std::size_t client = ConnectClient(listener, ConnectCleanZero(""));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[client].written, Connack(false, 0x02U)));
	VHAL_CHECK(!listener.connections[client].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsCreated, 0U);
}


int main() {
	TestCleanSessionZeroSubscriptionIsDeliveredAfterReconnect();
	TestCleanSessionOneDiscardsTheStoredSubscription();
	TestConnectMatrixCheckEachConnackByte();
	TestUnsubscribeRemovesTheStoredFilter();
	TestInboundQualityTwoIdentifierIsHeldAcrossAReconnect();
	TestCleanSessionZeroTakeoverResumesTheSession();
	TestFullStoreRefusesANewCleanSessionZeroClient();
	TestFullPoolOnRestoreRefusesAndKeepsTheSession();
	TestBrokerWithoutAStoreKeepsNothing();
	TestEmptyIdentifierWithCleanSessionZeroIsStillRefused();
	return VhalCheck::Finish("TestBrokerSession");
}
