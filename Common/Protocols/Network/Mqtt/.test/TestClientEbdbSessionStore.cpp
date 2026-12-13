// The EBDB session store of the client (EbdbSessionStore.h) over an EBDB database on the fault-injecting file system. The concept at compile
// time. Every change is persisted: a second store on the same database, loaded, holds the same entries in the same order and the same identity.
// The reboot resume: a QoS 1 and a QoS 2 PUBLISH are in flight, the client and the store are destroyed, the database is closed and opened again,
// and a new store and a new client resend both with DUP 1, the same identifiers and the same order; another host then discards the session and
// reports both. A failed write: AddOutbound returns the error and leaves the RAM store as it was, and the database after a reboot too;
// SetOutboundState keeps its change in RAM and sets the persistence status. Clear keeps the identity across a reload. A payload one byte over the
// store's bound gets outOfRange, and a full-size message round-trips through the overflow pages. Nothing is written before Load. An MQTT 5.0 QoS 1
// PUBLISH with its properties survives a reboot and is resent byte for byte, with the property block kept before its payload.
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/ClientBuilder.h>
#include <Protocols/Network/Mqtt/ClientSessionStore.h>
#include <Protocols/Network/Mqtt/EbdbSessionStore.h>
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


static_assert(Mqtt::ClientSessionStore<Mqtt::EbdbSessionStore<4U, 64U, 4U>>, "EbdbSessionStore must satisfy Mqtt::ClientSessionStore");
static_assert(Mqtt::EbdbSessionStore<4U, 64U, 4U>::keepsSession, "EbdbSessionStore keeps the session across a reboot");
static_assert(Mqtt::EbdbSessionStore<4U, 64U, 4U>::maximumRecordBytes == 135U, "the record is 7 bytes of header and two messages of 64 bytes");


using EbdbStore = Mqtt::EbdbSessionStore<4U, 64U, 4U>;
using TestFileSystem = Ebdb::Test::FaultInjectingFileSystem;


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


static std::vector<uint8> Join(std::initializer_list<std::vector<uint8>> parts) {
	std::vector<uint8> joined;
	for (const std::vector<uint8>& part : parts) {
		joined.insert(joined.end(), part.begin(), part.end());
	}

	return joined;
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


// The CONNECT with Clean Session 0, client identifier "abc" and Keep Alive 60 (MQTT 3.1.1 section 3.1, 17 bytes).
static std::vector<uint8> KeptConnect() {
	return Bytes({ 0x10U, 0x0FU, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, 0x00U, 0x00U, 0x3CU, 0x00U, 0x03U, 'a', 'b', 'c' });
}


// A PUBLISH with the flags given (the low nibble of the first byte: DUP in bit 3, the QoS in bits 2 and 1, RETAIN in bit 0), on topic with its
// Packet Identifier and payload (MQTT 3.1.1 section 3.3).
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


// The client of the reboot tests: QoS 2 with the EBDB store, which the builder names by its type.
using EbdbClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<FakeTransport>()
		.MaxPacketSize(256U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.SessionStore<EbdbStore>()
		.Clock<&FakeNowMs>();
}>;


// One outcome that the delivery handler received.
struct DeliveryRecord {
	uint16 identifier = 0U;
	ResultStatus status = ResultStatus::ok;
};


static std::vector<DeliveryRecord> deliveries;


static void RecordDelivery(uint16 identifier, ResultStatus status) {
	deliveries.push_back(DeliveryRecord{ identifier, status });
}


// The database geometry of the tests: small pages, 16-byte keys, 80-byte inline values and 1200-byte values. A record of the store (135 bytes)
// is then an overflow value, so the overflow path is covered too.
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
static constexpr uint64 TestStoreIdentity = 0x1234U;
static constexpr std::string_view TestTreeName = "mqtt";


// The store on the test tree, loaded. The workspace must outlive it.
static EbdbStore LoadedStore(Ebdb::Database& database, std::span<uint8> workspace) {
	EbdbStore store(database, TestTreeName, workspace);
	VHAL_CHECK_EQ(store.Load(), ResultStatus::ok);
	return store;
}


static bool SameEntry(const Mqtt::OutboundEntry& left, const Mqtt::OutboundEntry& right) {
	return left.packetIdentifier == right.packetIdentifier && left.quality == right.quality && left.state == right.state &&
		left.retain == right.retain && left.topic == right.topic && std::ranges::equal(left.payload, right.payload);
}


// True when the two stores hold the same entries in the same order, the same inbound identifiers and the same identity.
static bool SameSession(EbdbStore& first, EbdbStore& second) {
	if (first.GetOutboundCount() != second.GetOutboundCount() || first.GetIdentity() != second.GetIdentity()) {
		return false;
	}

	for (std::size_t index = 0U; index < first.GetOutboundCount(); index++) {
		if (!SameEntry(first.GetOutbound(index), second.GetOutbound(index))) {
			return false;
		}
	}

	for (uint16 identifier = 1U; identifier <= 16U; identifier++) {
		if (first.HasInbound(identifier) != second.HasInbound(identifier)) {
			return false;
		}
	}

	return true;
}


// Loads a second store on the same database and compares it with the live one. The second store is destroyed when the call returns.
static bool ReloadMatches(Ebdb::Database& database, std::span<uint8> workspace, EbdbStore& live) {
	EbdbStore reloaded = LoadedStore(database, workspace);
	return SameSession(live, reloaded);
}


// An outbound entry with the fields given. The topic and the payload are views, so they must outlive the call that takes the entry.
static Mqtt::OutboundEntry EntryOf(uint16 identifier, Mqtt::QualityOfService quality, Mqtt::OutboundState state, std::string_view topic,
	std::span<const uint8> payload, bool retain) {
	Mqtt::OutboundEntry entry;
	entry.packetIdentifier = identifier;
	entry.quality = quality;
	entry.state = state;
	entry.retain = retain;
	entry.topic = topic;
	entry.payload = payload;
	return entry;
}


// The options of a Connect with Clean Session 0 and the client identifier "abc".
template <typename ClientType>
static typename ClientType::ConnectOptions KeptOptions() {
	typename ClientType::ConnectOptions options;
	options.clientIdentifier = "abc";
	options.cleanSession = false;
	return options;
}


template <typename ClientType>
static typename ClientType::PublishOptions OptionsAt(Mqtt::QualityOfService quality) {
	typename ClientType::PublishOptions options;
	options.quality = quality;
	return options;
}


// Every change is persisted: after each one, a second store on the same database, loaded, holds the same entries in the same order.
static void TestEveryChangePersists() {
	TestFileSystem fileSystem(21U);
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
	VHAL_CHECK_EQ(store.GetOutboundCount(), 0U);
	VHAL_CHECK_EQ(store.GetIdentity(), 0U);

	const std::array<uint8, 3> payloadOne = { 1U, 2U, 3U };
	const std::array<uint8, 0> noPayload = {};
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::QualityOfService::AtLeastOnce, Mqtt::OutboundState::AwaitingAcknowledge, "a/b",
		payloadOne, false)), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(2U, Mqtt::QualityOfService::ExactlyOnce, Mqtt::OutboundState::AwaitingReceived, "c/d", noPayload,
		true)), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(3U, Mqtt::QualityOfService::AtLeastOnce, Mqtt::OutboundState::AwaitingAcknowledge, "e", payloadOne,
		false)), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	store.SetOutboundState(2U, Mqtt::OutboundState::AwaitingComplete);
	VHAL_CHECK(store.GetOutboundState(2U) == Mqtt::OutboundState::AwaitingComplete);
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	store.RemoveOutbound(1U);
	VHAL_CHECK_EQ(store.GetOutboundCount(), 2U);
	VHAL_CHECK_EQ(store.GetOutbound(0U).packetIdentifier, static_cast<uint16>(2U));
	VHAL_CHECK_EQ(store.GetOutbound(1U).packetIdentifier, static_cast<uint16>(3U));
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	VHAL_CHECK_EQ(store.AddInbound(7U), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddInbound(9U), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	store.RemoveInbound(7U);
	VHAL_CHECK(!store.HasInbound(7U));
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	store.SetIdentity(0xABCD0123U);
	VHAL_CHECK(ReloadMatches(database, workspace, store));

	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(4U, Mqtt::QualityOfService::AtLeastOnce, Mqtt::OutboundState::AwaitingAcknowledge, "f/g", payloadOne,
		false)), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), ResultStatus::ok);
}


// Nothing is written before Load: every change is refused with noInit, and the tree is not created.
static void TestNothingIsWrittenBeforeLoad() {
	TestFileSystem fileSystem(22U);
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
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::QualityOfService::AtLeastOnce, Mqtt::OutboundState::AwaitingAcknowledge, "a/b", payload,
		false)), ResultStatus::noInit);
	VHAL_CHECK_EQ(store.AddInbound(1U), ResultStatus::noInit);
	store.SetIdentity(5U);
	VHAL_CHECK_EQ(store.GetOutboundCount(), 0U);
	VHAL_CHECK_EQ(store.GetIdentity(), 0U);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), ResultStatus::noInit);

	const Result<Ebdb::TreeId> found = database.FindTree(TestTreeName);
	VHAL_CHECK(!found.IsOk() && found.Error() == ResultStatus::notFound);

	VHAL_CHECK_EQ(store.Load(), ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::QualityOfService::AtLeastOnce, Mqtt::OutboundState::AwaitingAcknowledge, "a/b", payload,
		false)), ResultStatus::ok);
}


// A QoS 1 and a QoS 2 PUBLISH are in flight. The client and the store are destroyed, and the database is closed and opened again, as after a
// reboot. A new store is loaded and a new client connects with Clean Session 0: with Session Present 1 both are resent, with DUP 1, the same
// identifiers and in the same order. The identity matches, so a Connect to the same host keeps the session. A Connect to another host discards
// the session, and each entry is reported with noConnection in its order.
static void TestRebootResumesQoSOneAndQoSTwo() {
	TestFileSystem fileSystem(23U);
	Ebdb::Config config = TestConfig();
	std::vector<uint8> workspace(2U * config.maximumKeyBytes);
	const std::vector<uint8> one = { 1U };
	const std::vector<uint8> two = { 2U };
	deliveries.clear();

	std::vector<uint8> firstArena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> created = Ebdb::Database::Create(fileSystem, "", config, TestStoreIdentity, firstArena);
	VHAL_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	{
		Ebdb::Database& database = created.Value();
		FakeTransport transport;
		transport.Queue(ConnackOk());
		EbdbClient client(transport, LoadedStore(database, workspace));
		VHAL_CHECK_EQ(client.Connect("broker", 1883U, KeptOptions<EbdbClient>()), ResultStatus::ok);

		Result<uint16> first = client.Publish("a/b", SpanOf(one), OptionsAt<EbdbClient>(Mqtt::QualityOfService::AtLeastOnce));
		VHAL_CHECK(first.IsOk());
		VHAL_CHECK_EQ(first.Value(), static_cast<uint16>(1U));
		Result<uint16> second = client.Publish("c/d", SpanOf(two), OptionsAt<EbdbClient>(Mqtt::QualityOfService::ExactlyOnce));
		VHAL_CHECK(second.IsOk());
		VHAL_CHECK_EQ(second.Value(), static_cast<uint16>(2U));
		VHAL_CHECK_EQ(client.GetSessionStore().GetPersistenceStatus(), ResultStatus::ok);
		VHAL_CHECK_EQ(client.GetSessionStore().GetOutboundCount(), static_cast<std::size_t>(2U));
		VHAL_CHECK(transport.written == Join({ KeptConnect(), PublishWithIdentifier(0x02U, "a/b", 1U, { 1U }),
			PublishWithIdentifier(0x04U, "c/d", 2U, { 2U }) }));
	}

	// The reboot: the database is closed, and a new one is opened on the same files with a new arena.
	VHAL_CHECK_EQ(created.Value().Close(), ResultStatus::ok);
	std::vector<uint8> rebootArena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> reopened = Ebdb::Database::Open(fileSystem, "", config, rebootArena);
	VHAL_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}

	Ebdb::Database& database = reopened.Value();
	{
		EbdbStore kept = LoadedStore(database, workspace);
		VHAL_CHECK_EQ(kept.GetOutboundCount(), 2U);
		VHAL_CHECK_EQ(kept.GetOutbound(0U).packetIdentifier, static_cast<uint16>(1U));
		VHAL_CHECK(kept.GetOutbound(0U).state == Mqtt::OutboundState::AwaitingAcknowledge);
		VHAL_CHECK_EQ(kept.GetOutbound(1U).packetIdentifier, static_cast<uint16>(2U));
		VHAL_CHECK(kept.GetOutbound(1U).state == Mqtt::OutboundState::AwaitingReceived);

		FakeTransport transport;
		transport.Queue(ConnackSessionPresent());
		EbdbClient client(transport, std::move(kept));
		VHAL_CHECK_EQ(client.Connect("broker", 1883U, KeptOptions<EbdbClient>()), ResultStatus::ok);
		VHAL_CHECK(transport.written == Join({ KeptConnect(), PublishWithIdentifier(0x0AU, "a/b", 1U, { 1U }),
			PublishWithIdentifier(0x0CU, "c/d", 2U, { 2U }) }));
	}

	{
		EbdbStore other = LoadedStore(database, workspace);
		VHAL_CHECK_EQ(other.GetOutboundCount(), 2U);
		FakeTransport transport;
		transport.Queue(ConnackOk());
		EbdbClient client(transport, std::move(other));
		client.SetDeliveryHandler(&RecordDelivery);
		deliveries.clear();
		VHAL_CHECK_EQ(client.Connect("other", 1883U, KeptOptions<EbdbClient>()), ResultStatus::ok);
		VHAL_CHECK(transport.written == KeptConnect());
		VHAL_CHECK_EQ(deliveries.size(), 2U);
		VHAL_CHECK(deliveries.size() == 2U && deliveries[0].identifier == 1U && deliveries[0].status == ResultStatus::noConnection);
		VHAL_CHECK(deliveries.size() == 2U && deliveries[1].identifier == 2U && deliveries[1].status == ResultStatus::noConnection);
	}

	EbdbStore emptied = LoadedStore(database, workspace);
	VHAL_CHECK_EQ(emptied.GetOutboundCount(), 0U);
}


// A write that fails: the database's power is cut, so the next commit cannot be written. AddOutbound returns the error and the RAM store is as
// it was. After a reboot, the database holds only the entry of the earlier, successful write.
static void TestAddOutboundFailureLeavesTheRamUnchanged() {
	TestFileSystem fileSystem(24U);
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
	const std::array<uint8, 2> payload = { 1U, 2U };
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::QualityOfService::AtLeastOnce, Mqtt::OutboundState::AwaitingAcknowledge, "a/b", payload,
		false)), ResultStatus::ok);

	fileSystem.CutPowerNow();
	const ResultStatus status = store.AddOutbound(EntryOf(2U, Mqtt::QualityOfService::AtLeastOnce, Mqtt::OutboundState::AwaitingAcknowledge, "c/d",
		payload, false));
	VHAL_CHECK(status != ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), status);
	VHAL_CHECK_EQ(store.GetOutboundCount(), 1U);
	VHAL_CHECK(!store.GetOutboundState(2U).has_value());
	VHAL_CHECK_EQ(store.GetOutbound(0U).packetIdentifier, static_cast<uint16>(1U));

	// The database is closed with its power off; the close may fail on the file system, and the files hold what survived.
	database.Close();
	fileSystem.RestorePower();
	std::vector<uint8> rebootArena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> reopened = Ebdb::Database::Open(fileSystem, "", config, rebootArena);
	VHAL_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}

	EbdbStore loaded = LoadedStore(reopened.Value(), workspace);
	VHAL_CHECK_EQ(loaded.GetOutboundCount(), 1U);
	VHAL_CHECK_EQ(loaded.GetOutbound(0U).packetIdentifier, static_cast<uint16>(1U));
	VHAL_CHECK(!loaded.GetOutboundState(2U).has_value());
}


// A write that fails in SetOutboundState: the RAM state changes, and the persistence status is set. The status keeps the first failure.
static void TestSetOutboundStateFailureSetsThePersistenceStatus() {
	TestFileSystem fileSystem(25U);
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
	const std::array<uint8, 1> payload = { 1U };
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::QualityOfService::ExactlyOnce, Mqtt::OutboundState::AwaitingReceived, "a/b", payload,
		false)), ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), ResultStatus::ok);

	fileSystem.CutPowerNow();
	store.SetOutboundState(1U, Mqtt::OutboundState::AwaitingComplete);
	VHAL_CHECK(store.GetOutboundState(1U) == Mqtt::OutboundState::AwaitingComplete);
	VHAL_CHECK(store.GetPersistenceStatus() != ResultStatus::ok);
	const ResultStatus first = store.GetPersistenceStatus();

	store.SetOutboundState(1U, Mqtt::OutboundState::AwaitingReceived);
	VHAL_CHECK(store.GetOutboundState(1U) == Mqtt::OutboundState::AwaitingReceived);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), first);
}


// Clear removes every entry and keeps the identity across a reload. The identifiers are free again after it.
static void TestClearKeepsTheIdentity() {
	TestFileSystem fileSystem(26U);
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
	const std::array<uint8, 2> payload = { 1U, 2U };
	store.SetIdentity(0x5A5A5A5AU);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::QualityOfService::AtLeastOnce, Mqtt::OutboundState::AwaitingAcknowledge, "a/b", payload,
		false)), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(2U, Mqtt::QualityOfService::ExactlyOnce, Mqtt::OutboundState::AwaitingReceived, "c/d", payload,
		false)), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddInbound(7U), ResultStatus::ok);

	store.Clear();
	VHAL_CHECK_EQ(store.GetOutboundCount(), 0U);
	VHAL_CHECK(!store.HasInbound(7U));
	VHAL_CHECK_EQ(store.GetIdentity(), 0x5A5A5A5AU);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), ResultStatus::ok);

	EbdbStore reloaded = LoadedStore(database, workspace);
	VHAL_CHECK_EQ(reloaded.GetOutboundCount(), 0U);
	VHAL_CHECK(!reloaded.HasInbound(7U));
	VHAL_CHECK_EQ(reloaded.GetIdentity(), 0x5A5A5A5AU);

	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::QualityOfService::AtLeastOnce, Mqtt::OutboundState::AwaitingAcknowledge, "a/b", payload,
		false)), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));
}


// A payload one byte over the store's bound, and a topic one byte over it, are refused with outOfRange before anything is written. A message of
// the bound on both (a record of 135 bytes, in overflow pages) round-trips.
static void TestOversizedMessageIsOutOfRange() {
	TestFileSystem fileSystem(27U);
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
	const std::vector<uint8> tooLongPayload(65U, 1U);
	const std::string tooLongTopic(65U, 'a');
	const std::vector<uint8> noPayload;
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::QualityOfService::AtLeastOnce, Mqtt::OutboundState::AwaitingAcknowledge, "a/b",
		SpanOf(tooLongPayload), false)), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::QualityOfService::AtLeastOnce, Mqtt::OutboundState::AwaitingAcknowledge, tooLongTopic,
		SpanOf(noPayload), false)), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(store.GetOutboundCount(), 0U);
	VHAL_CHECK_EQ(store.GetPersistenceStatus(), ResultStatus::ok);

	const std::string fullTopic(64U, 't');
	const std::vector<uint8> fullPayload(64U, 0x5AU);
	VHAL_CHECK_EQ(store.AddOutbound(EntryOf(1U, Mqtt::QualityOfService::AtLeastOnce, Mqtt::OutboundState::AwaitingAcknowledge, fullTopic,
		SpanOf(fullPayload), true)), ResultStatus::ok);
	VHAL_CHECK(ReloadMatches(database, workspace, store));
	EbdbStore reloaded = LoadedStore(database, workspace);
	VHAL_CHECK(reloaded.GetOutbound(0U).topic == fullTopic);
	VHAL_CHECK(std::ranges::equal(reloaded.GetOutbound(0U).payload, fullPayload));
	VHAL_CHECK(reloaded.GetOutbound(0U).retain);
}


// The reopen: a QoS 1 and a QoS 2 PUBLISH are in flight. The client and the store go out of scope, the database is closed, and the first database
// goes out of scope before a second one is opened with Database::Open on the same file system. A new store is loaded and a new client connects with
// Clean Session 0: Session Present 1, both PUBLISH packets are resent with DUP 1, the same identifiers and in the same order, and the identity of the
// session is the one it had before the close. A Connect to another host discards the session and reports both entries.
static void TestClientEbdbSessionStoreSurvivesAReopen() {
	TestFileSystem fileSystem(28U);
	Ebdb::Config config = TestConfig();
	std::vector<uint8> workspace(2U * config.maximumKeyBytes);
	const std::vector<uint8> one = { 1U };
	const std::vector<uint8> two = { 2U };
	deliveries.clear();
	uint32 identityBeforeClose = 0U;

	{
		std::vector<uint8> firstArena(Ebdb::Database::RequiredArenaBytes(config));
		Result<Ebdb::Database> created = Ebdb::Database::Create(fileSystem, "", config, TestStoreIdentity, firstArena);
		VHAL_CHECK(created.IsOk());
		if (!created.IsOk()) {
			return;
		}

		{
			Ebdb::Database& database = created.Value();
			FakeTransport transport;
			transport.Queue(ConnackOk());
			EbdbClient client(transport, LoadedStore(database, workspace));
			VHAL_CHECK_EQ(client.Connect("broker", 1883U, KeptOptions<EbdbClient>()), ResultStatus::ok);

			Result<uint16> first = client.Publish("a/b", SpanOf(one), OptionsAt<EbdbClient>(Mqtt::QualityOfService::AtLeastOnce));
			VHAL_CHECK(first.IsOk());
			Result<uint16> second = client.Publish("c/d", SpanOf(two), OptionsAt<EbdbClient>(Mqtt::QualityOfService::ExactlyOnce));
			VHAL_CHECK(second.IsOk());
			identityBeforeClose = client.GetSessionStore().GetIdentity();
			VHAL_CHECK(identityBeforeClose != 0U);
		}

		VHAL_CHECK_EQ(created.Value().Close(), ResultStatus::ok);
	}

	std::vector<uint8> rebootArena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> reopened = Ebdb::Database::Open(fileSystem, "", config, rebootArena);
	VHAL_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}

	Ebdb::Database& database = reopened.Value();
	{
		EbdbStore kept = LoadedStore(database, workspace);
		VHAL_CHECK_EQ(kept.GetIdentity(), identityBeforeClose);
		VHAL_CHECK_EQ(kept.GetOutboundCount(), static_cast<std::size_t>(2U));

		FakeTransport transport;
		transport.Queue(ConnackSessionPresent());
		EbdbClient client(transport, std::move(kept));
		VHAL_CHECK_EQ(client.Connect("broker", 1883U, KeptOptions<EbdbClient>()), ResultStatus::ok);
		VHAL_CHECK(transport.written == Join({ KeptConnect(), PublishWithIdentifier(0x0AU, "a/b", 1U, { 1U }),
			PublishWithIdentifier(0x0CU, "c/d", 2U, { 2U }) }));
	}

	{
		EbdbStore other = LoadedStore(database, workspace);
		FakeTransport transport;
		transport.Queue(ConnackOk());
		EbdbClient client(transport, std::move(other));
		client.SetDeliveryHandler(&RecordDelivery);
		deliveries.clear();
		VHAL_CHECK_EQ(client.Connect("other", 1883U, KeptOptions<EbdbClient>()), ResultStatus::ok);
		VHAL_CHECK(transport.written == KeptConnect());
		VHAL_CHECK_EQ(deliveries.size(), 2U);
		VHAL_CHECK(deliveries.size() == 2U && deliveries[0].identifier == 1U && deliveries[0].status == ResultStatus::noConnection);
		VHAL_CHECK(deliveries.size() == 2U && deliveries[1].identifier == 2U && deliveries[1].status == ResultStatus::noConnection);
	}
}


// The MQTT 5.0 client on the EBDB store, at QoS 1: the store keeps the property block of a PUBLISH with its payload (AddOutboundWithProperties).
using EbdbClient5 = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<FakeTransport>()
		.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U)
		.SessionStore<EbdbStore>()
		.Clock<&FakeNowMs>();
}>;


// The CONNECT of EbdbClient5 with Clean Start 0 and a Session Expiry Interval of 300 (the store keeps the session only when it lasts), the Receive
// Maximum 4 and the Maximum Packet Size 256, with the client identifier "c" (MQTT 5.0 section 3.1).
static std::vector<uint8> Connect5Kept() {
	return Bytes({ 0x10U, 0x1BU, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x05U, 0x00U, 0x00U, 0x3CU, 0x0DU, 0x11U, 0x00U, 0x00U, 0x01U, 0x2CU, 0x21U,
		0x00U, 0x04U, 0x27U, 0x00U, 0x00U, 0x01U, 0x00U, 0x00U, 0x01U, 'c' });
}


// A PUBLISH with the first byte given (0x32 at QoS 1, 0x3A with DUP) on topic "a", the identifier, the property block of the test (Payload Format
// Indicator 1, Message Expiry 60, Content Type "t", Response Topic "r", Correlation Data 0x7F, the User Property "k" with "v") and the payload "x"
// (MQTT 5.0 section 3.3).
static std::vector<uint8> Publish5WithProperties(uint8 header, uint16 identifier) {
	return Bytes({ header, 0x21U, 0x00U, 0x01U, 'a', HighByte(identifier), LowByte(identifier), 0x1AU, 0x01U, 0x01U,
		0x02U, 0x00U, 0x00U, 0x00U, 0x3CU, 0x08U, 0x00U, 0x01U, 'r', 0x09U, 0x00U, 0x01U, 0x7FU, 0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v', 0x03U,
		0x00U, 0x01U, 't', 'x' });
}


// The property block of the same PUBLISH as the store holds it before its payload: the Property Length (26), then the properties.
static std::vector<uint8> PropertyBlock5() {
	return Bytes({ 0x1AU, 0x01U, 0x01U, 0x02U, 0x00U, 0x00U, 0x00U, 0x3CU, 0x08U, 0x00U, 0x01U, 'r', 0x09U, 0x00U, 0x01U, 0x7FU, 0x26U, 0x00U, 0x01U, 'k',
		0x00U, 0x01U, 'v', 0x03U, 0x00U, 0x01U, 't' });
}


// A QoS 1 PUBLISH with properties is kept in the EBDB database with its property block, and it survives a reboot: a new store and a new client
// resend it after the reconnect with DUP 1, the same identifier and the same properties, byte for byte (MQTT 5.0 section 4.4).
static void TestRebootResendsAQoSOneMessageWithItsProperties() {
	TestFileSystem fileSystem(29U);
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
		FakeTransport transport;
		transport.Queue(Bytes({ 0x20U, 0x03U, 0x00U, 0x00U, 0x00U }));
		fakeNowMs = 0U;
		EbdbClient5 client(transport, LoadedStore(database, workspace));
		EbdbClient5::ConnectOptions options;
		options.clientIdentifier = "c";
		options.cleanSession = false;
		options.properties.sessionExpiryIntervalSeconds = 300U;
		VHAL_CHECK_EQ(client.Connect("broker", 1883U, options), ResultStatus::ok);
		VHAL_CHECK(transport.written == Connect5Kept());

		std::vector<uint8> payload = Bytes({ 'x' });
		std::vector<uint8> correlation = Bytes({ 0x7FU });
		std::array<Mqtt::Version5::StringPair, 1> pairs = { Mqtt::Version5::StringPair{ "k", "v" } };
		EbdbClient5::PublishOptions publishOptions;
		publishOptions.quality = Mqtt::QualityOfService::AtLeastOnce;
		publishOptions.properties.payloadFormatIndicator = 1U;
		publishOptions.properties.messageExpiryIntervalSeconds = 60U;
		publishOptions.properties.contentType = "t";
		publishOptions.properties.responseTopic = "r";
		publishOptions.properties.correlationData = SpanOf(correlation);
		publishOptions.properties.userProperties = pairs;
		Result<uint16> published = client.Publish("a", SpanOf(payload), publishOptions);
		VHAL_CHECK(published.IsOk());
		VHAL_CHECK(published.Value() == 1U);
		VHAL_CHECK(transport.written == Join({ Connect5Kept(), Publish5WithProperties(0x32U, 1U) }));
		VHAL_CHECK(client.GetSessionStore().GetOutboundCount() == 1U);
	}

	// The reboot: the database is closed, and a new one is opened on the same files with a new arena.
	VHAL_CHECK_EQ(created.Value().Close(), ResultStatus::ok);
	std::vector<uint8> rebootArena(Ebdb::Database::RequiredArenaBytes(config));
	Result<Ebdb::Database> reopened = Ebdb::Database::Open(fileSystem, "", config, rebootArena);
	VHAL_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}

	Ebdb::Database& database = reopened.Value();
	{
		EbdbStore kept = LoadedStore(database, workspace);
		VHAL_CHECK_EQ(kept.GetOutboundCount(), 1U);
		const Mqtt::OutboundEntry entry = kept.GetOutbound(0U);
		VHAL_CHECK_EQ(entry.packetIdentifier, static_cast<uint16>(1U));
		VHAL_CHECK(entry.state == Mqtt::OutboundState::AwaitingAcknowledge);
		VHAL_CHECK(std::vector<uint8>(entry.payload.begin(), entry.payload.end()) == Join({ PropertyBlock5(), Bytes({ 'x' }) }));

		FakeTransport transport;
		transport.Queue(Bytes({ 0x20U, 0x03U, 0x01U, 0x00U, 0x00U }));
		EbdbClient5 client(transport, std::move(kept));
		EbdbClient5::ConnectOptions options;
		options.clientIdentifier = "c";
		options.cleanSession = false;
		options.properties.sessionExpiryIntervalSeconds = 300U;
		VHAL_CHECK_EQ(client.Connect("broker", 1883U, options), ResultStatus::ok);
		VHAL_CHECK(transport.written == Join({ Connect5Kept(), Publish5WithProperties(0x3AU, 1U) }));
	}
}


int main() {
	TestEveryChangePersists();
	TestNothingIsWrittenBeforeLoad();
	TestRebootResumesQoSOneAndQoSTwo();
	TestAddOutboundFailureLeavesTheRamUnchanged();
	TestSetOutboundStateFailureSetsThePersistenceStatus();
	TestClearKeepsTheIdentity();
	TestOversizedMessageIsOutOfRange();
	TestClientEbdbSessionStoreSurvivesAReopen();
	TestRebootResendsAQoSOneMessageWithItsProperties();
	return VhalCheck::Finish("TestClientEbdbSessionStore");
}
