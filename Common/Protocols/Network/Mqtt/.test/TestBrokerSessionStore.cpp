// The broker session store on its own (MQTT 3.1.1 sections 3.1.2.4, 4.1 and 4.3.3): the BrokerSessionStore concept at compile time, with a type that
// misses each member, NoBrokerSessionStore, and MemoryBrokerSessionStore with Find, Create and Discard, a full store, the subscriptions (replace, remove,
// full, and the order of the visits), the held QoS 2 identifiers (hold, release, full), and a handle that is reused only after its Discard.
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/BrokerSessionStore.h>
#include <Protocols/Network/Mqtt/MemoryBrokerSessionStore.h>
#include <Protocols/Network/Mqtt/NoBrokerSessionStore.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>


// The store of the tests: two sessions, three subscriptions of up to 8 bytes each, two held identifiers, and identifiers of up to 23 bytes.
using Store = Mqtt::MemoryBrokerSessionStore<2U, 3U, 8U, 2U>;


// The members of the concept, one at a time. Each class is the complete store with one member made private, so the name is not usable from outside
// and the concept does not hold (a member that is not accessible is not there for the concept). The store has no other member changed.
class MissingFind : public Store {
private:
	using Store::Find;
};


class MissingCreate : public Store {
private:
	using Store::Create;
};


class MissingDiscard : public Store {
private:
	using Store::Discard;
};


class MissingAddSubscription : public Store {
private:
	using Store::AddSubscription;
};


class MissingRemoveSubscription : public Store {
private:
	using Store::RemoveSubscription;
};


class MissingForEachSubscription : public Store {
private:
	using Store::ForEachSubscription;
};


class MissingHoldInbound : public Store {
private:
	using Store::HoldInbound;
};


class MissingReleaseInbound : public Store {
private:
	using Store::ReleaseInbound;
};


class MissingIsInboundHeld : public Store {
private:
	using Store::IsInboundHeld;
};


class MissingForEachInbound : public Store {
private:
	using Store::ForEachInbound;
};


// A store that says it keeps sessions but has none of the members.
class KeepsSessionWithoutMembers {
public:
	static constexpr bool keepsSession = true;
};


// A store whose keepsSession is not a bool constant.
class KeepsSessionNotBool {
public:
	static constexpr int keepsSession = 1;
};


// The concept, at compile time: the full store and the empty store satisfy it, and a store that misses one member or has the wrong flag does not.
static_assert(Mqtt::BrokerSessionStore<Store>, "MQTT: the full memory store must satisfy Mqtt::BrokerSessionStore");
static_assert(Mqtt::BrokerSessionStore<Mqtt::NoBrokerSessionStore>, "MQTT: the empty store must satisfy Mqtt::BrokerSessionStore");
static_assert(!Mqtt::NoBrokerSessionStore::keepsSession, "MQTT: the empty store keeps no session");
static_assert(Store::keepsSession, "MQTT: the memory store keeps sessions");
static_assert(!Mqtt::BrokerSessionStore<MissingFind>, "MQTT: a store without Find must not satisfy the concept");
static_assert(!Mqtt::BrokerSessionStore<MissingCreate>, "MQTT: a store without Create must not satisfy the concept");
static_assert(!Mqtt::BrokerSessionStore<MissingDiscard>, "MQTT: a store without Discard must not satisfy the concept");
static_assert(!Mqtt::BrokerSessionStore<MissingAddSubscription>, "MQTT: a store without AddSubscription must not satisfy the concept");
static_assert(!Mqtt::BrokerSessionStore<MissingRemoveSubscription>, "MQTT: a store without RemoveSubscription must not satisfy the concept");
static_assert(!Mqtt::BrokerSessionStore<MissingForEachSubscription>, "MQTT: a store without ForEachSubscription must not satisfy the concept");
static_assert(!Mqtt::BrokerSessionStore<MissingHoldInbound>, "MQTT: a store without HoldInbound must not satisfy the concept");
static_assert(!Mqtt::BrokerSessionStore<MissingReleaseInbound>, "MQTT: a store without ReleaseInbound must not satisfy the concept");
static_assert(!Mqtt::BrokerSessionStore<MissingIsInboundHeld>, "MQTT: a store without IsInboundHeld must not satisfy the concept");
static_assert(!Mqtt::BrokerSessionStore<MissingForEachInbound>, "MQTT: a store without ForEachInbound must not satisfy the concept");
static_assert(!Mqtt::BrokerSessionStore<KeepsSessionWithoutMembers>, "MQTT: a store that keeps sessions needs its members");
static_assert(!Mqtt::BrokerSessionStore<KeepsSessionNotBool>, "MQTT: keepsSession must be a bool constant");


// One subscription as a visit of ForEachSubscription saw it.
struct Visited {
	std::string filter;
	Mqtt::QualityOfService granted;
};


// The subscriptions of a session, in the order of the visits.
static std::vector<Visited> Subscriptions(const Store& store, std::size_t session) {
	std::vector<Visited> visited;
	store.ForEachSubscription(session, [&visited](std::string_view filter, Mqtt::QualityOfService granted) {
		visited.push_back(Visited{ std::string(filter), granted });
	});
	return visited;
}


// The held identifiers of a session, in the order of the visits.
static std::vector<uint16> Inbound(const Store& store, std::size_t session) {
	std::vector<uint16> held;
	store.ForEachInbound(session, [&held](uint16 packetIdentifier) {
		held.push_back(packetIdentifier);
	});
	return held;
}


// Creates a session and checks that it worked, for the tests that need one.
static std::size_t CreateSession(Store& store, std::string_view identifier) {
	Result<std::size_t> created = store.Create(identifier);
	VHAL_CHECK(created.IsOk());
	return created.Value();
}


// Find finds the session of an identifier and nothing else. Create gives an empty session, and it refuses an empty identifier, one that a session
// already holds, and one longer than the store holds (MemoryBrokerSessionStore.h, rule 4 of BrokerSessionStore.h).
static void TestFindCreateAndDiscard() {
	Store store;
	VHAL_CHECK(store.Find("a") == std::nullopt);

	std::size_t first = CreateSession(store, "a");
	VHAL_CHECK(store.Find("a") == first);
	VHAL_CHECK(store.Find("b") == std::nullopt);
	VHAL_CHECK(Subscriptions(store, first).empty());
	VHAL_CHECK(Inbound(store, first).empty());

	Result<std::size_t> again = store.Create("a");
	VHAL_CHECK(again.IsErr());
	VHAL_CHECK_EQ(again.Error(), ResultStatus::invalidParameter);

	Result<std::size_t> empty = store.Create("");
	VHAL_CHECK(empty.IsErr());
	VHAL_CHECK_EQ(empty.Error(), ResultStatus::invalidParameter);

	std::string longest(23U, 'x');
	std::string tooLong(24U, 'y');
	Result<std::size_t> tooLongCreate = store.Create(tooLong);
	VHAL_CHECK(tooLongCreate.IsErr());
	VHAL_CHECK_EQ(tooLongCreate.Error(), ResultStatus::outOfRange);
	VHAL_CHECK(store.Find(tooLong) == std::nullopt);
	VHAL_CHECK(store.Create(longest).IsOk());

	store.Discard(first);
	VHAL_CHECK(store.Find("a") == std::nullopt);
	VHAL_CHECK(store.Find(longest) != std::nullopt);
}


// A full store refuses a new session with filled, and keeps nothing. The sessions that it holds are unchanged.
static void TestFullStoreRefusesANewSession() {
	Store store;
	std::size_t first = CreateSession(store, "a");
	std::size_t second = CreateSession(store, "b");
	VHAL_CHECK(first != second);

	Result<std::size_t> refused = store.Create("c");
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK_EQ(refused.Error(), ResultStatus::filled);
	VHAL_CHECK(store.Find("c") == std::nullopt);
	VHAL_CHECK(store.Find("a") == first);
	VHAL_CHECK(store.Find("b") == second);
}


// The subscriptions: a filter that is identical is replaced with its new QoS, and keeps its place; a new filter is added at the end; a full session refuses
// a new filter with filled, but still replaces one of its own; a filter longer than the store holds is outOfRange; a removal keeps the order of the others.
static void TestSubscriptionsReplaceRemoveAndFull() {
	Store store;
	std::size_t session = CreateSession(store, "a");
	VHAL_CHECK_EQ(store.AddSubscription(session, "a/b", Mqtt::QualityOfService::AtLeastOnce), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddSubscription(session, "c", Mqtt::QualityOfService::AtMostOnce), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddSubscription(session, "d", Mqtt::QualityOfService::ExactlyOnce), ResultStatus::ok);

	// The replacement of "a/b" is at its place, with the new QoS, and the count does not change.
	VHAL_CHECK_EQ(store.AddSubscription(session, "a/b", Mqtt::QualityOfService::ExactlyOnce), ResultStatus::ok);
	std::vector<Visited> visited = Subscriptions(store, session);
	VHAL_CHECK_EQ(visited.size(), 3U);
	VHAL_CHECK(visited[0].filter == "a/b");
	VHAL_CHECK(visited[0].granted == Mqtt::QualityOfService::ExactlyOnce);
	VHAL_CHECK(visited[1].filter == "c");
	VHAL_CHECK(visited[2].filter == "d");

	// The session is full, so a new filter is refused and kept nowhere, while an identical one is still replaced.
	VHAL_CHECK_EQ(store.AddSubscription(session, "e", Mqtt::QualityOfService::AtMostOnce), ResultStatus::filled);
	VHAL_CHECK_EQ(Subscriptions(store, session).size(), 3U);
	VHAL_CHECK_EQ(store.AddSubscription(session, "c", Mqtt::QualityOfService::AtLeastOnce), ResultStatus::ok);
	VHAL_CHECK(Subscriptions(store, session)[1].granted == Mqtt::QualityOfService::AtLeastOnce);

	// A filter longer than the store holds (8 bytes here) is refused with outOfRange.
	VHAL_CHECK_EQ(store.AddSubscription(session, "abcdefghi", Mqtt::QualityOfService::AtMostOnce), ResultStatus::outOfRange);

	// Removing the first keeps the order of the others, and removing an absent filter does nothing.
	store.RemoveSubscription(session, "a/b");
	store.RemoveSubscription(session, "not-held");
	visited = Subscriptions(store, session);
	VHAL_CHECK_EQ(visited.size(), 2U);
	VHAL_CHECK(visited[0].filter == "c");
	VHAL_CHECK(visited[1].filter == "d");

	// The removed room is free again.
	VHAL_CHECK_EQ(store.AddSubscription(session, "e", Mqtt::QualityOfService::AtMostOnce), ResultStatus::ok);
	VHAL_CHECK_EQ(Subscriptions(store, session).size(), 3U);
}


// The held QoS 2 identifiers: identifier 0 and an identifier that is held are refused with invalidParameter, a full session refuses a new one with
// filled, IsInboundHeld is false for 0, and a release frees the entry so that a new one can take it.
static void TestInboundHoldReleaseAndFull() {
	Store store;
	std::size_t session = CreateSession(store, "a");
	VHAL_CHECK_EQ(store.HoldInbound(session, 0U), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(store.HoldInbound(session, 5U), ResultStatus::ok);
	VHAL_CHECK_EQ(store.HoldInbound(session, 5U), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(store.HoldInbound(session, 6U), ResultStatus::ok);
	VHAL_CHECK_EQ(store.HoldInbound(session, 7U), ResultStatus::filled);

	VHAL_CHECK(store.IsInboundHeld(session, 5U));
	VHAL_CHECK(store.IsInboundHeld(session, 6U));
	VHAL_CHECK(!store.IsInboundHeld(session, 7U));
	VHAL_CHECK(!store.IsInboundHeld(session, 0U));
	VHAL_CHECK_EQ(Inbound(store, session).size(), 2U);

	store.ReleaseInbound(session, 5U);
	store.ReleaseInbound(session, 9U);
	VHAL_CHECK(!store.IsInboundHeld(session, 5U));
	VHAL_CHECK(store.IsInboundHeld(session, 6U));
	VHAL_CHECK_EQ(store.HoldInbound(session, 7U), ResultStatus::ok);
	VHAL_CHECK(store.IsInboundHeld(session, 7U));
}


// A handle is valid until the Discard of its session. While both sessions are in use, a third one is refused, and after a Discard the next Create
// may take the freed handle, which the discarded session's members no longer answer for. The other session is unaffected.
static void TestHandleIsReusedOnlyAfterDiscard() {
	Store store;
	std::size_t first = CreateSession(store, "a");
	std::size_t second = CreateSession(store, "b");
	VHAL_CHECK_EQ(store.Create("c").Error(), ResultStatus::filled);

	VHAL_CHECK_EQ(store.AddSubscription(first, "x", Mqtt::QualityOfService::AtLeastOnce), ResultStatus::ok);
	VHAL_CHECK_EQ(store.HoldInbound(first, 3U), ResultStatus::ok);
	store.Discard(first);

	// The discarded handle answers for nothing, and it holds nothing of the old session.
	VHAL_CHECK_EQ(store.AddSubscription(first, "y", Mqtt::QualityOfService::AtMostOnce), ResultStatus::invalidParameter);
	VHAL_CHECK(!store.IsInboundHeld(first, 3U));
	VHAL_CHECK(Subscriptions(store, first).empty());

	std::size_t third = CreateSession(store, "c");
	VHAL_CHECK(third == first);
	VHAL_CHECK(store.Find("b") == second);
	VHAL_CHECK(Subscriptions(store, third).empty());
	VHAL_CHECK(Inbound(store, third).empty());
	VHAL_CHECK(Subscriptions(store, second).empty());
}


// The empty store does nothing: keepsSession is false, so the broker never calls it. This checks only the constants it has.
static void TestNoBrokerSessionStoreKeepsNothing() {
	VHAL_CHECK(!Mqtt::NoBrokerSessionStore::keepsSession);
}


int main() {
	TestFindCreateAndDiscard();
	TestFullStoreRefusesANewSession();
	TestSubscriptionsReplaceRemoveAndFull();
	TestInboundHoldReleaseAndFull();
	TestHandleIsReusedOnlyAfterDiscard();
	TestNoBrokerSessionStoreKeepsNothing();
	return VhalCheck::Finish("TestBrokerSessionStore");
}
