// The broker session store on its own (MQTT 3.1.1 sections 3.1.2.4, 4.1, 4.3.3, 4.4 and 4.6): the BrokerSessionStore concept at compile time, with a type that
// misses each member, NoBrokerSessionStore, and MemoryBrokerSessionStore with Find, Create and Discard, a full store, the subscriptions (replace, remove,
// full, and the order of the visits), the held QoS 2 identifiers (hold, release, full), and a handle that is reused only after its Discard. Part B: the
// messages (add and the order, the sent states by identifier, remove with its bytes, full by count and by bytes, outOfRange, the refusal of QoS 0), the
// visit of the sessions, and the sizes of the stores.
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
#include <span>
#include <string>
#include <string_view>
#include <vector>


// The store of the tests: two sessions, three subscriptions of up to 8 bytes each, two held identifiers, identifiers of up to 23 bytes, and the default
// messages of 8 per session and 512 bytes per session.
using Store = Mqtt::MemoryBrokerSessionStore<2U, 3U, 8U, 2U>;


// The store of the messages: two sessions, and three messages of up to 20 bytes together in each session, so that a count and a byte budget can each be full.
using MessageStore = Mqtt::MemoryBrokerSessionStore<2U, 3U, 8U, 2U, 23U, 3U, 20U>;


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


class MissingAddMessage : public Store {
private:
	using Store::AddMessage;
};


class MissingGetMessageCount : public Store {
private:
	using Store::GetMessageCount;
};


class MissingGetMessage : public Store {
private:
	using Store::GetMessage;
};


class MissingMarkMessageSent : public Store {
private:
	using Store::MarkMessageSent;
};


class MissingGetMessageState : public Store {
private:
	using Store::GetMessageState;
};


class MissingSetMessageState : public Store {
private:
	using Store::SetMessageState;
};


class MissingRemoveMessage : public Store {
private:
	using Store::RemoveMessage;
};


class MissingGetInFlightMessageCount : public Store {
private:
	using Store::GetInFlightMessageCount;
};


class MissingForEachSession : public Store {
private:
	using Store::ForEachSession;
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
static_assert(Mqtt::BrokerSessionStore<MessageStore>, "MQTT: the message store must satisfy Mqtt::BrokerSessionStore");
static_assert(!Mqtt::BrokerSessionStore<MissingAddMessage>, "MQTT: a store without AddMessage must not satisfy the concept");
static_assert(!Mqtt::BrokerSessionStore<MissingGetMessageCount>, "MQTT: a store without GetMessageCount must not satisfy the concept");
static_assert(!Mqtt::BrokerSessionStore<MissingGetMessage>, "MQTT: a store without GetMessage must not satisfy the concept");
static_assert(!Mqtt::BrokerSessionStore<MissingMarkMessageSent>, "MQTT: a store without MarkMessageSent must not satisfy the concept");
static_assert(!Mqtt::BrokerSessionStore<MissingGetMessageState>, "MQTT: a store without GetMessageState must not satisfy the concept");
static_assert(!Mqtt::BrokerSessionStore<MissingSetMessageState>, "MQTT: a store without SetMessageState must not satisfy the concept");
static_assert(!Mqtt::BrokerSessionStore<MissingRemoveMessage>, "MQTT: a store without RemoveMessage must not satisfy the concept");
static_assert(!Mqtt::BrokerSessionStore<MissingGetInFlightMessageCount>, "MQTT: a store without GetInFlightMessageCount must not satisfy the concept");
static_assert(!Mqtt::BrokerSessionStore<MissingForEachSession>, "MQTT: a store without ForEachSession must not satisfy the concept");
static_assert(sizeof(void*) != 8U || sizeof(Mqtt::MemoryBrokerSessionStore<1U, 1U, 8U, 1U>) == 792U, "MQTT: the store of one session with the defaults is 792 bytes");
static_assert(sizeof(void*) != 8U || sizeof(Mqtt::MemoryBrokerSessionStore<2U, 4U, 32U, 2U>) == 1920U, "MQTT: the store of two sessions is 1920 bytes");
static_assert(sizeof(void*) != 8U || sizeof(Mqtt::MemoryBrokerSessionStore<4U, 8U, 32U, 2U>) == 4608U, "MQTT: the store of four sessions is 4608 bytes");
static_assert(sizeof(void*) != 8U || sizeof(Mqtt::MemoryBrokerSessionStore<2U, 4U, 32U, 2U, 23U, 2U, 64U>) == 736U, "MQTT: the store of two messages of 64 bytes is 736 bytes");
static_assert(sizeof(void*) != 8U || sizeof(Mqtt::MemoryBrokerSessionStore<2U, 4U, 32U, 2U, 23U, 4U, 128U>) == 960U, "MQTT: the store of four messages of 128 bytes is 960 bytes");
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
template <typename StoreType>
static std::size_t CreateSession(StoreType& store, std::string_view identifier) {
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


// A queued message with the topic and the payload of the text, at the QoS given. Its views are of string literals, which live for the whole run.
static Mqtt::BrokerMessage Queued(std::string_view topic, std::string_view payload, Mqtt::QualityOfService quality) {
	Mqtt::BrokerMessage message;
	message.quality = quality;
	message.topic = topic;
	message.payload = std::span<const uint8>(reinterpret_cast<const uint8*>(payload.data()), payload.size());
	return message;
}


// One message as the store returns it, with its topic and payload copied out of the store's views.
struct Held {
	std::string topic;
	std::string payload;
	uint16 packetIdentifier;
	Mqtt::BrokerMessageState state;
	Mqtt::QualityOfService quality;
	bool retain;
};


// The messages of a session, in the order of the handles.
static std::vector<Held> Messages(const MessageStore& store, std::size_t session) {
	std::vector<Held> held;
	std::size_t count = store.GetMessageCount(session);
	for (std::size_t position = 0U; position < count; position++) {
		Mqtt::BrokerMessage message = store.GetMessage(session, position);
		Held copy;
		copy.topic = std::string(message.topic);
		copy.payload = std::string(reinterpret_cast<const char*>(message.payload.data()), message.payload.size());
		copy.packetIdentifier = message.packetIdentifier;
		copy.state = message.state;
		copy.quality = message.quality;
		copy.retain = message.retain;
		held.push_back(copy);
	}

	return held;
}


// Adds three messages to a session, "a/1", "a/2" and "a/3", with one byte of payload each: 3 bytes of topic and 1 of payload, so 12 bytes together.
static void AddThreeMessages(MessageStore& store, std::size_t session) {
	VHAL_CHECK_EQ(store.AddMessage(session, Queued("a/1", "x", Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddMessage(session, Queued("a/2", "y", Mqtt::QualityOfService::ExactlyOnce)), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddMessage(session, Queued("a/3", "z", Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::ok);
}


// Messages are kept in the order they were added, with a copy of the topic and the payload, and the handle of each is its position (rule 12, rule 13).
// A QoS 0 message, a message that is not queued, and one with an identifier are refused with invalidParameter, and so is a handle that is not in use.
static void TestMessagesAddAndEnumerateInOrder() {
	MessageStore store;
	std::size_t session = CreateSession(store, "a");
	AddThreeMessages(store, session);

	VHAL_CHECK_EQ(store.GetMessageCount(session), 3U);
	VHAL_CHECK_EQ(store.GetInFlightMessageCount(session), 0U);
	std::vector<Held> held = Messages(store, session);
	VHAL_CHECK_EQ(held.size(), 3U);
	VHAL_CHECK(held[0].topic == "a/1");
	VHAL_CHECK(held[1].topic == "a/2");
	VHAL_CHECK(held[2].topic == "a/3");
	VHAL_CHECK(held[1].payload == "y");
	VHAL_CHECK(held[0].state == Mqtt::BrokerMessageState::queued);
	VHAL_CHECK(held[0].packetIdentifier == 0U);
	VHAL_CHECK(held[1].quality == Mqtt::QualityOfService::ExactlyOnce);
	VHAL_CHECK(store.GetMessage(session, 1U).messageHandle == 1U);
	VHAL_CHECK(store.GetMessage(session, 3U).topic.empty());

	VHAL_CHECK_EQ(store.AddMessage(session, Queued("q", "p", Mqtt::QualityOfService::AtMostOnce)), ResultStatus::invalidParameter);
	Mqtt::BrokerMessage sent = Queued("q", "p", Mqtt::QualityOfService::AtLeastOnce);
	sent.state = Mqtt::BrokerMessageState::awaitingAcknowledge;
	VHAL_CHECK_EQ(store.AddMessage(session, sent), ResultStatus::invalidParameter);
	Mqtt::BrokerMessage numbered = Queued("q", "p", Mqtt::QualityOfService::AtLeastOnce);
	numbered.packetIdentifier = 4U;
	VHAL_CHECK_EQ(store.AddMessage(session, numbered), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(store.AddMessage(5U, Queued("q", "p", Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(store.GetMessageCount(5U), 0U);
	VHAL_CHECK_EQ(store.GetMessageCount(session), 3U);
}


// MarkMessageSent takes a queued message to a sent state with an identifier that no other message holds, and refuses the rest (rule 14). The identifier
// then finds the message's state (rule 15), SetMessageState changes it, and RemoveMessage frees it and keeps the order of the others (rule 12).
static void TestMarkSentFindSetAndRemove() {
	MessageStore store;
	std::size_t session = CreateSession(store, "a");
	AddThreeMessages(store, session);

	VHAL_CHECK_EQ(store.MarkMessageSent(session, 1U, 7U, Mqtt::BrokerMessageState::awaitingAcknowledge), ResultStatus::ok);
	VHAL_CHECK_EQ(store.MarkMessageSent(session, 0U, 8U, Mqtt::BrokerMessageState::awaitingReceived), ResultStatus::ok);
	VHAL_CHECK_EQ(store.MarkMessageSent(session, 2U, 7U, Mqtt::BrokerMessageState::awaitingAcknowledge), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(store.MarkMessageSent(session, 2U, 0U, Mqtt::BrokerMessageState::awaitingAcknowledge), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(store.MarkMessageSent(session, 2U, 9U, Mqtt::BrokerMessageState::queued), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(store.MarkMessageSent(session, 2U, 9U, Mqtt::BrokerMessageState::awaitingComplete), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(store.MarkMessageSent(session, 1U, 9U, Mqtt::BrokerMessageState::awaitingReceived), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(store.MarkMessageSent(session, 3U, 9U, Mqtt::BrokerMessageState::awaitingReceived), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(store.MarkMessageSent(5U, 0U, 9U, Mqtt::BrokerMessageState::awaitingReceived), ResultStatus::invalidParameter);

	VHAL_CHECK(store.GetMessageState(session, 7U) == Mqtt::BrokerMessageState::awaitingAcknowledge);
	VHAL_CHECK(store.GetMessageState(session, 8U) == Mqtt::BrokerMessageState::awaitingReceived);
	VHAL_CHECK(store.GetMessageState(session, 0U) == std::nullopt);
	VHAL_CHECK(store.GetMessageState(session, 9U) == std::nullopt);
	VHAL_CHECK_EQ(store.GetInFlightMessageCount(session), 2U);

	store.SetMessageState(session, 8U, Mqtt::BrokerMessageState::awaitingComplete);
	store.SetMessageState(session, 8U, Mqtt::BrokerMessageState::queued);
	store.SetMessageState(session, 9U, Mqtt::BrokerMessageState::awaitingComplete);
	VHAL_CHECK(store.GetMessageState(session, 8U) == Mqtt::BrokerMessageState::awaitingComplete);

	store.RemoveMessage(session, 7U);
	store.RemoveMessage(session, 9U);
	VHAL_CHECK(store.GetMessageState(session, 7U) == std::nullopt);
	VHAL_CHECK_EQ(store.GetMessageCount(session), 2U);
	std::vector<Held> held = Messages(store, session);
	VHAL_CHECK(held[0].topic == "a/1");
	VHAL_CHECK(held[0].payload == "x");
	VHAL_CHECK(held[0].packetIdentifier == 8U);
	VHAL_CHECK(held[1].topic == "a/3");
	VHAL_CHECK(held[1].payload == "z");
	VHAL_CHECK(held[1].state == Mqtt::BrokerMessageState::queued);
	VHAL_CHECK_EQ(store.GetInFlightMessageCount(session), 1U);

	// The freed identifier can be taken again by the queued message.
	VHAL_CHECK_EQ(store.MarkMessageSent(session, 1U, 7U, Mqtt::BrokerMessageState::awaitingAcknowledge), ResultStatus::ok);
	VHAL_CHECK(Messages(store, session)[1].payload == "z");
}


// A session is full by count when it holds MessagesPerSession messages, and by bytes when the topics and payloads of its messages leave no room for
// the new one. A message that is larger than the whole byte budget is outOfRange, checked first (rule 11). Each is refused with its own result, and keeps nothing.
static void TestMessagesFullByCountAndByBytes() {
	MessageStore store;
	std::size_t full = CreateSession(store, "count");
	AddThreeMessages(store, full);
	VHAL_CHECK_EQ(store.AddMessage(full, Queued("a/4", "w", Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::filled);
	VHAL_CHECK_EQ(store.GetMessageCount(full), 3U);

	// The bytes are full at 16 of 20 with one message, so a 6-byte message is filled by bytes while the count has room, and a 21-byte one is outOfRange.
	std::size_t bytes = CreateSession(store, "bytes");
	VHAL_CHECK_EQ(store.AddMessage(bytes, Queued("abcdefgh", "ijklmnop", Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddMessage(bytes, Queued("kl", "mnop", Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::filled);
	VHAL_CHECK_EQ(store.AddMessage(bytes, Queued("abcdefghijklmnopqrstu", "", Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(store.GetMessageCount(bytes), 1U);
	VHAL_CHECK(Messages(store, bytes)[0].payload == "ijklmnop");

	// The full session stays full, and another session with room takes a short message. The store has two sessions, so the bytes one is discarded first.
	VHAL_CHECK_EQ(store.AddMessage(full, Queued("a", "", Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::filled);
	store.Discard(bytes);
	std::size_t room = CreateSession(store, "room");
	VHAL_CHECK_EQ(store.AddMessage(room, Queued("a", "", Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::ok);
}


// Removing a message frees its bytes for the next one (rule 12): the later bytes move down, so a message after the removed one keeps its text.
static void TestRemovedBytesAreFreedForTheNextMessage() {
	MessageStore store;
	std::size_t session = CreateSession(store, "a");
	VHAL_CHECK_EQ(store.AddMessage(session, Queued("ab", "cdef", Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::ok);
	VHAL_CHECK_EQ(store.AddMessage(session, Queued("gh", "ij", Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::ok);
	VHAL_CHECK_EQ(store.MarkMessageSent(session, 0U, 1U, Mqtt::BrokerMessageState::awaitingAcknowledge), ResultStatus::ok);
	store.RemoveMessage(session, 1U);
	VHAL_CHECK_EQ(store.GetMessageCount(session), 1U);
	VHAL_CHECK(Messages(store, session)[0].topic == "gh");
	VHAL_CHECK(Messages(store, session)[0].payload == "ij");

	VHAL_CHECK_EQ(store.AddMessage(session, Queued("kl", "mnopqrst", Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::ok);
	std::vector<Held> held = Messages(store, session);
	VHAL_CHECK_EQ(held.size(), 2U);
	VHAL_CHECK(held[1].topic == "kl");
	VHAL_CHECK(held[1].payload == "mnopqrst");
	VHAL_CHECK(held[0].payload == "ij");
}


// Discard frees the messages with the rest of the session, and a handle that is reused starts with none (rule 16). A session that is not in use has no messages.
static void TestDiscardFreesTheMessages() {
	MessageStore store;
	std::size_t first = CreateSession(store, "a");
	AddThreeMessages(store, first);
	VHAL_CHECK_EQ(store.MarkMessageSent(first, 0U, 5U, Mqtt::BrokerMessageState::awaitingReceived), ResultStatus::ok);
	store.Discard(first);
	VHAL_CHECK_EQ(store.GetMessageCount(first), 0U);
	VHAL_CHECK_EQ(store.GetInFlightMessageCount(first), 0U);
	VHAL_CHECK(store.GetMessageState(first, 5U) == std::nullopt);

	std::size_t again = CreateSession(store, "b");
	VHAL_CHECK(again == first);
	VHAL_CHECK_EQ(store.GetMessageCount(again), 0U);
	AddThreeMessages(store, again);
	VHAL_CHECK_EQ(store.GetMessageCount(again), 3U);
}


// ForEachSession visits the sessions in use, in the order of their handles, with the identifier of each (rule 17).
static void TestForEachSessionVisitsTheSessionsInUse() {
	MessageStore store;
	std::size_t first = CreateSession(store, "a");
	CreateSession(store, "b");
	store.Discard(first);
	CreateSession(store, "c");

	std::vector<std::string> visited;
	store.ForEachSession([&visited](std::size_t session, std::string_view identifier) {
		visited.push_back(std::to_string(session) + ":" + std::string(identifier));
	});
	VHAL_CHECK_EQ(visited.size(), 2U);
	VHAL_CHECK(visited[0] == "0:c");
	VHAL_CHECK(visited[1] == "1:b");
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
	TestMessagesAddAndEnumerateInOrder();
	TestMarkSentFindSetAndRemove();
	TestMessagesFullByCountAndByBytes();
	TestRemovedBytesAreFreedForTheNextMessage();
	TestDiscardFreesTheMessages();
	TestForEachSessionVisitsTheSessionsInUse();
	TestNoBrokerSessionStoreKeepsNothing();
	return VhalCheck::Finish("TestBrokerSessionStore");
}
