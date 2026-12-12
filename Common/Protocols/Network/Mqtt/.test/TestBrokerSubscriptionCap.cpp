// The per-client cap on the subscription pool of the MQTT broker over FakeListener and a fake clock (MQTT 3.1.1 sections 3.8.4, 3.9.3 and 3.2.2.2): a
// SUBSCRIBE of a new filter that would take its client over the cap gets 0x80 while the other filters are granted, a filter identical to one the client
// holds replaces it at the cap, an UNSUBSCRIBE frees room under the cap, each client reaches its own cap independently, the statistic counts the cap
// refusals apart from subscribeRefusals, with GuaranteeRestore() one client at its cap does not make another client's SUBSCRIBE or restore fail, a stored
// session with more filters than the cap is refused with CONNACK 0x03 and kept, a restore within the cap counts its entries, and a broker without the cap
// has no counter for it.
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
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>


static uint32 capNowMs = 0U;


static uint32 CapNowMs() {
	return capNowMs;
}


// The listener of every broker here: eight connections, offered one at a time, so that a client may reconnect after it has disconnected.
using CapListener = FakeListener<8U>;


// Four clients, each with a cap of two entries, and a pool of eight entries. Four times two is not above eight, so GuaranteeRestore() holds.
using CapBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<CapListener>().Clock<&CapNowMs>().MaxClients(4U).Subscriptions(8U, 16U, 2U).GuaranteeRestore().IdleWait(1U);
}>;


// The same broker with a session store of four sessions of up to four filters, so that a stored session can hold more filters than the cap.
using CapStoreBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<CapListener>()
		.Clock<&CapNowMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 16U, 2U)
		.GuaranteeRestore()
		.IdleWait(1U)
		.SessionStore<Mqtt::MemoryBrokerSessionStore<4U, 4U, 16U, 2U>>();
}>;


// The same pool with no cap, so the cap is the only difference between the brokers.
using UncappedBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<CapListener>().Clock<&CapNowMs>().MaxClients(4U).Subscriptions(8U, 16U).IdleWait(1U);
}>;


// The size of the statistics without the cap has the ten core counts, and with the cap it has the one counter of the cap more. The size of the
// broker itself is the same apart from that counter, since the pool is the same and the cap adds no field to it.
static_assert(sizeof(void*) != 8U || sizeof(UncappedBroker::Statistics) == 10U * sizeof(uint32),
	"MQTT: a broker without the per-client cap must keep the ten core counts and no cap counter");
static_assert(sizeof(void*) != 8U || sizeof(CapBroker::Statistics) == 11U * sizeof(uint32),
	"MQTT: a broker with the per-client cap has the one cap counter more");


// Every transport of the listener reads the fake clock.
static void AttachClock(CapListener& listener) {
	listener.clockMs = &capNowMs;
	for (FakeTransport& transport : listener.connections) {
		transport.clockMs = &capNowMs;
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


// A CONNECT with the connect flags given (MQTT 3.1.1 section 3.1.2.4: Clean Session at bit 1) and a Keep Alive of 60 seconds.
static std::vector<uint8> Connect(std::string_view identifier, uint8 connectFlags) {
	std::vector<uint8> body = Bytes({ 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, connectFlags, 0x00U, 0x3CU, 0x00U, static_cast<uint8>(identifier.size()) });
	body.insert(body.end(), identifier.begin(), identifier.end());
	return Concat(Bytes({ 0x10U, static_cast<uint8>(body.size()) }), body);
}


// A CONNECT with Clean Session 0, which keeps its session (section 3.1.2.4).
static std::vector<uint8> ConnectCleanZero(std::string_view identifier) {
	return Connect(identifier, 0x00U);
}


// A CONNECT with Clean Session 1 (flags 0x02), which keeps no session.
static std::vector<uint8> ConnectCleanOne(std::string_view identifier) {
	return Connect(identifier, 0x02U);
}


// A CONNACK with the Session Present flag and the return code given (MQTT 3.1.1 section 3.2).
static std::vector<uint8> Connack(bool sessionPresent, uint8 code) {
	return Bytes({ 0x20U, 0x02U, static_cast<uint8>(sessionPresent ? 0x01U : 0x00U), code });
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


// An UNSUBSCRIBE of the filters (MQTT 3.1.1 section 3.10).
static std::vector<uint8> Unsubscribe(uint16 identifier, std::initializer_list<std::string_view> filters) {
	std::vector<uint8> body = Bytes({ static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
	for (std::string_view filter : filters) {
		body.push_back(static_cast<uint8>(filter.size() >> 8U));
		body.push_back(static_cast<uint8>(filter.size() & 0xFFU));
		body.insert(body.end(), filter.begin(), filter.end());
	}

	return Concat(Bytes({ 0xA2U, static_cast<uint8>(body.size()) }), body);
}


// An UNSUBACK with the packet identifier (MQTT 3.1.1 section 3.11).
static std::vector<uint8> Unsuback(uint16 identifier) {
	return Bytes({ 0xB0U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
}


// A DISCONNECT (MQTT 3.1.1 section 3.14). It closes the connection without a will.
static std::vector<uint8> Disconnect() {
	return Bytes({ 0xE0U, 0x00U });
}


// Queues the CONNECT of a client. Its connection is the next one that the listener hands out, and its index is returned.
static std::size_t ConnectClient(CapListener& listener, const std::vector<uint8>& connect) {
	std::size_t index = listener.offeredCount;
	listener.Offer();
	listener.connections[index].Queue(connect);
	return index;
}


// Queues bytes on the connection of a client.
static void Queue(CapListener& listener, std::size_t index, const std::vector<uint8>& bytes) {
	listener.connections[index].Queue(bytes);
}


// Serves the broker until the queued bytes are handled. The idle wait moves the clock, so the pass ends.
template <typename BrokerType>
static void Serve(BrokerType& broker) {
	VHAL_CHECK_EQ(broker.Poll(50U), ResultStatus::ok);
}


// The Topic Filters of a stored session, in the order of the store.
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


// Stores a session of the identifier with the filters given, at QoS 0, as an application would before a CONNECT.
template <typename BrokerType>
static void StoreSession(BrokerType& broker, std::string_view identifier, std::initializer_list<std::string_view> filters) {
	Result<std::size_t> created = broker.GetSessionStore().Create(identifier);
	VHAL_CHECK(!created.IsErr());
	for (std::string_view filter : filters) {
		VHAL_CHECK(broker.GetSessionStore().AddSubscription(created.Value(), filter, Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	}
}


// SUBSCRIBE of three filters for one client at the cap of two: the first two are granted, and the third gets 0x80 for its cap (MQTT-3.8.4-5).
static void TestFilterOverTheCapGetsFailureAndTheOthersAreGranted() {
	capNowMs = 0U;
	CapListener listener;
	AttachClock(listener);
	CapBroker broker(listener);

	std::size_t client = ConnectClient(listener, ConnectCleanOne("a"));
	Serve(broker);
	Queue(listener, client, Subscribe(1U, { "a/1", "a/2", "a/3" }));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[client].written, Concat(Connack(false, 0x00U), Suback(1U, { 0x00U, 0x00U, 0x80U }))));
	const CapBroker::Statistics statistics = broker.GetStatistics();
	VHAL_CHECK_EQ(statistics.subscribeCapRefusals, 1U);
	VHAL_CHECK_EQ(statistics.subscribeRefusals, 0U);
}


// A filter identical to one the client holds replaces it at the cap, so it is granted and does not count again (MQTT-3.8.4-3). A new filter still gets
// 0x80 after it.
static void TestIdenticalFilterReplacesAtTheCap() {
	capNowMs = 0U;
	CapListener listener;
	AttachClock(listener);
	CapBroker broker(listener);

	std::size_t client = ConnectClient(listener, ConnectCleanOne("a"));
	Serve(broker);
	Queue(listener, client, Subscribe(1U, { "a/1", "a/2" }));
	Serve(broker);
	Queue(listener, client, Subscribe(2U, { "a/1" }));
	Serve(broker);
	Queue(listener, client, Subscribe(3U, { "a/3" }));
	Serve(broker);

	std::vector<uint8> expected = Concat(Connack(false, 0x00U), Suback(1U, { 0x00U, 0x00U }));
	expected = Concat(expected, Suback(2U, { 0x00U }));
	expected = Concat(expected, Suback(3U, { 0x80U }));
	VHAL_CHECK(SameBytes(listener.connections[client].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().subscribeCapRefusals, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().subscribeRefusals, 0U);
}


// An UNSUBSCRIBE frees an entry of the client, so a filter that was refused at the cap is granted after it.
static void TestUnsubscribeFreesRoomUnderTheCap() {
	capNowMs = 0U;
	CapListener listener;
	AttachClock(listener);
	CapBroker broker(listener);

	std::size_t client = ConnectClient(listener, ConnectCleanOne("a"));
	Serve(broker);
	Queue(listener, client, Subscribe(1U, { "a/1", "a/2" }));
	Serve(broker);
	Queue(listener, client, Subscribe(2U, { "a/3" }));
	Serve(broker);
	Queue(listener, client, Unsubscribe(3U, { "a/1" }));
	Serve(broker);
	Queue(listener, client, Subscribe(4U, { "a/3" }));
	Serve(broker);

	std::vector<uint8> expected = Concat(Connack(false, 0x00U), Suback(1U, { 0x00U, 0x00U }));
	expected = Concat(expected, Suback(2U, { 0x80U }));
	expected = Concat(expected, Unsuback(3U));
	expected = Concat(expected, Suback(4U, { 0x00U }));
	VHAL_CHECK(SameBytes(listener.connections[client].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().subscribeCapRefusals, 1U);
}


// Each client reaches its own cap. The cap is per client, so a client at its cap does not stop another client that has room in the pool.
static void TestEachClientReachesItsOwnCapIndependently() {
	capNowMs = 0U;
	CapListener listener;
	AttachClock(listener);
	CapBroker broker(listener);

	std::size_t first = ConnectClient(listener, ConnectCleanOne("a"));
	std::size_t second = ConnectClient(listener, ConnectCleanOne("b"));
	Serve(broker);
	Queue(listener, first, Subscribe(1U, { "a/1", "a/2", "a/3" }));
	Serve(broker);
	Queue(listener, second, Subscribe(1U, { "b/1", "b/2", "b/3" }));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[first].written, Concat(Connack(false, 0x00U), Suback(1U, { 0x00U, 0x00U, 0x80U }))));
	VHAL_CHECK(SameBytes(listener.connections[second].written, Concat(Connack(false, 0x00U), Suback(1U, { 0x00U, 0x00U, 0x80U }))));
	VHAL_CHECK_EQ(broker.GetStatistics().subscribeCapRefusals, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().subscribeRefusals, 0U);
}


// The attack of the review, bounded by the cap. Client a takes its two entries and stays at the cap. Clients b and c take theirs too, and the pool is
// then at six of eight. A Clean Session 0 client d, which had two filters stored, resumes them: the pool has room for its two, so Session Present is 1.
// Client b asks for one more and gets 0x80 for its cap, not for a full pool.
static void TestOneClientAtItsCapDoesNotFailAnotherSubscribeOrRestore() {
	capNowMs = 0U;
	CapListener listener;
	AttachClock(listener);
	CapStoreBroker broker(listener);

	std::size_t stored = ConnectClient(listener, ConnectCleanZero("d"));
	Serve(broker);
	Queue(listener, stored, Subscribe(1U, { "d/1", "d/2" }));
	Serve(broker);
	Queue(listener, stored, Disconnect());
	Serve(broker);

	std::size_t attacker = ConnectClient(listener, ConnectCleanOne("a"));
	Serve(broker);
	Queue(listener, attacker, Subscribe(1U, { "a/1", "a/2" }));
	Serve(broker);

	std::size_t second = ConnectClient(listener, ConnectCleanOne("b"));
	Serve(broker);
	Queue(listener, second, Subscribe(1U, { "b/1", "b/2", "b/3" }));
	Serve(broker);

	std::size_t third = ConnectClient(listener, ConnectCleanOne("c"));
	Serve(broker);
	Queue(listener, third, Subscribe(1U, { "c/1", "c/2" }));
	Serve(broker);

	std::size_t resumed = ConnectClient(listener, ConnectCleanZero("d"));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[attacker].written, Concat(Connack(false, 0x00U), Suback(1U, { 0x00U, 0x00U }))));
	VHAL_CHECK(SameBytes(listener.connections[second].written, Concat(Connack(false, 0x00U), Suback(1U, { 0x00U, 0x00U, 0x80U }))));
	VHAL_CHECK(SameBytes(listener.connections[third].written, Concat(Connack(false, 0x00U), Suback(1U, { 0x00U, 0x00U }))));
	VHAL_CHECK(SameBytes(listener.connections[resumed].written, Connack(true, 0x00U)));
	const CapStoreBroker::Statistics statistics = broker.GetStatistics();
	VHAL_CHECK_EQ(statistics.subscribeCapRefusals, 1U);
	VHAL_CHECK_EQ(statistics.subscribeRefusals, 0U);
	VHAL_CHECK_EQ(statistics.sessionsRefused, 0U);
	VHAL_CHECK_EQ(statistics.sessionsResumed, 1U);
}


// A stored session with three filters is more than the cap of two. The restore fails as for a full pool: CONNACK 0x03, the connection is closed, the
// session is kept intact with its three filters, and it is counted in sessionsRefused, not in subscribeCapRefusals.
static void TestStoredSessionOverTheCapIsRefusedAndKept() {
	capNowMs = 0U;
	CapListener listener;
	AttachClock(listener);
	CapStoreBroker broker(listener);

	StoreSession(broker, "big", { "s/1", "s/2", "s/3" });

	std::size_t refused = ConnectClient(listener, ConnectCleanZero("big"));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[refused].written, Connack(false, 0x03U)));
	VHAL_CHECK(!listener.connections[refused].IsOpen());
	VHAL_CHECK(StoredFilters(broker, "big").size() == 3U);
	const CapStoreBroker::Statistics statistics = broker.GetStatistics();
	VHAL_CHECK_EQ(statistics.sessionsRefused, 1U);
	VHAL_CHECK_EQ(statistics.refused, 1U);
	VHAL_CHECK_EQ(statistics.subscribeCapRefusals, 0U);
}


// A stored session within the cap resumes, and its two entries count against the cap of the slot: the client's own third filter gets 0x80.
static void TestStoredSessionWithinTheCapCountsItsEntries() {
	capNowMs = 0U;
	CapListener listener;
	AttachClock(listener);
	CapStoreBroker broker(listener);

	StoreSession(broker, "small", { "s/1", "s/2" });

	std::size_t client = ConnectClient(listener, ConnectCleanZero("small"));
	Serve(broker);
	Queue(listener, client, Subscribe(1U, { "s/3" }));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[client].written, Concat(Connack(true, 0x00U), Suback(1U, { 0x80U }))));
	VHAL_CHECK_EQ(broker.GetStatistics().sessionsResumed, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().subscribeCapRefusals, 1U);
}


// Without the cap a client takes every entry of the pool it can reach, and no cap refusal is counted.
static void TestWithoutTheCapTheThirdFilterIsGranted() {
	capNowMs = 0U;
	CapListener listener;
	AttachClock(listener);
	UncappedBroker broker(listener);

	std::size_t client = ConnectClient(listener, ConnectCleanOne("a"));
	Serve(broker);
	Queue(listener, client, Subscribe(1U, { "a/1", "a/2", "a/3" }));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[client].written, Concat(Connack(false, 0x00U), Suback(1U, { 0x00U, 0x00U, 0x00U }))));
	VHAL_CHECK_EQ(broker.GetStatistics().subscribeRefusals, 0U);
}


int main() {
	TestFilterOverTheCapGetsFailureAndTheOthersAreGranted();
	TestIdenticalFilterReplacesAtTheCap();
	TestUnsubscribeFreesRoomUnderTheCap();
	TestEachClientReachesItsOwnCapIndependently();
	TestOneClientAtItsCapDoesNotFailAnotherSubscribeOrRestore();
	TestStoredSessionOverTheCapIsRefusedAndKept();
	TestStoredSessionWithinTheCapCountsItsEntries();
	TestWithoutTheCapTheThirdFilterIsGranted();
	return VhalCheck::Finish("TestBrokerSubscriptionCap");
}
