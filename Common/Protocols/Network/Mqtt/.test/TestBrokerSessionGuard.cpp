// The two guards of the session store of the MQTT broker (MQTT 3.1.1 sections 3.1.2.4, 3.9.3 and 3.2.2.2), over FakeListener and a fake clock. The
// restore check: a Clean Session 0 resume asks the authorizer for each stored filter, as a SUBSCRIBE does, and a filter that is refused now is not
// restored, is removed from the store and is counted, with the CONNECT still accepted with Session Present 1 and the other filters working. The session
// expiry: an offline session expires disconnectedMs after its close and not before, a Create on a full store succeeds after it and is refused just before,
// the Poll scan discards and counts the expired sessions, a connected session never expires, a resume keeps the session alive, and the clock wraps past
// 2^32 during the wait. The sizes of the brokers with the module off, and the statistics with it on.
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
#include <utility>
#include <vector>


static uint32 guardNowMs = 0U;


static uint32 GuardNowMs() {
	return guardNowMs;
}


// The filters that the test authorizer refuses are the ones that begin with guardRefusedPrefix. An empty prefix refuses nothing, so the policy can be
// changed by the test between two connections, as a policy that changed after a firmware update would be.
static std::string_view guardRefusedPrefix{};


// The authorizer of the restore tests. It allows every publish, and each subscribe whose filter does not begin with guardRefusedPrefix.
class GuardAuthorizer {
public:
	bool MayPublish(std::string_view clientIdentifier, std::string_view topicOrFilter) {
		static_cast<void>(clientIdentifier);
		static_cast<void>(topicOrFilter);
		return true;
	}


	bool MaySubscribe(std::string_view clientIdentifier, std::string_view topicOrFilter) {
		static_cast<void>(clientIdentifier);
		return guardRefusedPrefix.empty() || topicOrFilter.substr(0U, guardRefusedPrefix.size()) != guardRefusedPrefix;
	}
};


using GuardListener = FakeListener<8U>;


// A broker with an authorizer and a store that keeps sessions, without a last-seen time, so the restore check is the only one on.
using GuardBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<GuardListener>()
		.Clock<&GuardNowMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.Authorizer<GuardAuthorizer>()
		.SessionStore<Mqtt::MemoryBrokerSessionStore<2U, 4U, 32U, 2U>>();
}>;


// A store of two sessions that keeps the last-seen times (rule 18), which the expiry needs.
using ExpiryStore = Mqtt::MemoryBrokerSessionStore<2U, 4U, 32U, 2U, 23U, 8U, 512U, true>;


// The same broker without an expiry, and with it, with a timeout of 1000 ms. The two differ only in the expiry, so their statistics differ by one count.
using NoExpiryBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<GuardListener>()
		.Clock<&GuardNowMs>()
		.MaxClients(4U)
		.IdleWait(1U)
		.SessionStore<ExpiryStore>();
}>;


using ExpiryBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<GuardListener>()
		.Clock<&GuardNowMs>()
		.MaxClients(4U)
		.IdleWait(1U)
		.SessionStore<ExpiryStore>()
		.SessionExpiry(1000U);
}>;


// The statistics: the ten counts of the outcomes, the seven session counts (the same as TestBrokerSession.cpp), and the expiry count, which is the one
// more. The broker without an expiry has no expiry count, so it has the same size as before the module.
static_assert(sizeof(void*) != 8U || sizeof(NoExpiryBroker::Statistics) == 17U * sizeof(uint32),
	"MQTT: a broker without SessionExpiry() has no expiry count");
static_assert(sizeof(void*) != 8U || sizeof(ExpiryBroker::Statistics) == sizeof(NoExpiryBroker::Statistics) + sizeof(uint32),
	"MQTT: SessionExpiry() adds one count, sessionsExpired");

// The store with the times is the store without them plus the time of each session, so it is bigger than the store of TestBrokerSessionStore.cpp.
static_assert(sizeof(void*) != 8U || sizeof(ExpiryStore) > sizeof(Mqtt::MemoryBrokerSessionStore<2U, 4U, 32U, 2U>),
	"MQTT: the store that keeps the times is bigger than the one that keeps none");
static_assert(!Mqtt::MemoryBrokerSessionStore<2U, 4U, 32U, 2U>::keepsLastSeen, "MQTT: the default store keeps no times");
static_assert(ExpiryStore::keepsLastSeen, "MQTT: the store with the times keeps them");


// Every transport of the listener reads the fake clock.
static void AttachClock(GuardListener& listener) {
	listener.clockMs = &guardNowMs;
	for (FakeTransport& transport : listener.connections) {
		transport.clockMs = &guardNowMs;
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


// A PUBLISH with the flags given, the topic, the packet identifier when the QoS is above 0, and the payload (section 3.3).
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


// A DISCONNECT (MQTT 3.1.1 section 3.14). It closes the connection, and the session of a Clean Session 0 client stays.
static std::vector<uint8> Disconnect() {
	return Bytes({ 0xE0U, 0x00U });
}


// Queues the CONNECT of a client. Its connection is the next one that the listener hands out, and its index is returned.
static std::size_t ConnectClient(GuardListener& listener, const std::vector<uint8>& connect) {
	std::size_t index = listener.offeredCount;
	listener.Offer();
	listener.connections[index].Queue(connect);
	return index;
}


// Queues bytes on the connection of a client.
static void Queue(GuardListener& listener, std::size_t index, const std::vector<uint8>& bytes) {
	listener.connections[index].Queue(bytes);
}


// Serves the queued bytes with one pass of Poll (Poll(0) makes exactly one pass and does not wait), so the fake clock moves only when the test moves it.
template <typename BrokerType>
static void Serve(BrokerType& broker) {
	VHAL_CHECK_EQ(broker.Poll(0U), ResultStatus::ok);
}


// The subscriptions of a session of the store, as the filters in the order of the store.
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


// A CONNECT with Clean Session 0 for a client that subscribes to the filters, then disconnects.
template <typename BrokerType>
static void ConnectSubscribeAndDisconnect(GuardListener& listener, BrokerType& broker, std::string_view identifier,
	std::initializer_list<std::pair<std::string_view, uint8>> requests) {
	std::size_t client = ConnectClient(listener, ConnectCleanZero(identifier));
	Serve(broker);
	Queue(listener, client, Subscribe(1U, requests));
	Serve(broker);
	Queue(listener, client, Disconnect());
	Serve(broker);
}


// A CONNECT with Clean Session 0 that is followed by its DISCONNECT, so the session is offline from the close on.
template <typename BrokerType>
static void ConnectAndDisconnect(GuardListener& listener, BrokerType& broker, std::string_view identifier) {
	std::size_t client = ConnectClient(listener, ConnectCleanZero(identifier));
	Serve(broker);
	Queue(listener, client, Disconnect());
	Serve(broker);
}


// A stored filter that the authorizer refuses at a resume is not restored, it is removed from the store, and it is counted. The CONNECT is accepted with
// Session Present 1 (MQTT-3.2.2-2), the allowed filter gets the message, and the refused one does not (MQTT 3.9.3, section 3.1.2.4).
static void TestRefusedFilterIsNotRestoredRemovedAndCounted() {
	guardNowMs = 0U;
	guardRefusedPrefix = std::string_view{};
	GuardListener listener;
	AttachClock(listener);
	GuardBroker broker(listener);

	ConnectSubscribeAndDisconnect(listener, broker, "keep", { { "a/#", 0U }, { "b/#", 0U } });
	VHAL_CHECK_EQ(StoredFilters(broker, "keep").size(), 2U);

	guardRefusedPrefix = "a/";
	std::size_t client = ConnectClient(listener, ConnectCleanZero("keep"));
	Serve(broker);
	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x00U, "a/x", 0U, "one"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x00U, "b/x", 0U, "two"));
	Serve(broker);

	const std::vector<uint8> expected = Concat(Connack(true, 0x00U), PublishBytes(0x00U, "b/x", 0U, "two"));
	VHAL_CHECK(SameBytes(listener.connections[client].written, expected));
	VHAL_CHECK(listener.connections[client].IsOpen());
	const std::vector<std::string> filters = StoredFilters(broker, "keep");
	VHAL_CHECK_EQ(filters.size(), 1U);
	VHAL_CHECK(filters.size() == 1U && filters[0] == "b/#");
	VHAL_CHECK_EQ(broker.GetStatistics().subscribePolicyRefusals, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsResumed, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsRefused, 0U);
	guardRefusedPrefix = std::string_view{};
}


// Two refused filters, with an allowed one between them: each is removed after its own walk of the store, and both are counted, and the allowed one is kept.
static void TestEachRefusedFilterIsRemovedAfterItsOwnWalk() {
	guardNowMs = 0U;
	guardRefusedPrefix = std::string_view{};
	GuardListener listener;
	AttachClock(listener);
	GuardBroker broker(listener);

	ConnectSubscribeAndDisconnect(listener, broker, "many", { { "x/1", 0U }, { "y/#", 0U }, { "x/2", 0U } });

	guardRefusedPrefix = "x/";
	std::size_t client = ConnectClient(listener, ConnectCleanZero("many"));
	Serve(broker);
	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x00U, "x/1", 0U, "no"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x00U, "y/z", 0U, "yes"));
	Serve(broker);

	const std::vector<uint8> expected = Concat(Connack(true, 0x00U), PublishBytes(0x00U, "y/z", 0U, "yes"));
	VHAL_CHECK(SameBytes(listener.connections[client].written, expected));
	const std::vector<std::string> filters = StoredFilters(broker, "many");
	VHAL_CHECK(filters.size() == 1U && filters[0] == "y/#");
	VHAL_CHECK_EQ(broker.GetStatistics().subscribePolicyRefusals, 2U);
	guardRefusedPrefix = std::string_view{};
}


// A session expires disconnectedMs after its close, and not before. With the store full of expired and fresh sessions, a Create succeeds from the
// expiry on: at 999 ms it is refused with CONNACK 0x03, and at 1000 ms it gets the room, since the expired sessions are discarded first.
static void TestSessionExpiresAfterItsTimeAndCreateSucceedsOnlyThen() {
	guardNowMs = 0U;
	GuardListener listener;
	AttachClock(listener);
	ExpiryBroker broker(listener);

	ConnectAndDisconnect(listener, broker, "a");
	ConnectAndDisconnect(listener, broker, "b");
	VHAL_CHECK(broker.GetSessionStore().Find("a").has_value());
	VHAL_CHECK(broker.GetSessionStore().Find("b").has_value());

	guardNowMs = 500U;
	std::size_t early = ConnectClient(listener, ConnectCleanZero("c"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[early].written, Connack(false, 0x03U)));

	guardNowMs = 999U;
	std::size_t justBefore = ConnectClient(listener, ConnectCleanZero("d"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[justBefore].written, Connack(false, 0x03U)));
	VHAL_CHECK(broker.GetSessionStore().Find("a").has_value());
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsExpired, 0U);

	guardNowMs = 1000U;
	std::size_t atExpiry = ConnectClient(listener, ConnectCleanZero("e"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[atExpiry].written, Connack(false, 0x00U)));
	VHAL_CHECK(!broker.GetSessionStore().Find("a").has_value());
	VHAL_CHECK(!broker.GetSessionStore().Find("b").has_value());
	VHAL_CHECK(broker.GetSessionStore().Find("e").has_value());
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsExpired, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsRefused, 2U);
}


// The Poll scan discards the expired sessions, and counts them. Before the expiry time nothing is discarded, and the scan runs at most once per interval.
static void TestPollScanDiscardsAndCountsTheExpiredSessions() {
	guardNowMs = 0U;
	GuardListener listener;
	AttachClock(listener);
	ExpiryBroker broker(listener);

	ConnectAndDisconnect(listener, broker, "a");
	ConnectAndDisconnect(listener, broker, "b");

	guardNowMs = 999U;
	Serve(broker);
	VHAL_CHECK(broker.GetSessionStore().Find("a").has_value());
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsExpired, 0U);

	guardNowMs = 1000U;
	Serve(broker);
	VHAL_CHECK(!broker.GetSessionStore().Find("a").has_value());
	VHAL_CHECK(!broker.GetSessionStore().Find("b").has_value());
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsExpired, 2U);
}


// A connected session never expires: the scan runs long after its creation, and the session of the open connection is still stored and still resumable.
static void TestConnectedSessionNeverExpires() {
	guardNowMs = 0U;
	GuardListener listener;
	AttachClock(listener);
	ExpiryBroker broker(listener);

	std::size_t client = ConnectClient(listener, ConnectCleanZero("live"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[client].written, Connack(false, 0x00U)));

	guardNowMs = 5000U;
	Serve(broker);
	VHAL_CHECK(listener.connections[client].IsOpen());
	VHAL_CHECK(broker.GetSessionStore().Find("live").has_value());
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsExpired, 0U);
}


// A resume makes the session online again, so it is not expired while it is connected, and the idle time starts at its next close. The scan runs at
// 1500 with the session online, at 2500 with it idle for 900 ms, and at 3500 with it idle for 1900 ms, when it is discarded. The resume and the close are
// the only two moments that set the last-seen time, so the timeline is the one of the close at 1600.
static void TestResumeRestartsTheIdleTime() {
	guardNowMs = 0U;
	GuardListener listener;
	AttachClock(listener);
	ExpiryBroker broker(listener);

	ConnectAndDisconnect(listener, broker, "r");

	guardNowMs = 800U;
	std::size_t client = ConnectClient(listener, ConnectCleanZero("r"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[client].written, Connack(true, 0x00U)));

	guardNowMs = 1500U;
	Serve(broker);
	VHAL_CHECK(broker.GetSessionStore().Find("r").has_value());

	guardNowMs = 1600U;
	Queue(listener, client, Disconnect());
	Serve(broker);

	guardNowMs = 2500U;
	Serve(broker);
	VHAL_CHECK(broker.GetSessionStore().Find("r").has_value());
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsExpired, 0U);

	guardNowMs = 3500U;
	Serve(broker);
	VHAL_CHECK(!broker.GetSessionStore().Find("r").has_value());
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsExpired, 1U);
}


// The clock wraps past 2^32 while the session waits. The session closes at 0xFFFFFF00, so it has 999 ms of idle time at 743 after the wrap, and it is
// not expired, and 1000 ms at 744 after the wrap, and it is expired. The check of Ticks.h is the difference, so it holds across the wrap.
static void TestClockWrapDuringTheWaitStillExpiresAtTheTime() {
	guardNowMs = 0xFFFFFF00U;
	GuardListener listener;
	AttachClock(listener);
	ExpiryBroker broker(listener);

	ConnectAndDisconnect(listener, broker, "w");

	guardNowMs = 743U;
	Serve(broker);
	VHAL_CHECK(broker.GetSessionStore().Find("w").has_value());
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsExpired, 0U);

	guardNowMs = 744U;
	Serve(broker);
	VHAL_CHECK(!broker.GetSessionStore().Find("w").has_value());
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsExpired, 1U);
}


int main() {
	TestRefusedFilterIsNotRestoredRemovedAndCounted();
	TestEachRefusedFilterIsRemovedAfterItsOwnWalk();
	TestSessionExpiresAfterItsTimeAndCreateSucceedsOnlyThen();
	TestPollScanDiscardsAndCountsTheExpiredSessions();
	TestConnectedSessionNeverExpires();
	TestResumeRestartsTheIdleTime();
	TestClockWrapDuringTheWaitStillExpiresAtTheTime();
	return VhalCheck::Finish("TestBrokerSessionGuard");
}
