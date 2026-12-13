// The EBDB session store of the broker (EbdbBrokerSessionStore.h) over an EBDB database on the fault-injecting file system, and the broker over FakeListener.
// The concept at compile time. Every change is persisted: after each one, a second store on the same database, loaded, holds the same sessions, the same
// subscriptions, the same held identifiers, the same messages in their order and the same last-seen times. A reboot resumes a Clean Session 0 client: its
// subscription is restored without a new SUBSCRIBE, and its queued messages are sent in their order with Session Present 1. A QoS 2 message that waits for
// its PUBCOMP comes back as a PUBREL with the same identifier. A failed write returns its error and leaves RAM as it was, or sets the persistence status
// for a void member. A key over the database's limit, and a message over its value limit, get outOfRange before anything is written.
#include "FakeListener.h"
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/BrokerSessionStore.h>
#include <Protocols/Network/Mqtt/EbdbBrokerSessionStore.h>
#include <Protocols/Network/Mqtt/EbdbRetainedStore.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Utilities/Database/Ebdb/Config.h>
#include <Utilities/Database/Ebdb/Database.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include "FaultInjectingFileSystem.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>


// The store of the tests: four sessions, four subscriptions of up to 32 bytes, four held identifiers, identifiers of up to 23 bytes, four messages of
// up to 64 bytes together per session, and the last-seen times.
using EbdbStore = Mqtt::EbdbBrokerSessionStore<4U, 4U, 32U, 4U, 23U, 4U, 64U, true>;
using TestFileSystem = Ebdb::Test::FaultInjectingFileSystem;


static_assert(Mqtt::BrokerSessionStore<EbdbStore>, "EbdbBrokerSessionStore must satisfy Mqtt::BrokerSessionStore");
static_assert(EbdbStore::keepsSession, "EbdbBrokerSessionStore keeps the sessions across a reboot");
static_assert(EbdbStore::keepsLastSeen, "EbdbBrokerSessionStore keeps the last-seen times");
static_assert(EbdbStore::keyBufferBytes == 2U + 23U + 32U, "the key buffer is the type, the length, the identifier and the longest filter");
static_assert(EbdbStore::maximumRecordBytes == 7U + 64U, "the record is 7 bytes of header and the bytes of the messages");


static uint32 brokerNowMs = 0U;


static uint32 BrokerNowMs() {
	return brokerNowMs;
}


using BrokerListener = FakeListener<8U>;


// The broker of the reboot tests: a window of four in-flight messages, and the store.
using EbdbBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<BrokerListener>()
		.Clock<&BrokerNowMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.SessionStore<EbdbStore>();
}>;


// The database geometry of the tests: small pages, 16-byte keys, 80-byte inline values and 1200-byte values. A record of the store (71 bytes at most) is
// then an overflow value when it is long, so the overflow path is covered too.
static Ebdb::Config TestConfig() {
	Ebdb::Config config;
	config.segmentStore.pageSize = 512U;
	config.segmentStore.segmentSize = 512U * 64U;
	config.frameCount = 32U;
	config.maximumKeyBytes = 16U;
	config.maximumInlineValueBytes = 80U;
	config.maximumValueBytes = 1200U;
	config.maximumSegments = 16U;
	return config;
}


// The identifier of the store's database, and the name of the store's tree.
static constexpr uint64 TestStoreIdentity = 0x2345U;
static constexpr std::string_view TestTreeName = "broker";


// The store on the test tree, loaded. The workspace must outlive it.
static EbdbStore LoadedStore(Ebdb::Database& database, std::span<uint8> workspace) {
	EbdbStore store(database, TestTreeName, workspace);
	VHAL_CHECK_EQ(store.Load(), ResultStatus::ok);
	return store;
}


// One subscription as a visit of ForEachSubscription saw it.
struct Granted {
	std::string filter;
	Mqtt::QualityOfService quality;
};


static std::vector<Granted> SubscriptionsOf(const EbdbStore& store, std::size_t session) {
	std::vector<Granted> visited;
	store.ForEachSubscription(session, [&visited](std::string_view filter, Mqtt::QualityOfService granted) {
		visited.push_back(Granted{ std::string(filter), granted });
	});
	std::ranges::sort(visited, [](const Granted& left, const Granted& right) {
		return left.filter < right.filter;
	});
	return visited;
}


static std::vector<uint16> InboundOf(const EbdbStore& store, std::size_t session) {
	std::vector<uint16> held;
	store.ForEachInbound(session, [&held](uint16 packetIdentifier) {
		held.push_back(packetIdentifier);
	});
	std::ranges::sort(held);
	return held;
}


// True when the two stores hold the same sessions (by Client Identifier), with the same subscriptions, held identifiers, messages in their order and
// last-seen times. The subscriptions and the held identifiers are compared as sets, and the handles are not compared: the handles are the mirror's.
static bool SameStores(const EbdbStore& live, const EbdbStore& loaded) {
	std::vector<std::string> identifiers;
	live.ForEachSession([&identifiers](std::size_t, std::string_view identifier) {
		identifiers.push_back(std::string(identifier));
	});
	std::size_t loadedCount = 0U;
	loaded.ForEachSession([&loadedCount](std::size_t, std::string_view) {
		loadedCount++;
	});
	if (identifiers.size() != loadedCount) {
		return false;
	}

	for (const std::string& identifier : identifiers) {
		std::optional<std::size_t> liveSession = live.Find(identifier);
		std::optional<std::size_t> loadedSession = loaded.Find(identifier);
		if (!liveSession.has_value() || !loadedSession.has_value()) {
			return false;
		}

		const std::vector<Granted> liveGrants = SubscriptionsOf(live, *liveSession);
		const std::vector<Granted> loadedGrants = SubscriptionsOf(loaded, *loadedSession);
		if (liveGrants.size() != loadedGrants.size()) {
			return false;
		}

		for (std::size_t index = 0U; index < liveGrants.size(); index++) {
			if (liveGrants[index].filter != loadedGrants[index].filter || liveGrants[index].quality != loadedGrants[index].quality) {
				return false;
			}
		}

		if (InboundOf(live, *liveSession) != InboundOf(loaded, *loadedSession)) {
			return false;
		}

		if (live.GetLastSeen(*liveSession) != loaded.GetLastSeen(*loadedSession)) {
			return false;
		}

		const std::size_t count = live.GetMessageCount(*liveSession);
		if (count != loaded.GetMessageCount(*loadedSession)) {
			return false;
		}

		for (std::size_t position = 0U; position < count; position++) {
			const Mqtt::BrokerMessage liveMessage = live.GetMessage(*liveSession, position);
			const Mqtt::BrokerMessage loadedMessage = loaded.GetMessage(*loadedSession, position);
			if (liveMessage.packetIdentifier != loadedMessage.packetIdentifier || liveMessage.quality != loadedMessage.quality ||
				liveMessage.state != loadedMessage.state || liveMessage.retain != loadedMessage.retain || liveMessage.topic != loadedMessage.topic ||
				!std::ranges::equal(liveMessage.payload, loadedMessage.payload)) {
				return false;
			}
		}
	}

	return true;
}


// Loads a second store on the same database and compares it with the live one. The second store is destroyed when the call returns.
static bool ReloadMatches(Ebdb::Database& database, std::span<uint8> workspace, const EbdbStore& live) {
	EbdbStore reloaded = LoadedStore(database, workspace);
	return SameStores(live, reloaded);
}


// A message of the store, with its topic and payload, which must outlive the call that takes the message.
static Mqtt::BrokerMessage MessageOf(Mqtt::QualityOfService quality, bool retain, std::string_view topic, std::span<const uint8> payload) {
	Mqtt::BrokerMessage message;
	message.quality = quality;
	message.retain = retain;
	message.topic = topic;
	message.payload = payload;
	return message;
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


static std::vector<uint8> Pubrec(uint16 identifier) {
	return Bytes({ 0x50U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
}


static std::vector<uint8> Pubrel(uint16 identifier) {
	return Bytes({ 0x62U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
}


static std::vector<uint8> Disconnect() {
	return Bytes({ 0xE0U, 0x00U });
}


// Every transport of the listener reads the fake clock.
static void AttachClock(BrokerListener& listener) {
	listener.clockMs = &brokerNowMs;
	for (FakeTransport& transport : listener.connections) {
		transport.clockMs = &brokerNowMs;
	}
}


// Queues the CONNECT of a client. Its connection is the next one that the listener hands out, and its index is returned.
static std::size_t ConnectClient(BrokerListener& listener, const std::vector<uint8>& connect) {
	std::size_t index = listener.offeredCount;
	listener.Offer();
	listener.connections[index].Queue(connect);
	return index;
}


static void Queue(BrokerListener& listener, std::size_t index, const std::vector<uint8>& bytes) {
	listener.connections[index].Queue(bytes);
}


// Serves the broker until the queued bytes are handled.
template <typename BrokerType>
static void Serve(BrokerType& broker) {
	VHAL_CHECK_EQ(broker.Poll(50U), ResultStatus::ok);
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


// Every change is persisted: after each one, a second store on the same database, loaded, holds the same sessions, subscriptions, held identifiers,
// messages in their order and last-seen times.
static void TestEveryChangePersists() {
	brokerNowMs = 0U;
	TestFileSystem fileSystem(31U);
	Ebdb::Config config = TestConfig();
	std::vector<uint8> arena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> created = Ebdb::Database::Create(fileSystem, "", config, TestStoreIdentity, arena);
	VHAL_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	Ebdb::Database& database = created.Value();
	std::vector<uint8> workspace(database.CursorWorkspaceBytes());
	EbdbStore store = LoadedStore(database, workspace);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), ResultStatus::ok);

	Result<std::size_t> abc = store.Create("abc");
	VHAL_CHECK(abc.IsOk());
	VHAL_CHECK(ReloadMatches(database, workspace, store));
	const std::size_t session = abc.Value();

	VHAL_CHECK_EQ(store.AddSubscription(session, "a/b", Mqtt::QualityOfService::AtLeastOnce), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));
	VHAL_CHECK_EQ(store.AddSubscription(session, "c/d", Mqtt::QualityOfService::ExactlyOnce), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));
	VHAL_CHECK_EQ(store.AddSubscription(session, "a/b", Mqtt::QualityOfService::ExactlyOnce), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));
	store.RemoveSubscription(session, "c/d");
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	VHAL_CHECK_EQ(store.HoldInbound(session, 7U), ResultStatus::ok);
	VHAL_CHECK_EQ(store.HoldInbound(session, 9U), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));
	store.ReleaseInbound(session, 7U);
	VHAL_CHECK(!store.IsInboundHeld(session, 7U));
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	const std::array<uint8, 3> payloadOne = { 1U, 2U, 3U };
	const std::array<uint8, 0> noPayload = {};
	VHAL_CHECK_EQ(store.AddMessage(session, MessageOf(Mqtt::QualityOfService::AtLeastOnce, false, "t/1", payloadOne)), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));
	VHAL_CHECK_EQ(store.AddMessage(session, MessageOf(Mqtt::QualityOfService::ExactlyOnce, true, "t/2", noPayload)), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));
	VHAL_CHECK_EQ(store.AddMessage(session, MessageOf(Mqtt::QualityOfService::AtLeastOnce, false, "t/3", payloadOne)), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	VHAL_CHECK_EQ(store.MarkMessageSent(session, 0U, 5U, Mqtt::BrokerMessageState::awaitingAcknowledge), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));
	VHAL_CHECK_EQ(store.MarkMessageSent(session, 1U, 6U, Mqtt::BrokerMessageState::awaitingReceived), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));
	store.SetMessageState(session, 6U, Mqtt::BrokerMessageState::awaitingComplete);
	VHAL_CHECK(store.GetMessageState(session, 6U) == Mqtt::BrokerMessageState::awaitingComplete);
	VHAL_CHECK(ReloadMatches(database, workspace, store));
	store.RemoveMessage(session, 5U);
	VHAL_CHECK_EQ(store.GetMessageCount(session), 2U);
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	store.SetLastSeen(session, 1234U);
	VHAL_CHECK_EQ(store.GetLastSeen(session), 1234U);
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	// A second session, which the discard of the first one must leave alone.
	Result<std::size_t> other = store.Create("xyz");
	VHAL_CHECK(other.IsOk());
	VHAL_CHECK_EQ(store.AddSubscription(other.Value(), "x", Mqtt::QualityOfService::AtMostOnce), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));
	store.Discard(session);
	VHAL_CHECK(store.Find("abc") == std::nullopt);
	VHAL_CHECK(ReloadMatches(database, workspace, store));
	EbdbStore reloaded = LoadedStore(database, workspace);
	VHAL_CHECK(reloaded.Find("abc") == std::nullopt);
	VHAL_CHECK(reloaded.Find("xyz").has_value());
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), ResultStatus::ok);
}


// Nothing is written before Load: every change is refused with noInit, and the tree is not created.
static void TestNothingIsWrittenBeforeLoad() {
	TestFileSystem fileSystem(32U);
	Ebdb::Config config = TestConfig();
	std::vector<uint8> arena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> created = Ebdb::Database::Create(fileSystem, "", config, TestStoreIdentity, arena);
	VHAL_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	Ebdb::Database& database = created.Value();
	std::vector<uint8> workspace(database.CursorWorkspaceBytes());
	EbdbStore store(database, TestTreeName, workspace);
	const std::array<uint8, 1> payload = { 1U };
	Result<std::size_t> refused = store.Create("abc");
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK_EQ(refused.Error(), ResultStatus::noInit);
	VHAL_CHECK_EQ(store.AddSubscription(0U, "a", Mqtt::QualityOfService::AtLeastOnce), ResultStatus::noInit);
	VHAL_CHECK_EQ(store.HoldInbound(0U, 1U), ResultStatus::noInit);
	VHAL_CHECK_EQ(store.AddMessage(0U, MessageOf(Mqtt::QualityOfService::AtLeastOnce, false, "a/b", payload)), ResultStatus::noInit);
	store.SetLastSeen(0U, 5U);
	VHAL_CHECK_EQ(store.GetMessageCount(0U), 0U);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), ResultStatus::noInit);

	const Result<Ebdb::TreeId> found = database.FindTree(TestTreeName);
	VHAL_CHECK(!found.IsOk() && found.Error() == ResultStatus::notFound);

	VHAL_CHECK_EQ(store.Load(), ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), ResultStatus::ok);
	VHAL_CHECK(store.Create("abc").IsOk());
}


// A Clean Session 0 subscriber with a subscription granted 1 disconnects, and a publisher sends two QoS 1 messages, which are queued. The database is
// closed and opened again, and a new store is loaded and a new broker is built on it. The subscriber reconnects with Clean Session 0: Session Present 1,
// then the two PUBLISH packets in their order with fresh identifiers, and no SUBSCRIBE. A message sent after that reaches it at its granted QoS.
static void TestRebootResumesTheSubscriptionAndTheQueue() {
	brokerNowMs = 0U;
	TestFileSystem fileSystem(33U);
	Ebdb::Config config = TestConfig();
	std::vector<uint8> workspace(2U * config.maximumKeyBytes);

	std::vector<uint8> firstArena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> created = Ebdb::Database::Create(fileSystem, "", config, TestStoreIdentity, firstArena);
	VHAL_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	{
		Ebdb::Database& database = created.Value();
		BrokerListener listener;
		AttachClock(listener);
		EbdbBroker broker(listener, LoadedStore(database, workspace));

		std::size_t subscriber = ConnectClient(listener, ConnectCleanZero("sub"));
		Serve(broker);
		Queue(listener, subscriber, Subscribe(1U, { { "t", 1U } }));
		Serve(broker);
		Queue(listener, subscriber, Disconnect());
		Serve(broker);

		std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
		Serve(broker);
		Queue(listener, publisher, PublishBytes(0x02U, "t", 1U, "a"));
		Serve(broker);
		Queue(listener, publisher, PublishBytes(0x02U, "t", 2U, "b"));
		Serve(broker);
		VHAL_CHECK_EQ(MessageCount(broker, "sub"), 2U);
		VHAL_CHECK_EQ(broker.GetSessionStore().GetPersistenceStatus(), ResultStatus::ok);
	}

	// The reboot: the database is closed, and it is opened again on the same files with a new arena.
	VHAL_CHECK_EQ(created.Value().Close(), ResultStatus::ok);
	std::vector<uint8> rebootArena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> reopened = Ebdb::Database::Open(fileSystem, "", config, rebootArena);
	VHAL_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}

	Ebdb::Database& database = reopened.Value();
	BrokerListener listener;
	AttachClock(listener);
	EbdbBroker broker(listener, LoadedStore(database, workspace));
	VHAL_CHECK_EQ(MessageCount(broker, "sub"), 2U);

	std::size_t subscriber = ConnectClient(listener, ConnectCleanZero("sub"));
	Serve(broker);
	const std::vector<uint8> resumed = Concat(Connack(true, 0x00U), Concat(PublishBytes(0x02U, "t", 1U, "a"), PublishBytes(0x02U, "t", 2U, "b")));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, resumed));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDelivered, 2U);

	// The subscription is back: a QoS 0 message from another publisher reaches the resumed connection, with no identifier, as a QoS 0 PUBLISH.
	std::size_t second = ConnectClient(listener, ConnectCleanOne("pub2"));
	Serve(broker);
	Queue(listener, second, PublishBytes(0x00U, "t", 0U, "c"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(resumed, PublishBytes(0x00U, "t", 0U, "c"))));
}


// A QoS 2 message whose PUBREC came, and whose PUBCOMP did not, is kept as awaitingComplete. After a reboot and a Clean Session 0 reconnect, the broker sends
// a PUBREL with the same identifier, and no PUBLISH, since the subscriber has its PUBREC.
static void TestRebootResendsAPubrelForAQoSTwoMessageThatWaitsForPubcomp() {
	brokerNowMs = 0U;
	TestFileSystem fileSystem(34U);
	Ebdb::Config config = TestConfig();
	std::vector<uint8> workspace(2U * config.maximumKeyBytes);

	std::vector<uint8> firstArena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> created = Ebdb::Database::Create(fileSystem, "", config, TestStoreIdentity, firstArena);
	VHAL_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	{
		Ebdb::Database& database = created.Value();
		BrokerListener listener;
		AttachClock(listener);
		EbdbBroker broker(listener, LoadedStore(database, workspace));

		std::size_t subscriber = ConnectClient(listener, ConnectCleanZero("q"));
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
		VHAL_CHECK(broker.GetSessionStore().GetMessageState(*broker.GetSessionStore().Find("q"), 1U) ==
			Mqtt::BrokerMessageState::awaitingComplete);

		Queue(listener, subscriber, Disconnect());
		Serve(broker);
	}

	VHAL_CHECK_EQ(created.Value().Close(), ResultStatus::ok);
	std::vector<uint8> rebootArena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> reopened = Ebdb::Database::Open(fileSystem, "", config, rebootArena);
	VHAL_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}

	BrokerListener listener;
	AttachClock(listener);
	EbdbBroker broker(listener, LoadedStore(reopened.Value(), workspace));
	std::size_t again = ConnectClient(listener, ConnectCleanZero("q"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[again].written, Concat(Connack(true, 0x00U), Pubrel(1U))));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesResent, 0U);
	VHAL_CHECK_EQ(MessageCount(broker, "q"), 1U);
}


// A create whose write fails returns the error, and leaves no session in RAM. The persistence status is set.
static void TestFailedCreateLeavesNoSession() {
	TestFileSystem fileSystem(35U);
	Ebdb::Config config = TestConfig();
	std::vector<uint8> arena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> created = Ebdb::Database::Create(fileSystem, "", config, TestStoreIdentity, arena);
	VHAL_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	Ebdb::Database& database = created.Value();
	std::vector<uint8> workspace(database.CursorWorkspaceBytes());
	EbdbStore store = LoadedStore(database, workspace);
	fileSystem.CutPowerNow();
	Result<std::size_t> failed = store.Create("abc");
	VHAL_CHECK(failed.IsErr());
	VHAL_CHECK(store.Find("abc") == std::nullopt);
	std::size_t sessions = 0U;
	store.ForEachSession([&sessions](std::size_t, std::string_view) {
		sessions++;
	});
	VHAL_CHECK_EQ(sessions, 0U);
	VHAL_CHECK(store.GetPersistenceStatus() != ResultStatus::ok);
}


// A message add whose write fails returns the error, and RAM stays as it was: the count, the order and the bytes of the messages. After a reboot the
// database holds the message of the earlier, successful write only.
static void TestFailedMessageAddLeavesRamUnchanged() {
	TestFileSystem fileSystem(36U);
	Ebdb::Config config = TestConfig();
	std::vector<uint8> arena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> created = Ebdb::Database::Create(fileSystem, "", config, TestStoreIdentity, arena);
	VHAL_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	Ebdb::Database& database = created.Value();
	std::vector<uint8> workspace(database.CursorWorkspaceBytes());
	EbdbStore store = LoadedStore(database, workspace);
	Result<std::size_t> abc = store.Create("abc");
	VHAL_CHECK(abc.IsOk());
	const std::array<uint8, 2> payload = { 1U, 2U };
	VHAL_CHECK_EQ(store.AddMessage(abc.Value(), MessageOf(Mqtt::QualityOfService::AtLeastOnce, false, "a/b", payload)), ResultStatus::ok);

	fileSystem.CutPowerNow();
	const std::array<uint8, 2> otherPayload = { 3U, 4U };
	const ResultStatus status = store.AddMessage(abc.Value(), MessageOf(Mqtt::QualityOfService::AtLeastOnce, false, "c/d", otherPayload));
	VHAL_CHECK(status != ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), status);
	VHAL_CHECK_EQ(store.GetMessageCount(abc.Value()), 1U);
	VHAL_CHECK(store.GetMessage(abc.Value(), 0U).topic == "a/b");
	VHAL_CHECK(std::ranges::equal(store.GetMessage(abc.Value(), 0U).payload, payload));

	database.Close();
	fileSystem.RestorePower();
	std::vector<uint8> rebootArena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> reopened = Ebdb::Database::Open(fileSystem, "", config, rebootArena);
	VHAL_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}

	EbdbStore loaded = LoadedStore(reopened.Value(), workspace);
	std::optional<std::size_t> session = loaded.Find("abc");
	VHAL_CHECK(session.has_value());
	VHAL_CHECK_EQ(loaded.GetMessageCount(*session), 1U);
	VHAL_CHECK(loaded.GetMessage(*session, 0U).topic == "a/b");
}


// A state change whose write fails keeps the new state in RAM, and sets the persistence status, which keeps the first failure.
static void TestFailedStateChangeSetsThePersistenceStatus() {
	TestFileSystem fileSystem(37U);
	Ebdb::Config config = TestConfig();
	std::vector<uint8> arena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> created = Ebdb::Database::Create(fileSystem, "", config, TestStoreIdentity, arena);
	VHAL_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	Ebdb::Database& database = created.Value();
	std::vector<uint8> workspace(database.CursorWorkspaceBytes());
	EbdbStore store = LoadedStore(database, workspace);
	Result<std::size_t> abc = store.Create("abc");
	VHAL_CHECK(abc.IsOk());
	const std::array<uint8, 1> payload = { 1U };
	VHAL_CHECK_EQ(store.AddMessage(abc.Value(), MessageOf(Mqtt::QualityOfService::AtLeastOnce, false, "a/b", payload)), ResultStatus::ok);
	VHAL_CHECK_EQ(store.MarkMessageSent(abc.Value(), 0U, 5U, Mqtt::BrokerMessageState::awaitingAcknowledge), ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), ResultStatus::ok);

	fileSystem.CutPowerNow();
	store.SetMessageState(abc.Value(), 5U, Mqtt::BrokerMessageState::awaitingComplete);
	VHAL_CHECK(store.GetMessageState(abc.Value(), 5U) == Mqtt::BrokerMessageState::awaitingComplete);
	VHAL_CHECK(store.GetPersistenceStatus() != ResultStatus::ok);
	const ResultStatus first = store.GetPersistenceStatus();

	store.SetLastSeen(abc.Value(), 77U);
	VHAL_CHECK_EQ(store.GetLastSeen(abc.Value()), 77U);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), first);
}


// A key over the database's limit is refused with outOfRange before anything is written: an identifier plus a filter of 17 bytes against a limit of 16.
// A key of exactly the limit is accepted. An identifier of 24 bytes is outOfRange too, as the store holds 23.
static void TestKeyLimitIsOutOfRange() {
	TestFileSystem fileSystem(38U);
	Ebdb::Config config = TestConfig();
	std::vector<uint8> arena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> created = Ebdb::Database::Create(fileSystem, "", config, TestStoreIdentity, arena);
	VHAL_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	Ebdb::Database& database = created.Value();
	std::vector<uint8> workspace(database.CursorWorkspaceBytes());
	EbdbStore store = LoadedStore(database, workspace);
	Result<std::size_t> abc = store.Create("abc");
	VHAL_CHECK(abc.IsOk());

	VHAL_CHECK_EQ(store.AddSubscription(abc.Value(), "abcdefghijkl", Mqtt::QualityOfService::AtLeastOnce), ResultStatus::outOfRange);
	VHAL_CHECK(SubscriptionsOf(store, abc.Value()).empty());
	VHAL_CHECK_EQ(store.AddSubscription(abc.Value(), "abcdefghijk", Mqtt::QualityOfService::AtLeastOnce), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	const std::string longest(23U, 'x');
	const std::string tooLong(24U, 'y');
	VHAL_CHECK(store.Create(tooLong).IsErr());
	VHAL_CHECK(store.Create(longest).IsErr());
	VHAL_CHECK(store.Find(tooLong) == std::nullopt);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), ResultStatus::ok);
}


// A message whose record is longer than the database's value limit is outOfRange before anything is written. The store holds up to 200 bytes of topic and
// payload, and the database takes 120 bytes of value. A record is 7 bytes of header, the topic and the payload: with the topic "t" a payload of 112 bytes
// makes 120 and fits, and a payload of 113 bytes makes 121 and does not.
static void TestValueLimitIsOutOfRange() {
	using WideStore = Mqtt::EbdbBrokerSessionStore<2U, 2U, 32U, 2U, 23U, 4U, 200U, false>;
	TestFileSystem fileSystem(39U);
	Ebdb::Config config = TestConfig();
	config.maximumValueBytes = 120U;
	std::vector<uint8> arena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> created = Ebdb::Database::Create(fileSystem, "", config, TestStoreIdentity, arena);
	VHAL_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	Ebdb::Database& database = created.Value();
	std::vector<uint8> workspace(database.CursorWorkspaceBytes());
	WideStore store(database, TestTreeName, workspace);
	VHAL_CHECK_EQ(store.Load(), ResultStatus::ok);
	Result<std::size_t> abc = store.Create("abc");
	VHAL_CHECK(abc.IsOk());

	const std::vector<uint8> tooLongPayload(113U, 1U);
	const std::vector<uint8> fullPayload(112U, 2U);
	VHAL_CHECK_EQ(store.AddMessage(abc.Value(), MessageOf(Mqtt::QualityOfService::AtLeastOnce, false, "t", std::span<const uint8>(tooLongPayload))),
		ResultStatus::outOfRange);
	VHAL_CHECK_EQ(store.GetMessageCount(abc.Value()), 0U);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddMessage(abc.Value(), MessageOf(Mqtt::QualityOfService::AtLeastOnce, false, "t", std::span<const uint8>(fullPayload))),
		ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetMessageCount(abc.Value()), 1U);
}


// The reopen: a Clean Session 0 subscriber has its subscription, a QoS 2 message whose PUBREC came and whose PUBCOMP did not, and two QoS 1 messages
// queued while it is offline. The store and the broker go out of scope, the database is closed, and the first database goes out of scope before a
// second one is opened with Database::Open on the same file system. A new store is loaded and a new broker is built on it. The subscriber reconnects
// with Session Present 1 and gets a PUBREL for the QoS 2 message, then the two queued PUBLISH packets. A message published after the reconnect reaches
// it without a new SUBSCRIBE.
static void TestBrokerEbdbSessionStoreSurvivesAReopen() {
	brokerNowMs = 0U;
	TestFileSystem fileSystem(35U);
	Ebdb::Config config = TestConfig();
	std::vector<uint8> workspace(2U * config.maximumKeyBytes);

	std::vector<uint8> firstArena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> created = Ebdb::Database::Create(fileSystem, "", config, TestStoreIdentity, firstArena);
	VHAL_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	{
		Ebdb::Database& database = created.Value();
		BrokerListener listener;
		AttachClock(listener);
		EbdbBroker broker(listener, LoadedStore(database, workspace));

		std::size_t subscriber = ConnectClient(listener, ConnectCleanZero("sub"));
		Serve(broker);
		Queue(listener, subscriber, Subscribe(1U, { { "t", 2U } }));
		Serve(broker);
		std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
		Serve(broker);

		Queue(listener, publisher, PublishBytes(0x04U, "t", 9U, "pl"));
		Serve(broker);
		Queue(listener, subscriber, Pubrec(1U));
		Serve(broker);
		Queue(listener, subscriber, Disconnect());
		Serve(broker);

		Queue(listener, publisher, PublishBytes(0x02U, "t", 2U, "a"));
		Serve(broker);
		Queue(listener, publisher, PublishBytes(0x02U, "t", 3U, "b"));
		Serve(broker);
		VHAL_CHECK_EQ(MessageCount(broker, "sub"), 3U);
		VHAL_CHECK_EQ(broker.GetSessionStore().GetPersistenceStatus(), ResultStatus::ok);
	}

	VHAL_CHECK_EQ(created.Value().Close(), ResultStatus::ok);
	std::vector<uint8> rebootArena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> reopened = Ebdb::Database::Open(fileSystem, "", config, rebootArena);
	VHAL_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}

	Ebdb::Database& database = reopened.Value();
	BrokerListener listener;
	AttachClock(listener);
	EbdbBroker broker(listener, LoadedStore(database, workspace));
	VHAL_CHECK_EQ(MessageCount(broker, "sub"), 3U);

	std::size_t subscriber = ConnectClient(listener, ConnectCleanZero("sub"));
	Serve(broker);
	const std::vector<uint8> resumed = Concat(Connack(true, 0x00U),
		Concat(Pubrel(1U), Concat(PublishBytes(0x02U, "t", 2U, "a"), PublishBytes(0x02U, "t", 3U, "b"))));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, resumed));

	std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub2"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x00U, "t", 0U, "c"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(resumed, PublishBytes(0x00U, "t", 0U, "c"))));
}


// The broker with both EBDB stores: the retained store and the session store, each on its own tree of one database.
using RetainedEbdbStore = Mqtt::EbdbRetainedStore<4U, 32U, 64U>;


using BothStoresBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<BrokerListener>()
		.Clock<&BrokerNowMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.Retained<RetainedEbdbStore>()
		.SessionStore<EbdbStore>();
}>;


static constexpr std::string_view RetainedTreeName = "retained";


// The retained store on the tree of its name, loaded. The workspace must outlive it.
static RetainedEbdbStore LoadedRetained(Ebdb::Database& database, std::span<uint8> workspace) {
	RetainedEbdbStore store(database, RetainedTreeName, workspace);
	VHAL_CHECK_EQ(store.Load(), ResultStatus::ok);
	return store;
}


// Both stores on one database: a retained message and a queued message are stored, and each store works. The database is closed and reopened, both
// stores are loaded, and a new broker is built on them. The retained message reaches a new subscriber, and the queued message reaches the session
// that was offline, with Session Present 1.
static void TestBrokerBothEbdbStoresSurviveAReopen() {
	brokerNowMs = 0U;
	TestFileSystem fileSystem(36U);
	Ebdb::Config config = TestConfig();
	config.maximumKeyBytes = 33U;

	std::vector<uint8> firstArena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> created = Ebdb::Database::Create(fileSystem, "", config, TestStoreIdentity, firstArena);
	VHAL_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	{
		Ebdb::Database& database = created.Value();
		std::vector<uint8> sessionWorkspace(database.CursorWorkspaceBytes());
		std::vector<uint8> retainedWorkspace(database.CursorWorkspaceBytes());
		BrokerListener listener;
		AttachClock(listener);
		BothStoresBroker broker(listener, LoadedRetained(database, retainedWorkspace), LoadedStore(database, sessionWorkspace));

		std::size_t subscriber = ConnectClient(listener, ConnectCleanZero("sub"));
		Serve(broker);
		Queue(listener, subscriber, Subscribe(1U, { { "t", 1U } }));
		Serve(broker);
		Queue(listener, subscriber, Disconnect());
		Serve(broker);

		std::size_t publisher = ConnectClient(listener, ConnectCleanOne("pub"));
		Serve(broker);
		Queue(listener, publisher, PublishBytes(0x03U, "r/x", 1U, "R"));
		Serve(broker);
		Queue(listener, publisher, PublishBytes(0x02U, "t", 2U, "a"));
		Serve(broker);
		VHAL_CHECK_EQ(broker.GetRetainedStore().GetCount(), static_cast<std::size_t>(1U));
		VHAL_CHECK_EQ(MessageCount(broker, "sub"), 1U);
		VHAL_CHECK_EQ(broker.GetRetainedStore().GetPersistenceStatus(), ResultStatus::ok);
		VHAL_CHECK_EQ(broker.GetSessionStore().GetPersistenceStatus(), ResultStatus::ok);

		std::size_t watch = ConnectClient(listener, ConnectCleanOne("watch"));
		Serve(broker);
		Queue(listener, watch, Subscribe(3U, { { "r/#", 1U } }));
		Serve(broker);
		VHAL_CHECK(SameBytes(listener.connections[watch].written, Concat(Connack(false, 0x00U),
			Concat(Suback(3U, { 0x01U }), PublishBytes(0x03U, "r/x", 1U, "R")))));
	}

	VHAL_CHECK_EQ(created.Value().Close(), ResultStatus::ok);
	std::vector<uint8> rebootArena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> reopened = Ebdb::Database::Open(fileSystem, "", config, rebootArena);
	VHAL_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}

	Ebdb::Database& database = reopened.Value();
	std::vector<uint8> sessionWorkspace(database.CursorWorkspaceBytes());
	std::vector<uint8> retainedWorkspace(database.CursorWorkspaceBytes());
	BrokerListener listener;
	AttachClock(listener);
	BothStoresBroker broker(listener, LoadedRetained(database, retainedWorkspace), LoadedStore(database, sessionWorkspace));
	VHAL_CHECK_EQ(broker.GetRetainedStore().GetCount(), static_cast<std::size_t>(1U));
	VHAL_CHECK_EQ(MessageCount(broker, "sub"), 1U);

	std::size_t subscriber = ConnectClient(listener, ConnectCleanZero("sub"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(Connack(true, 0x00U), PublishBytes(0x02U, "t", 1U, "a"))));

	std::size_t late = ConnectClient(listener, ConnectCleanOne("late"));
	Serve(broker);
	Queue(listener, late, Subscribe(4U, { { "r/#", 1U } }));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[late].written, Concat(Connack(false, 0x00U),
		Concat(Suback(4U, { 0x01U }), PublishBytes(0x03U, "r/x", 1U, "R")))));
}


int main() {
	TestEveryChangePersists();
	TestNothingIsWrittenBeforeLoad();
	TestRebootResumesTheSubscriptionAndTheQueue();
	TestRebootResendsAPubrelForAQoSTwoMessageThatWaitsForPubcomp();
	TestFailedCreateLeavesNoSession();
	TestFailedMessageAddLeavesRamUnchanged();
	TestFailedStateChangeSetsThePersistenceStatus();
	TestKeyLimitIsOutOfRange();
	TestValueLimitIsOutOfRange();
	TestBrokerEbdbSessionStoreSurvivesAReopen();
	TestBrokerBothEbdbStoresSurviveAReopen();
	return VhalCheck::Finish("TestBrokerEbdbSessionStore");
}
