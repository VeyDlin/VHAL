// The EBDB retained store of the broker (EbdbRetainedStore.h) over an EBDB database on the fault-injecting file system, and the broker that uses it
// over FakeListener and a fake clock. The concept at compile time, and a store that is not default-constructible. Every change is persisted: a second
// store on the same database, loaded, holds the same messages, and after a Load the messages are in the byte order of their topics. The reboot: a
// broker stores a retained QoS 1 PUBLISH, then the broker and the store are destroyed while the database stays, a new store is loaded and a new broker
// is built on it. A subscriber that asks at QoS 1 gets the message with RETAIN 1 at QoS 1, and one that asks at QoS 0 gets it at QoS 0 (the grant rule,
// bytes checked). A failed write leaves RAM as it was and returns its status, a failed delete sets the persistence status, and a reboot shows the
// earlier state. A topic over the database's key limit gets outOfRange and nothing is written, and a payload over the store's bound removes the older
// message of its topic, in RAM and on disk.
#include "FakeListener.h"
#include "FakeTransport.h"
#include "FaultInjectingFileSystem.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/EbdbRetainedStore.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/RetainedStore.h>
#include <Utilities/Database/EBDB/Config.h>
#include <Utilities/Database/EBDB/Database.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>


// The store of the tests: four messages, each with a topic of up to 32 bytes and a payload of up to 64 bytes. The database's key limit is 16 bytes
// (TestConfig), so a topic of 16 bytes or more is refused although the store would hold it.
using EbdbStore = Mqtt::EbdbRetainedStore<4U, 32U, 64U>;
using TestFileSystem = EBDB::Test::FaultInjectingFileSystem;


static_assert(Mqtt::RetainedStore<EbdbStore>, "EbdbRetainedStore must satisfy Mqtt::RetainedStore");
static_assert(!std::is_default_constructible_v<EbdbStore>, "EbdbRetainedStore needs its database, so it is not default-constructible");
static_assert(EbdbStore::maximumKeyBytes == 33U, "the key is the prefix and a topic of 32 bytes");
static_assert(EbdbStore::maximumValueBytes == 65U, "the value is the quality and a payload of 64 bytes");


static uint32 ebdbNowMs = 0U;


static uint32 EbdbNowMs() {
	return ebdbNowMs;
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


static bool SameBytes(std::span<const uint8> actual, std::span<const uint8> expected) {
	return std::equal(actual.begin(), actual.end(), expected.begin(), expected.end());
}


static std::span<const uint8> SpanOf(const std::vector<uint8>& bytes) {
	return std::span<const uint8>(bytes);
}


// The database geometry of the tests: small pages, 16-byte keys, 80-byte inline values and 1200-byte values.
static EBDB::Config TestConfig() {
	EBDB::Config config;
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
static constexpr uint64 TestStoreIdentity = 0x5678U;
static constexpr std::string_view TestTreeName = "retained";


// The store on the test tree, loaded. The workspace must outlive it.
static EbdbStore LoadedStore(EBDB::Database& database, std::span<uint8> workspace) {
	EbdbStore store(database, TestTreeName, workspace);
	VHAL_CHECK_EQ(store.Load(), ResultStatus::ok);
	return store;
}


// True when the message of the topic in store has the payload and the quality given.
static bool Matches(const EbdbStore& store, std::string_view topic, std::span<const uint8> payload, Mqtt::QualityOfService quality) {
	const std::size_t count = store.GetCount();
	for (std::size_t index = 0U; index < count; index++) {
		const Mqtt::RetainedMessage message = store.Get(index);
		if (message.topic == topic) {
			return message.quality == quality && std::ranges::equal(message.payload, payload);
		}
	}

	return false;
}


// True when the two stores hold the same messages, each topic with the same payload and quality. The order is not compared: a live store keeps
// its own order, and a loaded one the byte order of the topics (RetainedStore.h, rule 6).
static bool SameMessages(const EbdbStore& first, const EbdbStore& second) {
	if (first.GetCount() != second.GetCount()) {
		return false;
	}

	for (std::size_t index = 0U; index < first.GetCount(); index++) {
		const Mqtt::RetainedMessage message = first.Get(index);
		if (!Matches(second, message.topic, message.payload, message.quality)) {
			return false;
		}
	}

	return true;
}


// Loads a second store on the same database and compares it with the live one. The second store is destroyed when the call returns.
static bool ReloadMatches(EBDB::Database& database, std::span<uint8> workspace, const EbdbStore& live) {
	EbdbStore reloaded = LoadedStore(database, workspace);
	return SameMessages(live, reloaded);
}


// The broker of the tests: QoS 1 is built, so a grant of 1 sends a retained message at QoS 1, and the store is the test's.
using RetainedListener = FakeListener<4U>;


using EbdbBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<RetainedListener>()
		.Clock<&EbdbNowMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U)
		.Retained<EbdbStore>();
}>;


static void AttachClock(RetainedListener& listener) {
	listener.clockMs = &ebdbNowMs;
	for (FakeTransport& transport : listener.connections) {
		transport.clockMs = &ebdbNowMs;
	}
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


// A SUBSCRIBE of one filter with the Requested QoS given (MQTT 3.1.1 section 3.8).
static std::vector<uint8> SubscribeAt(uint16 identifier, std::string_view filter, uint8 requested) {
	std::vector<uint8> body = Bytes({ HighByte(identifier), LowByte(identifier), HighByte(static_cast<uint16>(filter.size())),
		LowByte(static_cast<uint16>(filter.size())) });
	body.insert(body.end(), filter.begin(), filter.end());
	body.push_back(requested);
	return Concat(Bytes({ 0x82U, static_cast<uint8>(body.size()) }), body);
}


// A SUBACK with the packet identifier and one return code (MQTT 3.1.1 section 3.9).
static std::vector<uint8> Suback(uint16 identifier, uint8 code) {
	return Bytes({ 0x90U, 0x03U, HighByte(identifier), LowByte(identifier), code });
}


// A PUBACK with the packet identifier (MQTT 3.1.1 section 3.4).
static std::vector<uint8> PubAck(uint16 identifier) {
	return Bytes({ 0x40U, 0x02U, HighByte(identifier), LowByte(identifier) });
}


// A PUBLISH with the flags given (QoS in bits 1 and 2, RETAIN in bit 0), the topic, the packet identifier when the QoS is above 0, and the payload
// (MQTT 3.1.1 section 3.3).
static std::vector<uint8> PublishBytes(uint8 flags, std::string_view topic, uint16 identifier, std::string_view payload) {
	std::vector<uint8> body = Bytes({ HighByte(static_cast<uint16>(topic.size())), LowByte(static_cast<uint16>(topic.size())) });
	body.insert(body.end(), topic.begin(), topic.end());
	if ((flags & 0x06U) != 0U) {
		body.push_back(HighByte(identifier));
		body.push_back(LowByte(identifier));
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


// Every change is persisted: after each one, a second store on the same database, loaded, holds the same messages. A replace keeps one message for
// the topic, a delete removes it, and a store that is full refuses a new topic with filled and keeps the others.
static void TestEveryChangePersists() {
	TestFileSystem fileSystem(41U);
	EBDB::Config config = TestConfig();
	std::vector<uint8> arena(EBDB::Database::RequiredArenaBytes(config));
	Result<EBDB::Database> created = EBDB::Database::Create(fileSystem, "", config, TestStoreIdentity, arena);
	VHAL_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	EBDB::Database& database = created.Value();
	std::vector<uint8> workspace(database.CursorWorkspaceBytes());
	EbdbStore store = LoadedStore(database, workspace);
	VHAL_CHECK_EQ(store.GetCount(), 0U);

	const std::array<uint8, 3> first = { 1U, 2U, 3U };
	const std::array<uint8, 1> single = { 4U };
	const std::array<uint8, 2> replacement = { 9U, 9U };
	const std::array<uint8, 0> noPayload = {};

	VHAL_CHECK_EQ(store.Store("a/b", first, Mqtt::QualityOfService::AtLeastOnce), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	VHAL_CHECK_EQ(store.Store("c/d", single, Mqtt::QualityOfService::AtMostOnce), ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetCount(), 2U);
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	VHAL_CHECK_EQ(store.Store("a/b", replacement, Mqtt::QualityOfService::ExactlyOnce), ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetCount(), 2U);
	VHAL_CHECK(Matches(store, "a/b", replacement, Mqtt::QualityOfService::ExactlyOnce));
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	VHAL_CHECK_EQ(store.Store("c/d", noPayload, Mqtt::QualityOfService::AtMostOnce), ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetCount(), 1U);
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	VHAL_CHECK_EQ(store.Store("c/d", noPayload, Mqtt::QualityOfService::AtMostOnce), ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetCount(), 1U);
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	VHAL_CHECK_EQ(store.Store("e", single, Mqtt::QualityOfService::AtMostOnce), ResultStatus::ok);
	VHAL_CHECK_EQ(store.Store("f", single, Mqtt::QualityOfService::AtMostOnce), ResultStatus::ok);
	VHAL_CHECK_EQ(store.Store("g", single, Mqtt::QualityOfService::AtMostOnce), ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetCount(), 4U);
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	VHAL_CHECK_EQ(store.Store("h", single, Mqtt::QualityOfService::AtMostOnce), ResultStatus::filled);
	VHAL_CHECK_EQ(store.GetCount(), 4U);
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	store.Clear();
	VHAL_CHECK_EQ(store.GetCount(), 0U);
	VHAL_CHECK(ReloadMatches(database, workspace, store));
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), ResultStatus::ok);
}


// After a Load, the messages are in the byte order of their topics, which RetainedStore.h allows (rule 6). The live order is not promised.
static void TestOrderAfterLoadIsTopicOrder() {
	TestFileSystem fileSystem(42U);
	EBDB::Config config = TestConfig();
	std::vector<uint8> arena(EBDB::Database::RequiredArenaBytes(config));
	Result<EBDB::Database> created = EBDB::Database::Create(fileSystem, "", config, TestStoreIdentity, arena);
	VHAL_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	EBDB::Database& database = created.Value();
	std::vector<uint8> workspace(database.CursorWorkspaceBytes());
	EbdbStore store = LoadedStore(database, workspace);
	const std::array<uint8, 1> single = { 1U };
	VHAL_CHECK_EQ(store.Store("z", single, Mqtt::QualityOfService::AtMostOnce), ResultStatus::ok);
	VHAL_CHECK_EQ(store.Store("a", single, Mqtt::QualityOfService::AtMostOnce), ResultStatus::ok);
	VHAL_CHECK_EQ(store.Store("m", single, Mqtt::QualityOfService::AtMostOnce), ResultStatus::ok);

	EbdbStore reloaded = LoadedStore(database, workspace);
	VHAL_CHECK_EQ(reloaded.GetCount(), 3U);
	VHAL_CHECK(reloaded.Get(0U).topic == "a");
	VHAL_CHECK(reloaded.Get(1U).topic == "m");
	VHAL_CHECK(reloaded.Get(2U).topic == "z");
}


// Nothing is written before Load: every change is refused with noInit, and the tree is not created.
static void TestNothingIsWrittenBeforeLoad() {
	TestFileSystem fileSystem(43U);
	EBDB::Config config = TestConfig();
	std::vector<uint8> arena(EBDB::Database::RequiredArenaBytes(config));
	Result<EBDB::Database> created = EBDB::Database::Create(fileSystem, "", config, TestStoreIdentity, arena);
	VHAL_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	EBDB::Database& database = created.Value();
	std::vector<uint8> workspace(database.CursorWorkspaceBytes());
	EbdbStore store(database, TestTreeName, workspace);
	const std::array<uint8, 1> single = { 1U };
	VHAL_CHECK_EQ(store.Store("a/b", single, Mqtt::QualityOfService::AtLeastOnce), ResultStatus::noInit);
	store.Clear();
	VHAL_CHECK_EQ(store.GetCount(), 0U);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), ResultStatus::noInit);

	const Result<EBDB::TreeId> found = database.FindTree(TestTreeName);
	VHAL_CHECK(!found.IsOk() && found.Error() == ResultStatus::notFound);

	VHAL_CHECK_EQ(store.Load(), ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), ResultStatus::ok);
	VHAL_CHECK_EQ(store.Store("a/b", single, Mqtt::QualityOfService::AtLeastOnce), ResultStatus::ok);
}


// A retained QoS 1 PUBLISH is stored by a broker, then the broker and the store are destroyed while the database stays. A new store is loaded and a
// new broker is built on it. Two subscribers then ask for the filter: one at QoS 1 gets the message at QoS 1, and one at QoS 0 gets it at QoS 0.
// Each one gets RETAIN 1 and the lower of the stored QoS and its grant (MQTT-3.3.1-8 and MQTT-3.8.4-6). The bytes are checked.
static void TestRebootBrokerSendsTheRetainedMessage() {
	TestFileSystem fileSystem(31U);
	EBDB::Config config = TestConfig();
	std::vector<uint8> arena(EBDB::Database::RequiredArenaBytes(config));
	Result<EBDB::Database> created = EBDB::Database::Create(fileSystem, "", config, TestStoreIdentity, arena);
	VHAL_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	EBDB::Database& database = created.Value();
	std::vector<uint8> workspace(database.CursorWorkspaceBytes());
	ebdbNowMs = 0U;
	{
		RetainedListener listener;
		AttachClock(listener);
		EbdbBroker broker(listener, LoadedStore(database, workspace));
		std::size_t publisher = ConnectClient(listener, "pub");
		Serve(broker);
		Queue(listener, publisher, PublishBytes(0x03U, "sensor/temp", 1U, "21"));
		Serve(broker);
		VHAL_CHECK(SameBytes(listener.connections[publisher].written, Concat(ConnackAccepted(), PubAck(1U))));
		VHAL_CHECK_EQ(broker.GetStatistics().retainedStored, 1U);
		VHAL_CHECK_EQ(broker.GetRetainedStore().GetPersistenceStatus(), ResultStatus::ok);
	}

	{
		const std::array<uint8, 2> twentyOne = { '2', '1' };
		EbdbStore reloaded = LoadedStore(database, workspace);
		VHAL_CHECK_EQ(reloaded.GetCount(), 1U);
		VHAL_CHECK(Matches(reloaded, "sensor/temp", twentyOne, Mqtt::QualityOfService::AtLeastOnce));
	}

	RetainedListener listener;
	AttachClock(listener);
	EbdbBroker broker(listener, LoadedStore(database, workspace));
	VHAL_CHECK_EQ(broker.GetRetainedStore().GetCount(), 1U);

	std::size_t atOne = ConnectClient(listener, "sub1");
	Serve(broker);
	Queue(listener, atOne, SubscribeAt(5U, "sensor/#", 1U));
	Serve(broker);
	const std::vector<uint8> expectedAtOne = Concat(Concat(ConnackAccepted(), Suback(5U, 0x01U)), PublishBytes(0x03U, "sensor/temp", 1U, "21"));
	VHAL_CHECK(SameBytes(listener.connections[atOne].written, expectedAtOne));

	std::size_t atZero = ConnectClient(listener, "sub0");
	Serve(broker);
	Queue(listener, atZero, SubscribeAt(6U, "sensor/#", 0U));
	Serve(broker);
	const std::vector<uint8> expectedAtZero = Concat(Concat(ConnackAccepted(), Suback(6U, 0x00U)), PublishBytes(0x01U, "sensor/temp", 0U, "21"));
	VHAL_CHECK(SameBytes(listener.connections[atZero].written, expectedAtZero));
	VHAL_CHECK_EQ(broker.GetStatistics().retainedSent, 2U);
}


// The failed writes: a Store that fails leaves RAM as it was and returns its status, a failed delete sets the persistence status and keeps the
// message, and a Clear that fails keeps every message. The first failure is the status that is kept. After a reboot the database holds the message
// of the write that succeeded, and nothing of the writes that failed.
static void TestFailedWritesKeepRamAndSetTheStatus() {
	TestFileSystem fileSystem(44U);
	EBDB::Config config = TestConfig();
	std::vector<uint8> arena(EBDB::Database::RequiredArenaBytes(config));
	Result<EBDB::Database> created = EBDB::Database::Create(fileSystem, "", config, TestStoreIdentity, arena);
	VHAL_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	EBDB::Database& database = created.Value();
	std::vector<uint8> workspace(database.CursorWorkspaceBytes());
	EbdbStore store = LoadedStore(database, workspace);
	const std::array<uint8, 2> payload = { 1U, 2U };
	const std::array<uint8, 1> seven = { 7U };
	const std::array<uint8, 1> five = { 5U };
	const std::array<uint8, 0> noPayload = {};
	VHAL_CHECK_EQ(store.Store("a/b", payload, Mqtt::QualityOfService::AtLeastOnce), ResultStatus::ok);

	fileSystem.CutPowerNow();
	const ResultStatus deleted = store.Store("a/b", noPayload, Mqtt::QualityOfService::AtLeastOnce);
	VHAL_CHECK(deleted != ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), deleted);
	VHAL_CHECK_EQ(store.GetCount(), 1U);
	VHAL_CHECK(Matches(store, "a/b", payload, Mqtt::QualityOfService::AtLeastOnce));

	VHAL_CHECK(store.Store("a/b", seven, Mqtt::QualityOfService::ExactlyOnce) != ResultStatus::ok);
	VHAL_CHECK(Matches(store, "a/b", payload, Mqtt::QualityOfService::AtLeastOnce));

	VHAL_CHECK(store.Store("c/d", five, Mqtt::QualityOfService::AtMostOnce) != ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetCount(), 1U);

	store.Clear();
	VHAL_CHECK_EQ(store.GetCount(), 1U);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), deleted);

	database.Close();
	fileSystem.RestorePower();
	std::vector<uint8> rebootArena(EBDB::Database::RequiredArenaBytes(config));
	Result<EBDB::Database> reopened = EBDB::Database::Open(fileSystem, "", config, rebootArena);
	VHAL_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}

	EbdbStore reloaded = LoadedStore(reopened.Value(), workspace);
	VHAL_CHECK_EQ(reloaded.GetCount(), 1U);
	VHAL_CHECK(Matches(reloaded, "a/b", payload, Mqtt::QualityOfService::AtLeastOnce));
}


// A topic that the database cannot key gets outOfRange, before anything is written: the database holds keys of 16 bytes at most, and a topic
// of 16 bytes needs 17. A topic of 15 bytes is kept. A payload over the store's bound gets outOfRange, and when its topic has a message, that
// message is removed in RAM and on disk (RetainedStore.h, rule 5). A payload of exactly the bound is kept.
static void TestOverTheLimitsIsOutOfRange() {
	TestFileSystem fileSystem(45U);
	EBDB::Config config = TestConfig();
	std::vector<uint8> arena(EBDB::Database::RequiredArenaBytes(config));
	Result<EBDB::Database> created = EBDB::Database::Create(fileSystem, "", config, TestStoreIdentity, arena);
	VHAL_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	EBDB::Database& database = created.Value();
	std::vector<uint8> workspace(database.CursorWorkspaceBytes());
	EbdbStore store = LoadedStore(database, workspace);
	const std::array<uint8, 1> single = { 1U };
	const std::string tooLongTopic(16U, 'a');
	const std::string fittingTopic(15U, 'a');
	VHAL_CHECK_EQ(store.Store(tooLongTopic, single, Mqtt::QualityOfService::AtMostOnce), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(store.GetCount(), 0U);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), ResultStatus::ok);
	const Result<EBDB::TreeId> found = database.FindTree(TestTreeName);
	VHAL_CHECK(!found.IsOk() && found.Error() == ResultStatus::notFound);

	VHAL_CHECK_EQ(store.Store(fittingTopic, single, Mqtt::QualityOfService::AtMostOnce), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	const std::vector<uint8> tooLongPayload(65U, 2U);
	VHAL_CHECK_EQ(store.Store("x", SpanOf(tooLongPayload), Mqtt::QualityOfService::AtMostOnce), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(store.GetCount(), 1U);

	VHAL_CHECK_EQ(store.Store(fittingTopic, SpanOf(tooLongPayload), Mqtt::QualityOfService::AtMostOnce), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(store.GetCount(), 0U);
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	const std::vector<uint8> fullPayload(64U, 0x5AU);
	VHAL_CHECK_EQ(store.Store("full", SpanOf(fullPayload), Mqtt::QualityOfService::ExactlyOnce), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));
	EbdbStore reloaded = LoadedStore(database, workspace);
	VHAL_CHECK(Matches(reloaded, "full", SpanOf(fullPayload), Mqtt::QualityOfService::ExactlyOnce));
}


// The reopen: the store holds two retained messages and a third that is deleted. The store goes out of scope, the database is closed, and the first
// database goes out of scope before a second one is opened with Database::Open on the same file system. A new store is loaded and a new broker is
// built on it. A subscriber that asks for the filter at QoS 1 gets the two messages, each at the lower of its stored QoS and the grant, with RETAIN 1,
// in the byte order of their topics. The deleted message is absent.
static void TestBrokerEbdbRetainedStoreSurvivesAReopen() {
	TestFileSystem fileSystem(42U);
	EBDB::Config config = TestConfig();
	const std::array<uint8, 1> one = { '1' };
	const std::array<uint8, 1> two = { '2' };
	const std::array<uint8, 1> three = { '3' };
	const std::array<uint8, 0> noPayload = {};
	ebdbNowMs = 0U;

	{
		std::vector<uint8> firstArena(EBDB::Database::RequiredArenaBytes(config));
		Result<EBDB::Database> created = EBDB::Database::Create(fileSystem, "", config, TestStoreIdentity, firstArena);
		VHAL_CHECK(created.IsOk());
		if (!created.IsOk()) {
			return;
		}

		{
			EBDB::Database& database = created.Value();
			std::vector<uint8> workspace(database.CursorWorkspaceBytes());
			EbdbStore store = LoadedStore(database, workspace);
			VHAL_CHECK_EQ(store.Store("sensor/a", one, Mqtt::QualityOfService::AtLeastOnce), ResultStatus::ok);
			VHAL_CHECK_EQ(store.Store("sensor/b", two, Mqtt::QualityOfService::AtMostOnce), ResultStatus::ok);
			VHAL_CHECK_EQ(store.Store("sensor/c", three, Mqtt::QualityOfService::AtLeastOnce), ResultStatus::ok);
			VHAL_CHECK_EQ(store.Store("sensor/c", noPayload, Mqtt::QualityOfService::AtLeastOnce), ResultStatus::ok);
			VHAL_CHECK_EQ(store.GetCount(), static_cast<std::size_t>(2U));
		}

		VHAL_CHECK_EQ(created.Value().Close(), ResultStatus::ok);
	}

	std::vector<uint8> rebootArena(EBDB::Database::RequiredArenaBytes(config));
	Result<EBDB::Database> reopened = EBDB::Database::Open(fileSystem, "", config, rebootArena);
	VHAL_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}

	EBDB::Database& database = reopened.Value();
	std::vector<uint8> workspace(database.CursorWorkspaceBytes());
	{
		EbdbStore reloaded = LoadedStore(database, workspace);
		VHAL_CHECK_EQ(reloaded.GetCount(), static_cast<std::size_t>(2U));
		VHAL_CHECK(Matches(reloaded, "sensor/a", one, Mqtt::QualityOfService::AtLeastOnce));
		VHAL_CHECK(Matches(reloaded, "sensor/b", two, Mqtt::QualityOfService::AtMostOnce));
	}

	RetainedListener listener;
	AttachClock(listener);
	EbdbBroker broker(listener, LoadedStore(database, workspace));
	VHAL_CHECK_EQ(broker.GetRetainedStore().GetCount(), static_cast<std::size_t>(2U));

	std::size_t subscriber = ConnectClient(listener, "sub");
	Serve(broker);
	Queue(listener, subscriber, SubscribeAt(2U, "sensor/#", 1U));
	Serve(broker);
	const std::vector<uint8> expected = Concat(Concat(ConnackAccepted(), Suback(2U, 0x01U)),
		Concat(PublishBytes(0x03U, "sensor/a", 1U, "1"), PublishBytes(0x01U, "sensor/b", 0U, "2")));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().retainedSent, static_cast<std::size_t>(2U));
}


int main() {
	TestEveryChangePersists();
	TestOrderAfterLoadIsTopicOrder();
	TestNothingIsWrittenBeforeLoad();
	TestRebootBrokerSendsTheRetainedMessage();
	TestFailedWritesKeepRamAndSetTheStatus();
	TestOverTheLimitsIsOutOfRange();
	TestBrokerEbdbRetainedStoreSurvivesAReopen();
	return VhalCheck::Finish("TestBrokerEbdbRetainedStore");
}
