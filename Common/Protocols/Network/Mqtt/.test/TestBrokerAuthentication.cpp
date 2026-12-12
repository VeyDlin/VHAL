// The authentication and the authorization of the MQTT broker over FakeListener and a fake clock (MQTT 3.1.1 sections 3.1.4, 3.2.2.3, 3.3.5, 3.9.3
// and 5.4). The concepts are checked at compile time. StaticCredentials decides each case of a login: a match, a wrong password, a password that is
// a prefix of the stored one, a longer one, a missing user name and a missing password, and a Client Identifier that the entry does not bind to
// the login. TopicPrefixAuthorizer keeps a client to its own topics, and
// its wildcard filters. A CONNECT that is refused gets CONNACK 0x04 or 0x05 and is closed, and a refused client does not take over. A SUBSCRIBE gets
// 0x80 for each refused filter and 0x00 for the others. A refused PUBLISH is acknowledged, and it is dropped: it is not routed, not stored and not
// given to the handler. A will whose topic is refused is refused at CONNECT. The application's Publish is not checked. The statistics count each
// refusal. With the modules off, nothing is checked and the size of the broker is the one of the tripwire. These are correctness and regression
// checks; they do not test an attack.
#include "FakeListener.h"
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerAuthentication.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/ConnectPacket.h>
#include <Protocols/Network/Mqtt/MemoryRetainedStore.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>


static uint32 authNowMs = 0U;


static uint32 AuthNowMs() {
	return authNowMs;
}


// The users of the tests: alice with secret, and bob with hunter2, each bound to the Client Identifier of its user name (an empty identifier in the
// entry). The device has an explicit Client Identifier, sensor-7, which is not its user name.
inline constexpr std::array<Mqtt::Credential, 2U> authUsers{ { { "alice", "secret", "" }, { "bob", "hunter2", "" } } };
using AuthCredentials = Mqtt::StaticCredentials<2U, authUsers>;
inline constexpr std::array<Mqtt::Credential, 1U> deviceUsers{ { { "device", "token", "sensor-7" } } };
using DeviceCredentials = Mqtt::StaticCredentials<1U, deviceUsers>;


// An authenticator that answers a code that the spec does not list for a refusal (0x03), so the broker must send 0x05 instead.
class AnswersUnavailable {
public:
	Mqtt::ConnectReturnCode Authenticate(std::string_view, std::optional<std::string_view>, std::optional<std::span<const uint8>>) {
		return Mqtt::ConnectReturnCode::ServerUnavailable;
	}
};


// Concept shapes that do not satisfy either concept: a class with no members, one whose Authenticate returns bool, and a class with the wrong
// authorizer name.
class NoMembers {
};


class BoolAuthenticator {
public:
	bool Authenticate(std::string_view, std::optional<std::string_view>, std::optional<std::span<const uint8>>) {
		return true;
	}
};


static_assert(Mqtt::Authenticator<AuthCredentials>, "StaticCredentials must satisfy Mqtt::Authenticator");
static_assert(Mqtt::Authenticator<AnswersUnavailable>, "AnswersUnavailable must satisfy Mqtt::Authenticator");
static_assert(Mqtt::Authorizer<Mqtt::TopicPrefixAuthorizer>, "TopicPrefixAuthorizer must satisfy Mqtt::Authorizer");
static_assert(!Mqtt::Authenticator<NoMembers>, "A class with no Authenticate must not satisfy Mqtt::Authenticator");
static_assert(!Mqtt::Authenticator<BoolAuthenticator>, "An Authenticate that returns bool must not satisfy Mqtt::Authenticator");
static_assert(!Mqtt::Authenticator<Mqtt::TopicPrefixAuthorizer>, "An authorizer must not satisfy Mqtt::Authenticator");
static_assert(!Mqtt::Authorizer<AuthCredentials>, "An authenticator must not satisfy Mqtt::Authorizer");
static_assert(!Mqtt::Authorizer<NoMembers>, "A class with no MayPublish must not satisfy Mqtt::Authorizer");
static_assert(std::is_empty_v<Mqtt::NoAuthenticator>, "The module-off authenticator must be an empty class");
static_assert(std::is_empty_v<Mqtt::NoAuthorizer>, "The module-off authorizer must be an empty class");


using AuthListener = FakeListener<4U>;


// The broker with every module the authorization tests need: the retained store, the will, the credentials and the prefix authorizer.
using GuardedBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<AuthListener>()
		.Clock<&AuthNowMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.Retained<Mqtt::MemoryRetainedStore<8U, 32U, 64U>>()
		.Will()
		.Authenticator<AuthCredentials>()
		.Authorizer<Mqtt::TopicPrefixAuthorizer>();
}>;


// The broker whose authenticator answers 0x03, and that has no other module.
using UnavailableBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<AuthListener>().Clock<&AuthNowMs>().IdleWait(1U).Authenticator<AnswersUnavailable>();
}>;


// A broker with every policy off. Its size is the tripwire of the retained module, since the same settings are built.
using PlainBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<AuthListener>().Clock<&AuthNowMs>();
}>;


// The size of a broker with the policies off is the one that TestBrokerRetained.cpp measures (3232 bytes on a 64-bit host), and its statistics
// hold the ten counts of the core, with no count of a policy.
static_assert(sizeof(void*) != 8U || sizeof(PlainBroker) == 3232U, "MQTT: a broker without the policies must keep its size of 3232 bytes");
static_assert(sizeof(void*) != 8U || sizeof(PlainBroker::Statistics) == 10U * sizeof(uint32), "MQTT: the statistics of a broker without policies hold only the core counts");
static_assert(sizeof(void*) != 8U || sizeof(GuardedBroker::Statistics) > sizeof(PlainBroker::Statistics), "MQTT: the statistics of a guarded broker hold the policy counts");


// The message handler's record of the last message, and the number of calls.
static uint32 handlerCalls = 0U;
static std::string recordedTopic;
static std::string recordedIdentifier;
static bool recordedRetain = false;


static void RecordMessage(const GuardedBroker::Message& message) {
	handlerCalls++;
	recordedTopic = std::string(message.topic);
	recordedIdentifier = std::string(message.clientIdentifier);
	recordedRetain = message.retain;
}


static void AttachAuthClock(AuthListener& listener) {
	listener.clockMs = &authNowMs;
	for (FakeTransport& transport : listener.connections) {
		transport.clockMs = &authNowMs;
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


// Appends a UTF-8 string or a binary field with its two-byte length (MQTT 3.1.1 section 1.5.3).
static void AppendText(std::vector<uint8>& target, std::string_view text) {
	target.push_back(static_cast<uint8>(text.size() >> 8U));
	target.push_back(static_cast<uint8>(text.size() & 0xFFU));
	target.insert(target.end(), text.begin(), text.end());
}


// A CONNECT with Clean Session 1 and a Keep Alive of 60 seconds. The user name and the password are sent when they are given, and a will when
// willTopic is given, with the payload "gone" and the retain flag given (MQTT 3.1.1 section 3.1.2).
static std::vector<uint8> ConnectWith(std::string_view identifier, std::optional<std::string_view> userName, std::optional<std::string_view> password,
	std::optional<std::string_view> willTopic = std::nullopt, bool willRetain = false) {
	uint8 flags = 0x02U;
	if (willTopic.has_value()) {
		flags = static_cast<uint8>(flags | 0x04U);
		if (willRetain) {
			flags = static_cast<uint8>(flags | 0x20U);
		}
	}

	if (userName.has_value()) {
		flags = static_cast<uint8>(flags | 0x80U);
	}

	if (password.has_value()) {
		flags = static_cast<uint8>(flags | 0x40U);
	}

	std::vector<uint8> body = Bytes({ 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, flags, 0x00U, 0x3CU });
	AppendText(body, identifier);
	if (willTopic.has_value()) {
		AppendText(body, *willTopic);
		AppendText(body, "gone");
	}

	if (userName.has_value()) {
		AppendText(body, *userName);
	}

	if (password.has_value()) {
		AppendText(body, *password);
	}

	return Concat(Bytes({ 0x10U, static_cast<uint8>(body.size()) }), body);
}


// A CONNACK with Session Present 0 and the return code given (MQTT 3.1.1 section 3.2).
static std::vector<uint8> Connack(uint8 code) {
	return Bytes({ 0x20U, 0x02U, 0x00U, code });
}


// A SUBSCRIBE of the filters, each with Requested QoS 0 (MQTT 3.1.1 section 3.8).
static std::vector<uint8> Subscribe(uint16 identifier, std::initializer_list<std::string_view> filters) {
	std::vector<uint8> body = Bytes({ static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
	for (std::string_view filter : filters) {
		AppendText(body, filter);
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
	std::vector<uint8> body;
	AppendText(body, topic);
	if ((flags & 0x06U) != 0U) {
		body.push_back(static_cast<uint8>(identifier >> 8U));
		body.push_back(static_cast<uint8>(identifier & 0xFFU));
	}

	body.insert(body.end(), payload.begin(), payload.end());
	return Concat(Bytes({ static_cast<uint8>(0x30U | flags), static_cast<uint8>(body.size()) }), body);
}


// A PUBACK with the packet identifier (MQTT 3.1.1 section 3.4).
static std::vector<uint8> Puback(uint16 identifier) {
	return Bytes({ 0x40U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
}


// Queues the CONNECT of a client. Its connection is the next one that the listener hands out.
static std::size_t ConnectClient(AuthListener& listener, const std::vector<uint8>& connectBytes) {
	std::size_t index = listener.offeredCount;
	listener.Offer();
	listener.connections[index].Queue(connectBytes);
	return index;
}


// Queues bytes on the connection of a client.
static void Queue(AuthListener& listener, std::size_t index, const std::vector<uint8>& bytes) {
	listener.connections[index].Queue(bytes);
}


// Serves the broker for one Poll of 50 ms on the fake clock, so the queued bytes are handled.
template <typename BrokerType>
static void Serve(BrokerType& broker) {
	VHAL_CHECK_EQ(broker.Poll(50U), ResultStatus::ok);
}


// The result of an authenticator for a login with the Client Identifier given, and with the password given as text when it is present.
template <typename CredentialsType>
static Mqtt::ConnectReturnCode LoginAs(CredentialsType& credentials, std::string_view identifier, std::optional<std::string_view> userName,
	std::optional<std::string_view> password) {
	std::optional<std::span<const uint8>> bytes;
	if (password.has_value()) {
		bytes = AsBytes(*password);
	}

	return credentials.Authenticate(identifier, userName, bytes);
}


// The result of an authenticator for a login whose Client Identifier is the user name, which is the one that the entries of AuthCredentials allow.
// A login with no user name gets "client", which no entry allows.
static Mqtt::ConnectReturnCode Login(AuthCredentials& credentials, std::optional<std::string_view> userName, std::optional<std::string_view> password) {
	return LoginAs(credentials, userName.value_or("client"), userName, password);
}


// The concept's cases of a login: a match of each user, a wrong password, a password that is a prefix of the stored one, a longer password, a
// missing user name, a missing password, an unknown user name, a password of the other user, and an empty password. Each case that does not match
// gets BadUserNameOrPassword (0x04).
static void TestStaticCredentialsDecideEachLogin() {
	AuthCredentials credentials;
	VHAL_CHECK(Login(credentials, "alice", "secret") == Mqtt::ConnectReturnCode::Accepted);
	VHAL_CHECK(Login(credentials, "bob", "hunter2") == Mqtt::ConnectReturnCode::Accepted);
	VHAL_CHECK(Login(credentials, "alice", "wrong") == Mqtt::ConnectReturnCode::BadUserNameOrPassword);
	VHAL_CHECK(Login(credentials, "alice", "secre") == Mqtt::ConnectReturnCode::BadUserNameOrPassword);
	VHAL_CHECK(Login(credentials, "alice", "secrets") == Mqtt::ConnectReturnCode::BadUserNameOrPassword);
	VHAL_CHECK(Login(credentials, std::nullopt, "secret") == Mqtt::ConnectReturnCode::BadUserNameOrPassword);
	VHAL_CHECK(Login(credentials, "alice", std::nullopt) == Mqtt::ConnectReturnCode::BadUserNameOrPassword);
	VHAL_CHECK(Login(credentials, "carol", "secret") == Mqtt::ConnectReturnCode::BadUserNameOrPassword);
	VHAL_CHECK(Login(credentials, "alice", "hunter2") == Mqtt::ConnectReturnCode::BadUserNameOrPassword);
	VHAL_CHECK(Login(credentials, "alice", "") == Mqtt::ConnectReturnCode::BadUserNameOrPassword);
}


// The rule of the prefix: a client publishes and subscribes under "<clientIdentifier>/" only. A wildcard filter is granted when it begins with that
// prefix, so "+/x" and "#" are refused for every client, and "alice/+/x" is granted to alice only. A Client Identifier with "/", "+" or "#", or an
// empty one, is refused everything.
static void TestTopicPrefixAuthorizerKeepsEachClientToItsTopics() {
	Mqtt::TopicPrefixAuthorizer authorizer;
	VHAL_CHECK(authorizer.MayPublish("alice", "alice/temp"));
	VHAL_CHECK(!authorizer.MayPublish("alice", "bob/temp"));
	VHAL_CHECK(!authorizer.MayPublish("alice", "alice"));
	VHAL_CHECK(!authorizer.MayPublish("alice", "alicex/temp"));
	VHAL_CHECK(authorizer.MaySubscribe("alice", "alice/#"));
	VHAL_CHECK(authorizer.MaySubscribe("alice", "alice/+/x"));
	VHAL_CHECK(!authorizer.MaySubscribe("alice", "+/x"));
	VHAL_CHECK(!authorizer.MaySubscribe("alice", "#"));
	VHAL_CHECK(!authorizer.MaySubscribe("alice", "bob/#"));
	VHAL_CHECK(!authorizer.MaySubscribe("alice", "alice"));
	VHAL_CHECK(!authorizer.MaySubscribe("alice", "+"));
	VHAL_CHECK(authorizer.MaySubscribe("a", "a/b/x"));
	VHAL_CHECK(!authorizer.MaySubscribe("a/b", "a/b/x"));
	VHAL_CHECK(!authorizer.MaySubscribe("+", "+/x"));
	VHAL_CHECK(!authorizer.MaySubscribe("#", "#/x"));
	VHAL_CHECK(!authorizer.MayPublish("", "/x"));
}


// A CONNECT with a wrong password gets CONNACK 0x04 and the connection is closed, with no packet after the CONNACK.
static void TestRefusedLoginGetsCodeFourAndIsClosed() {
	authNowMs = 0U;
	AuthListener listener;
	AttachAuthClock(listener);
	GuardedBroker broker(listener);

	std::size_t client = ConnectClient(listener, ConnectWith("alice", "alice", "wrong"));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[client].written, Connack(0x04U)));
	VHAL_CHECK(!listener.connections[client].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().refused, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().accepted, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().authenticationRefusals, 1U);
}


// A refused CONNECT with the identifier of a connected client does not take that client over: the connected client keeps its connection, and it
// gets no packet from the refused one.
static void TestRefusedClientDoesNotTakeOver() {
	authNowMs = 0U;
	AuthListener listener;
	AttachAuthClock(listener);
	GuardedBroker broker(listener);

	std::size_t first = ConnectClient(listener, ConnectWith("alice", "alice", "secret"));
	Serve(broker);
	std::size_t second = ConnectClient(listener, ConnectWith("alice", "alice", "wrong"));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[first].written, Connack(0x00U)));
	VHAL_CHECK(listener.connections[first].IsOpen());
	VHAL_CHECK_EQ(listener.connections[first].closeCount, 0);
	VHAL_CHECK(SameBytes(listener.connections[second].written, Connack(0x04U)));
	VHAL_CHECK(!listener.connections[second].IsOpen());
	VHAL_CHECK_EQ(broker.GetClientCount(), 1U);
}


// An authenticator that returns a code outside 0x00, 0x04 and 0x05 is refused with 0x05, and the connection is closed.
static void TestUnknownAuthenticatorResultBecomesCodeFive() {
	authNowMs = 0U;
	AuthListener listener;
	AttachAuthClock(listener);
	UnavailableBroker broker(listener);

	std::size_t client = ConnectClient(listener, ConnectWith("alice", std::nullopt, std::nullopt));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[client].written, Connack(0x05U)));
	VHAL_CHECK(!listener.connections[client].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().authenticationRefusals, 1U);
}


// A CONNECT with the right user name and password is accepted, and a client that logs in can then subscribe to its own topics.
static void TestAcceptedLoginIsServed() {
	authNowMs = 0U;
	AuthListener listener;
	AttachAuthClock(listener);
	GuardedBroker broker(listener);

	std::size_t client = ConnectClient(listener, ConnectWith("bob", "bob", "hunter2"));
	Queue(listener, client, Subscribe(4U, { "bob/#" }));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[client].written, Concat(Connack(0x00U), Suback(4U, { 0x00U }))));
	VHAL_CHECK_EQ(broker.GetStatistics().accepted, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().authenticationRefusals, 0U);
}


// A SUBSCRIBE with one granted filter and one refused filter gets 0x00 and 0x80 in the order of the filters (MQTT-3.9.3-1). The filters that are
// refused by the policy are counted, and they are not counted as invalid. A wildcard filter that begins with another client's name, or with a
// wildcard, is refused too.
static void TestSubscribeRefusesOnlyThePolicyFilters() {
	authNowMs = 0U;
	AuthListener listener;
	AttachAuthClock(listener);
	GuardedBroker broker(listener);

	std::size_t client = ConnectClient(listener, ConnectWith("alice", "alice", "secret"));
	Queue(listener, client, Subscribe(9U, { "alice/a", "bob/a", "+/x", "#" }));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[client].written, Concat(Connack(0x00U), Suback(9U, { 0x00U, 0x80U, 0x80U, 0x80U }))));
	VHAL_CHECK_EQ(broker.GetStatistics().subscribePolicyRefusals, 3U);
	VHAL_CHECK_EQ(broker.GetStatistics().subscribeRefusals, 0U);
}


// A PUBLISH that the authorizer refuses is acknowledged as usual, and then it is dropped. Bob subscribes to bob/#, and alice publishes to bob/x,
// which her policy refuses. The QoS 0 message gets no answer, and the QoS 1 message gets its PUBACK. Neither is routed, neither reaches the
// handler, and neither is stored: the retained message of bob/x that the application made stays, and an empty payload from alice does not remove
// it. A later subscriber gets the old retained message.
static void TestRefusedPublishIsAcknowledgedAndDropped() {
	authNowMs = 0U;
	handlerCalls = 0U;
	AuthListener listener;
	AttachAuthClock(listener);
	GuardedBroker broker(listener);
	broker.SetMessageHandler(&RecordMessage);

	std::size_t bob = ConnectClient(listener, ConnectWith("bob", "bob", "hunter2"));
	Queue(listener, bob, Subscribe(2U, { "bob/#" }));
	Serve(broker);

	VHAL_CHECK_EQ(broker.Publish("bob/x", AsBytes("old"), true), ResultStatus::ok);

	std::size_t alice = ConnectClient(listener, ConnectWith("alice", "alice", "secret"));
	Queue(listener, alice, PublishBytes(0x01U, "bob/x", 0U, "new"));
	Queue(listener, alice, PublishBytes(0x03U, "bob/x", 7U, ""));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[alice].written, Concat(Connack(0x00U), Puback(7U))));
	VHAL_CHECK(SameBytes(listener.connections[bob].written,
		Concat(Concat(Connack(0x00U), Suback(2U, { 0x00U })), PublishBytes(0x00U, "bob/x", 0U, "old"))));
	VHAL_CHECK_EQ(handlerCalls, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().publishPolicyDrops, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesReceived, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().retainedDeleted, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().retainedStored, 1U);

	std::size_t bobAgain = ConnectClient(listener, ConnectWith("bob", "bob", "hunter2"));
	Queue(listener, bobAgain, Subscribe(3U, { "bob/#" }));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[bobAgain].written,
		Concat(Concat(Connack(0x00U), Suback(3U, { 0x00U })), PublishBytes(0x01U, "bob/x", 0U, "old"))));
	VHAL_CHECK_EQ(broker.GetStatistics().retainedSent, 1U);
}


// A will whose topic the authorizer refuses for the client is refused at CONNECT with 0x05, and the connection is closed. The connected client that
// holds the identifier keeps its connection, as the refused CONNECT takes nothing over, and no will is published.
static void TestRefusedWillTopicIsRefusedAtConnect() {
	authNowMs = 0U;
	handlerCalls = 0U;
	AuthListener listener;
	AttachAuthClock(listener);
	GuardedBroker broker(listener);
	broker.SetMessageHandler(&RecordMessage);

	std::size_t first = ConnectClient(listener, ConnectWith("alice", "alice", "secret"));
	Serve(broker);
	std::size_t second = ConnectClient(listener, ConnectWith("alice", "alice", "secret", std::string_view("bob/status"), true));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[second].written, Connack(0x05U)));
	VHAL_CHECK(!listener.connections[second].IsOpen());
	VHAL_CHECK(listener.connections[first].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().willPolicyRefusals, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().refused, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().willsPublished, 0U);
	VHAL_CHECK_EQ(handlerCalls, 0U);
}


// A will whose topic the authorizer allows is accepted, and it is published when the connection closes without a DISCONNECT. The handler sees the
// will with the identifier of its client and its retain flag, and a retained will is stored.
static void TestAllowedWillIsPublishedWhenTheClientCloses() {
	authNowMs = 0U;
	handlerCalls = 0U;
	AuthListener listener;
	AttachAuthClock(listener);
	GuardedBroker broker(listener);
	broker.SetMessageHandler(&RecordMessage);

	std::size_t client = ConnectClient(listener, ConnectWith("alice", "alice", "secret", std::string_view("alice/status"), true));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[client].written, Connack(0x00U)));

	listener.connections[client].CloseFromPeer();
	Serve(broker);

	VHAL_CHECK_EQ(handlerCalls, 1U);
	VHAL_CHECK_EQ(recordedTopic, std::string("alice/status"));
	VHAL_CHECK_EQ(recordedIdentifier, std::string("alice"));
	VHAL_CHECK(recordedRetain);
	VHAL_CHECK_EQ(broker.GetStatistics().willsPublished, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().retainedStored, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().willPolicyRefusals, 0U);
}


// The application's own Publish is not checked: it reaches bob, whose filter is granted, on a topic that alice may not publish to, and it is
// neither counted as a policy drop nor refused.
static void TestApplicationPublishIsNotChecked() {
	authNowMs = 0U;
	AuthListener listener;
	AttachAuthClock(listener);
	GuardedBroker broker(listener);

	std::size_t bob = ConnectClient(listener, ConnectWith("bob", "bob", "hunter2"));
	Queue(listener, bob, Subscribe(5U, { "bob/#" }));
	Serve(broker);

	VHAL_CHECK_EQ(broker.Publish("bob/x", AsBytes("app")), ResultStatus::ok);
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[bob].written,
		Concat(Concat(Connack(0x00U), Suback(5U, { 0x00U })), PublishBytes(0x00U, "bob/x", 0U, "app"))));
	VHAL_CHECK_EQ(broker.GetStatistics().publishPolicyDrops, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDelivered, 1U);
}


// The broker with the policies off accepts any login and grants any filter, as before the modules: no CONNACK refusal, and a wildcard filter
// that the prefix authorizer would refuse gets 0x00.
static void TestWithoutPoliciesNothingIsChecked() {
	authNowMs = 0U;
	AuthListener listener;
	AttachAuthClock(listener);
	PlainBroker broker(listener);

	std::size_t client = ConnectClient(listener, ConnectWith("alice", "alice", "wrong"));
	Queue(listener, client, Subscribe(6U, { "+/x" }));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[client].written, Concat(Connack(0x00U), Suback(6U, { 0x00U }))));
	VHAL_CHECK_EQ(broker.GetStatistics().accepted, 1U);
}


// The counts of the policies, after one of each refusal: a bad login, a refused will, a refused filter, and a refused PUBLISH. The refusals at
// CONNECT are also in refused, and the other counts are separate from subscribeRefusals.
static void TestStatisticsCountEachPolicyOutcome() {
	authNowMs = 0U;
	AuthListener listener;
	AttachAuthClock(listener);
	GuardedBroker broker(listener);

	std::size_t bad = ConnectClient(listener, ConnectWith("alice", "alice", "wrong"));
	Serve(broker);
	std::size_t alice = ConnectClient(listener, ConnectWith("alice", "alice", "secret"));
	Serve(broker);
	std::size_t willed = ConnectClient(listener, ConnectWith("alice", "alice", "secret", std::string_view("bob/status")));
	Serve(broker);
	Queue(listener, alice, Subscribe(1U, { "bob/#" }));
	Queue(listener, alice, PublishBytes(0x00U, "bob/x", 0U, "no"));
	Serve(broker);

	VHAL_CHECK(!listener.connections[bad].IsOpen());
	VHAL_CHECK(!listener.connections[willed].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().accepted, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().refused, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().authenticationRefusals, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().willPolicyRefusals, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().subscribePolicyRefusals, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().subscribeRefusals, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().publishPolicyDrops, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesReceived, 0U);
}


// The Client Identifier is bound to the entry. Alice logs in as "alice" only: with her password and the identifier "bob", the result is
// BadUserNameOrPassword (0x04), as for a wrong password. An empty identifier, or one that the broker assigns, is not the user name either. An
// entry with an explicit Client Identifier allows that identifier, and not its user name.
static void TestClientIdentifierIsBoundToTheLogin() {
	AuthCredentials credentials;
	VHAL_CHECK(LoginAs(credentials, "alice", "alice", "secret") == Mqtt::ConnectReturnCode::Accepted);
	VHAL_CHECK(LoginAs(credentials, "bob", "bob", "hunter2") == Mqtt::ConnectReturnCode::Accepted);
	VHAL_CHECK(LoginAs(credentials, "bob", "alice", "secret") == Mqtt::ConnectReturnCode::BadUserNameOrPassword);
	VHAL_CHECK(LoginAs(credentials, "alice", "bob", "hunter2") == Mqtt::ConnectReturnCode::BadUserNameOrPassword);
	VHAL_CHECK(LoginAs(credentials, "auto-1", "alice", "secret") == Mqtt::ConnectReturnCode::BadUserNameOrPassword);
	VHAL_CHECK(LoginAs(credentials, "", "alice", "secret") == Mqtt::ConnectReturnCode::BadUserNameOrPassword);

	DeviceCredentials devices;
	VHAL_CHECK(LoginAs(devices, "sensor-7", "device", "token") == Mqtt::ConnectReturnCode::Accepted);
	VHAL_CHECK(LoginAs(devices, "device", "device", "token") == Mqtt::ConnectReturnCode::BadUserNameOrPassword);
	VHAL_CHECK(LoginAs(devices, "sensor-7", "device", "wrong") == Mqtt::ConnectReturnCode::BadUserNameOrPassword);
}


// Alice's CONNECT with the identifier bob is refused with CONNACK 0x04 and closed. The connected client "bob" keeps its connection, since the
// refused CONNECT takes nothing over, and bob gets no packet from it.
static void TestAliceWithBobsIdentifierIsRefusedWithoutTakeover() {
	authNowMs = 0U;
	AuthListener listener;
	AttachAuthClock(listener);
	GuardedBroker broker(listener);

	std::size_t bob = ConnectClient(listener, ConnectWith("bob", "bob", "hunter2"));
	Serve(broker);
	std::size_t alice = ConnectClient(listener, ConnectWith("bob", "alice", "secret"));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[alice].written, Connack(0x04U)));
	VHAL_CHECK(!listener.connections[alice].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[bob].written, Connack(0x00U)));
	VHAL_CHECK(listener.connections[bob].IsOpen());
	VHAL_CHECK_EQ(listener.connections[bob].closeCount, 0);
	VHAL_CHECK_EQ(broker.GetClientCount(), 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().authenticationRefusals, 1U);
}


// Alice logs in as alice, and she gets CONNACK 0x00. With TopicPrefixAuthorizer and StaticCredentials she reaches no topic of bob under any
// identifier: under her own she gets 0x80 for bob's filters, and her PUBLISH to bob/x is dropped. Under "bob", and under an empty identifier that
// the broker assigns as "auto-1", her login is refused with 0x04, since the identifier is not her user name.
static void TestAliceReachesNoTopicOfBobUnderAnyIdentifier() {
	authNowMs = 0U;
	handlerCalls = 0U;
	AuthListener listener;
	AttachAuthClock(listener);
	GuardedBroker broker(listener);
	broker.SetMessageHandler(&RecordMessage);

	std::size_t bob = ConnectClient(listener, ConnectWith("bob", "bob", "hunter2"));
	Queue(listener, bob, Subscribe(2U, { "bob/#" }));
	Serve(broker);

	std::size_t alice = ConnectClient(listener, ConnectWith("alice", "alice", "secret"));
	Queue(listener, alice, Subscribe(3U, { "bob/#", "bob/x" }));
	Queue(listener, alice, PublishBytes(0x00U, "bob/x", 0U, "evil"));
	Serve(broker);

	std::size_t impostor = ConnectClient(listener, ConnectWith("bob", "alice", "secret"));
	std::size_t anonymous = ConnectClient(listener, ConnectWith("", "alice", "secret"));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[alice].written, Concat(Connack(0x00U), Suback(3U, { 0x80U, 0x80U }))));
	VHAL_CHECK(SameBytes(listener.connections[bob].written, Concat(Connack(0x00U), Suback(2U, { 0x00U }))));
	VHAL_CHECK(listener.connections[bob].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[impostor].written, Connack(0x04U)));
	VHAL_CHECK(!listener.connections[impostor].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[anonymous].written, Connack(0x04U)));
	VHAL_CHECK(!listener.connections[anonymous].IsOpen());
	VHAL_CHECK_EQ(handlerCalls, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().publishPolicyDrops, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().subscribePolicyRefusals, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().authenticationRefusals, 2U);
	VHAL_CHECK_EQ(broker.GetClientCount(), 2U);
}


int main() {
	TestStaticCredentialsDecideEachLogin();
	TestClientIdentifierIsBoundToTheLogin();
	TestAliceWithBobsIdentifierIsRefusedWithoutTakeover();
	TestAliceReachesNoTopicOfBobUnderAnyIdentifier();
	TestTopicPrefixAuthorizerKeepsEachClientToItsTopics();
	TestRefusedLoginGetsCodeFourAndIsClosed();
	TestRefusedClientDoesNotTakeOver();
	TestUnknownAuthenticatorResultBecomesCodeFive();
	TestAcceptedLoginIsServed();
	TestSubscribeRefusesOnlyThePolicyFilters();
	TestRefusedPublishIsAcknowledgedAndDropped();
	TestRefusedWillTopicIsRefusedAtConnect();
	TestAllowedWillIsPublishedWhenTheClientCloses();
	TestApplicationPublishIsNotChecked();
	TestWithoutPoliciesNothingIsChecked();
	TestStatisticsCountEachPolicyOutcome();
	return VhalCheck::Finish("TestBrokerAuthentication");
}
