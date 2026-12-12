// The MQTT client core of MQTT 3.1.1 over FakeTransport and a fake clock. The clock is a global millisecond counter that the fake transport
// advances by the timeout of each empty read, so a wait ends on the fake clock. The cases: the CONNECT bytes for each option, the CONNACK
// codes and their statuses, the timeout and the wrong first packet, Connect while connected, Publish bytes (also a payload over
// MaxPacketSize, sent in two writes), an incoming PUBLISH to the handler and without one, QoS 1 refused, the keep-alive at its time and
// not before, PINGRESP clearing it, no PINGRESP closing, a keep-alive of 0, the clock wrapping during a keep-alive wait, Disconnect, a
// peer close, a packet over MaxPacketSize, the write timeout, and the packets a client never receives.
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <vector>


static uint32 fakeNowMs = 0U;


static uint32 FakeNowMs() {
	return fakeNowMs;
}


// The client with the default buffer (256 bytes) and write timeout (1000 ms).
using TestClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().MaxPacketSize(256U).Clock<&FakeNowMs>();
}>;


// A client whose buffers hold 32 bytes, so a packet larger than that is refused on receive, and a payload above it goes out in two writes.
using SmallClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().MaxPacketSize(32U).Clock<&FakeNowMs>();
}>;


// A client with a write timeout of 250 ms, to see the timeout reach the transport.
using SlowClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().MaxPacketSize(256U).WriteTimeout(250U).Clock<&FakeNowMs>();
}>;


// The message that the handler of CaptureMessage copies. The handler's views are valid only during the call, so the test copies them.
struct CapturedMessage {
	int calls = 0;
	std::string topic;
	std::vector<uint8> payload;
	Mqtt::QualityOfService quality = Mqtt::QualityOfService::AtMostOnce;
	bool retain = false;
	bool duplicate = false;
};


static CapturedMessage captured;


template <typename ClientType>
static void CaptureMessage(const typename ClientType::Message& message) {
	captured.calls++;
	captured.topic.assign(message.topic);
	captured.payload.assign(message.payload.begin(), message.payload.end());
	captured.quality = message.quality;
	captured.retain = message.retain;
	captured.duplicate = message.duplicate;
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


// A CONNACK with the Session Present bit and the return code given (MQTT 3.1.1 section 3.2, four bytes).
static std::vector<uint8> Connack(uint8 sessionPresentFlag, uint8 code) {
	return Bytes({ 0x20U, 0x02U, sessionPresentFlag, code });
}


// The CONNECT of the default options with client identifier "abc": Clean Session 1 and Keep Alive 60 (MQTT 3.1.1 section 3.1, 17 bytes).
static std::vector<uint8> DefaultConnect() {
	return Bytes({ 0x10U, 0x0FU, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, 0x02U, 0x00U, 0x3CU, 0x00U, 0x03U, 'a', 'b', 'c' });
}


// The CONNECT with client identifier "abc", Clean Session 1 and the Keep Alive given (two bytes, most significant first).
static std::vector<uint8> ConnectWithKeepAlive(uint16 keepAliveSeconds) {
	return Bytes({ 0x10U, 0x0FU, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, 0x02U, static_cast<uint8>(keepAliveSeconds >> 8U),
		static_cast<uint8>(keepAliveSeconds & 0xFFU), 0x00U, 0x03U, 'a', 'b', 'c' });
}


// The default options with a client identifier, for the client type given. Each client type has its own ConnectOptions.
template <typename ClientType>
static typename ClientType::ConnectOptions OptionsOf(std::string_view identifier) {
	typename ClientType::ConnectOptions options;
	options.clientIdentifier = identifier;
	return options;
}


static TestClient::ConnectOptions Options(std::string_view identifier) {
	return OptionsOf<TestClient>(identifier);
}


// A PUBLISH at QoS 0 on topic "news/x" with payload 9, 8, 7 and the retain flag (MQTT 3.1.1 section 3.3).
static std::vector<uint8> IncomingPublish() {
	return Bytes({ 0x31U, 0x0BU, 0x00U, 0x06U, 'n', 'e', 'w', 's', '/', 'x', 9U, 8U, 7U });
}


// Attaches the fake clock to a transport, so that its empty reads advance the clock.
static void AttachClock(FakeTransport& transport) {
	transport.clockMs = &fakeNowMs;
}


static void TestConnectSendsDefaultOptionBytesAndIsAccepted() {
	fakeNowMs = 1000U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	TestClient client(transport);

	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::ok);
	VHAL_CHECK(client.IsConnected());
	VHAL_CHECK(transport.IsOpen());
	VHAL_CHECK(SameBytes(transport.written, DefaultConnect()));
	VHAL_CHECK_EQ(transport.openCount, 1);
	VHAL_CHECK_EQ(transport.writeTimeouts.front(), 1000U);
}


// Each option that the CONNECT carries: Clean Session 0, a Keep Alive of 258 (two bytes), a user name, and a password.
static void TestConnectSendsEveryOptionBytes() {
	fakeNowMs = 0U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	TestClient client(transport);
	std::array<uint8, 2> secret{ 0xAAU, 0xBBU };

	TestClient::ConnectOptions options = Options("x");
	options.cleanSession = false;
	options.keepAliveSeconds = 258U;
	options.userName = std::string_view("u");
	options.password = std::span<const uint8>(secret);

	VHAL_CHECK_EQ(client.Connect("broker", 1883U, options), ResultStatus::ok);
	std::vector<uint8> expected = Bytes({
		0x10U, 0x14U, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, 0xC0U, 0x01U, 0x02U, 0x00U, 0x01U, 'x', 0x00U, 0x01U, 'u', 0x00U, 0x02U,
		0xAAU, 0xBBU });
	VHAL_CHECK(SameBytes(transport.written, expected));
}


// A will at QoS 1 with the retain flag: the Will Flag, Will QoS and Will Retain bits, then the Will Topic and Will Message after the
// Client Identifier (MQTT 3.1.1 sections 3.1.2.5 to 3.1.2.7, 3.1.3.2, 3.1.3.3).
static void TestConnectSendsTheWill() {
	fakeNowMs = 0U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	TestClient client(transport);
	std::array<uint8, 1> message{ 0x01U };

	TestClient::ConnectOptions options = Options("x");
	Mqtt::Will will;
	will.topic = "w";
	will.message = std::span<const uint8>(message);
	will.quality = Mqtt::QualityOfService::AtLeastOnce;
	will.retain = true;
	options.will = will;

	VHAL_CHECK_EQ(client.Connect("broker", 1883U, options), ResultStatus::ok);
	std::vector<uint8> expected = Bytes({
		0x10U, 0x13U, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, 0x2EU, 0x00U, 0x3CU, 0x00U, 0x01U, 'x', 0x00U, 0x01U, 'w', 0x00U, 0x01U,
		0x01U });
	VHAL_CHECK(SameBytes(transport.written, expected));
}


// Each refused CONNACK return code maps to its status, and the connection is closed (MQTT 3.1.1 section 3.2.2.3, Table 3.1).
static void TestRefusedConnackMapsEachCodeAndCloses() {
	// The entry of code 0 is ok, the accepted code; the loop starts at code 1.
	const std::array<ResultStatus, 8> expected{
		ResultStatus::ok,
		ResultStatus::notSupported,
		ResultStatus::invalidParameter,
		ResultStatus::serviceUnavailable,
		ResultStatus::authenticationFailed,
		ResultStatus::authorizationFailed,
		ResultStatus::protocolError,
		ResultStatus::protocolError,
	};
	const std::array<uint8, 8> codes{ 0U, 1U, 2U, 3U, 4U, 5U, 6U, 255U };
	for (std::size_t index = 1; index < codes.size(); index++) {
		fakeNowMs = 0U;
		FakeTransport transport;
		AttachClock(transport);
		transport.Queue(Connack(0U, codes[index]));
		TestClient client(transport);

		VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), expected[index]);
		VHAL_CHECK(!client.IsConnected());
		VHAL_CHECK(!transport.IsOpen());
		VHAL_CHECK_EQ(transport.closeCount, 1);
	}
}


// Session Present with Clean Session 1 breaks MQTT-3.2.2-1, a protocol violation: the client closes. With Clean Session 0 it is accepted.
static void TestSessionPresentWithCleanSessionIsProtocolError() {
	fakeNowMs = 0U;
	FakeTransport refused;
	AttachClock(refused);
	refused.Queue(Connack(0x01U, 0U));
	TestClient refusedClient(refused);
	VHAL_CHECK_EQ(refusedClient.Connect("broker", 1883U, Options("abc")), ResultStatus::protocolError);
	VHAL_CHECK(!refused.IsOpen());

	FakeTransport accepted;
	AttachClock(accepted);
	accepted.Queue(Connack(0x01U, 0U));
	TestClient acceptedClient(accepted);
	TestClient::ConnectOptions options = Options("abc");
	options.cleanSession = false;
	VHAL_CHECK_EQ(acceptedClient.Connect("broker", 1883U, options), ResultStatus::ok);
	VHAL_CHECK(acceptedClient.IsConnected());
}


// No CONNACK within the timeout: the client closes and returns timeout, at exactly the time of the timeout on the fake clock.
static void TestConnectTimeoutWithNoConnack() {
	fakeNowMs = 1000U;
	FakeTransport transport;
	AttachClock(transport);
	TestClient client(transport);

	TestClient::ConnectOptions options = Options("abc");
	options.timeoutMs = 300U;
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, options), ResultStatus::timeout);
	VHAL_CHECK_EQ(fakeNowMs, 1300U);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());
}


// The first packet is not a CONNACK: a PINGRESP. The client closes and returns protocolError (MQTT 3.1.1 section 3.2.0-1).
static void TestWrongFirstPacketIsProtocolError() {
	fakeNowMs = 0U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Bytes({ 0xD0U, 0x00U }));
	TestClient client(transport);

	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::protocolError);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());
}


// Connect while connected returns busy and sends nothing, and the connection stays up.
static void TestConnectWhileConnectedIsBusy() {
	fakeNowMs = 0U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	TestClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::ok);

	std::size_t before = transport.written.size();
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::busy);
	VHAL_CHECK_EQ(transport.written.size(), before);
	VHAL_CHECK_EQ(transport.openCount, 1);
	VHAL_CHECK(client.IsConnected());
}


// The transport fails to open: its error is returned and nothing is sent.
static void TestOpenFailureIsReturned() {
	fakeNowMs = 0U;
	FakeTransport transport;
	AttachClock(transport);
	transport.FailOpen(ResultStatus::connectionRefused);
	TestClient client(transport);

	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::connectionRefused);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK_EQ(transport.writeCount, 0);
}


// The peer closes before the CONNACK: noConnection, and the transport is closed.
static void TestPeerCloseBeforeConnackIsNoConnection() {
	fakeNowMs = 0U;
	FakeTransport transport;
	AttachClock(transport);
	transport.CloseFromPeer();
	TestClient client(transport);

	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::noConnection);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());
}


// After a Disconnect, the client connects again: the state of the first connection does not carry over.
static void TestReconnectAfterDisconnectWorks() {
	fakeNowMs = 0U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	TestClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Disconnect(), ResultStatus::ok);

	transport.Queue(Connack(0U, 0U));
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::ok);
	VHAL_CHECK(client.IsConnected());
	VHAL_CHECK_EQ(transport.openCount, 2);
}


// Publish writes the head and the payload. The bytes are the fixed header, the topic, and the payload, with the retain flag set.
static void TestPublishBytes() {
	fakeNowMs = 0U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	TestClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::ok);

	std::size_t before = transport.written.size();
	std::array<uint8, 3> payload{ 1U, 2U, 3U };
	VHAL_CHECK_EQ(client.Publish("a/b", payload, true), ResultStatus::ok);
	std::vector<uint8> expected = Bytes({ 0x31U, 0x08U, 0x00U, 0x03U, 'a', '/', 'b', 1U, 2U, 3U });
	VHAL_CHECK(SameBytes(std::span<const uint8>(transport.written).subspan(before), expected));
	VHAL_CHECK_EQ(transport.writeTimeouts.back(), 1000U);
}


// A payload that is empty is not written: the head is the only write.
static void TestPublishWithEmptyPayloadWritesOnce() {
	fakeNowMs = 0U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	TestClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::ok);

	int writesBefore = transport.writeCount;
	VHAL_CHECK_EQ(client.Publish("t", std::span<const uint8>()), ResultStatus::ok);
	VHAL_CHECK_EQ(transport.writeCount - writesBefore, 1);
}


// A payload of 50 bytes over a 32-byte MaxPacketSize: the head and the payload are two writes, and the payload is sent in full.
static void TestPublishLargerThanMaxPacketSizeInTwoWrites() {
	fakeNowMs = 0U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	SmallClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<SmallClient>("abc")), ResultStatus::ok);

	std::size_t before = transport.written.size();
	int writesBefore = transport.writeCount;
	std::vector<uint8> payload(50U, 0x5AU);
	VHAL_CHECK_EQ(client.Publish("t", payload), ResultStatus::ok);
	VHAL_CHECK_EQ(transport.writeCount - writesBefore, 2);

	std::vector<uint8> expected = Concat(Bytes({ 0x30U, 0x35U, 0x00U, 0x01U, 't' }), payload);
	VHAL_CHECK(SameBytes(std::span<const uint8>(transport.written).subspan(before), expected));
}


// Publish when not connected returns noConnection, and nothing is written.
static void TestPublishWhenNotConnectedIsNoConnection() {
	fakeNowMs = 0U;
	FakeTransport transport;
	AttachClock(transport);
	TestClient client(transport);

	VHAL_CHECK_EQ(client.Publish("t", std::span<const uint8>()), ResultStatus::noConnection);
	VHAL_CHECK_EQ(transport.writeCount, 0);
}


// A write that fails during Publish returns its error, and the connection is closed.
static void TestPublishWriteErrorClosesConnection() {
	fakeNowMs = 0U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	TestClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::ok);

	transport.FailWrite(ResultStatus::writeError);
	VHAL_CHECK_EQ(client.Publish("t", std::span<const uint8>()), ResultStatus::writeError);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());
}


// An incoming PUBLISH at QoS 0 reaches the handler with the topic, the payload, the quality, the retain flag and the duplicate flag.
static void TestIncomingPublishReachesHandler() {
	fakeNowMs = 0U;
	captured = CapturedMessage{};
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	transport.Queue(IncomingPublish());
	TestClient client(transport);
	client.SetMessageHandler(&CaptureMessage<TestClient>);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Poll(100U), ResultStatus::ok);
	VHAL_CHECK_EQ(captured.calls, 1);
	VHAL_CHECK(captured.topic == "news/x");
	VHAL_CHECK(captured.payload == std::vector<uint8>({ 9U, 8U, 7U }));
	VHAL_CHECK(captured.quality == Mqtt::QualityOfService::AtMostOnce);
	VHAL_CHECK(captured.retain);
	VHAL_CHECK(!captured.duplicate);
	VHAL_CHECK(client.IsConnected());
}


// With no handler set, an incoming message is dropped and the connection stays up.
static void TestNoHandlerDropsTheMessage() {
	fakeNowMs = 0U;
	captured = CapturedMessage{};
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	transport.Queue(IncomingPublish());
	TestClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Poll(100U), ResultStatus::ok);
	VHAL_CHECK_EQ(captured.calls, 0);
	VHAL_CHECK(client.IsConnected());
}


// A PUBLISH at QoS 1 from the server: protocolError, the connection closes, and the handler is not called.
static void TestIncomingQoS1IsProtocolError() {
	fakeNowMs = 0U;
	captured = CapturedMessage{};
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	transport.Queue(Bytes({ 0x32U, 0x06U, 0x00U, 0x01U, 'a', 0x00U, 0x07U, 0x55U }));
	TestClient client(transport);
	client.SetMessageHandler(&CaptureMessage<TestClient>);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Poll(100U), ResultStatus::protocolError);
	VHAL_CHECK_EQ(captured.calls, 0);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());
}


// The keep-alive of 10 seconds sends PINGREQ at the Keep Alive time from the CONNECT, and not before.
static void TestPingreqAtKeepAliveTimeNotBefore() {
	fakeNowMs = 1000U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	TestClient client(transport);
	TestClient::ConnectOptions options = Options("abc");
	options.keepAliveSeconds = 10U;
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, options), ResultStatus::ok);
	std::size_t connectSize = transport.written.size();

	VHAL_CHECK_EQ(client.Poll(9999U), ResultStatus::ok);
	VHAL_CHECK_EQ(transport.written.size(), connectSize);

	VHAL_CHECK_EQ(client.Poll(1U), ResultStatus::ok);
	VHAL_CHECK_EQ(fakeNowMs, 11000U);
	VHAL_CHECK(SameBytes(std::span<const uint8>(transport.written).subspan(connectSize), Bytes({ 0xC0U, 0x00U })));
	VHAL_CHECK(client.IsConnected());
}


// A PINGRESP that arrives within the Keep Alive time clears the outstanding PINGREQ. The next PINGREQ is then due one Keep Alive time after
// the last write, and there is no close.
static void TestPingrespClearsTheOutstandingPingreq() {
	fakeNowMs = 1000U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	TestClient client(transport);
	TestClient::ConnectOptions options = Options("abc");
	options.keepAliveSeconds = 10U;
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, options), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Poll(10000U), ResultStatus::ok);
	VHAL_CHECK_EQ(fakeNowMs, 11000U);
	transport.Queue(Bytes({ 0xD0U, 0x00U }));
	VHAL_CHECK_EQ(client.Poll(5000U), ResultStatus::ok);
	VHAL_CHECK_EQ(fakeNowMs, 16000U);

	VHAL_CHECK_EQ(client.Poll(10000U), ResultStatus::ok);
	VHAL_CHECK_EQ(fakeNowMs, 26000U);
	VHAL_CHECK(client.IsConnected());
	std::vector<uint8> expected = Concat(ConnectWithKeepAlive(10U), Bytes({ 0xC0U, 0x00U, 0xC0U, 0x00U }));
	VHAL_CHECK(SameBytes(transport.written, expected));
}


// No PINGRESP: the second PINGREQ is sent at 11000, and the connection closes at 21000 when the PINGRESP is overdue by a Keep Alive time.
static void TestNoPingrespClosesTheConnection() {
	fakeNowMs = 1000U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	TestClient client(transport);
	TestClient::ConnectOptions options = Options("abc");
	options.keepAliveSeconds = 10U;
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, options), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Poll(10000U), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Poll(10000U), ResultStatus::timeout);
	VHAL_CHECK_EQ(fakeNowMs, 21000U);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());
	VHAL_CHECK(SameBytes(transport.written, Concat(ConnectWithKeepAlive(10U), Bytes({ 0xC0U, 0x00U }))));
}


// A Keep Alive of 0 sends no PINGREQ and does not close for inactivity, however long the poll is.
static void TestKeepAliveZeroSendsNoPingreq() {
	fakeNowMs = 1000U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	TestClient client(transport);
	TestClient::ConnectOptions options = Options("abc");
	options.keepAliveSeconds = 0U;
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, options), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Poll(100000U), ResultStatus::ok);
	VHAL_CHECK_EQ(fakeNowMs, 101000U);
	VHAL_CHECK(client.IsConnected());
	VHAL_CHECK(SameBytes(transport.written, ConnectWithKeepAlive(0U)));
}


// The keep-alive wait across the wrap of the 32-bit clock: the last write is 4000 ms before the wrap, and the PINGREQ falls 6000 ms after it,
// which is after the wrap. PINGREQ is not sent at 9999 ms and is sent at 10000 ms.
static void TestClockWrapsDuringKeepAliveWait() {
	fakeNowMs = 0xFFFFFFFFU - 4000U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	TestClient client(transport);
	TestClient::ConnectOptions options = Options("abc");
	options.keepAliveSeconds = 10U;
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, options), ResultStatus::ok);
	std::size_t connectSize = transport.written.size();

	VHAL_CHECK_EQ(client.Poll(9999U), ResultStatus::ok);
	VHAL_CHECK_EQ(fakeNowMs, 5998U);
	VHAL_CHECK_EQ(transport.written.size(), connectSize);

	VHAL_CHECK_EQ(client.Poll(1U), ResultStatus::ok);
	VHAL_CHECK_EQ(fakeNowMs, 5999U);
	VHAL_CHECK(SameBytes(std::span<const uint8>(transport.written).subspan(connectSize), Bytes({ 0xC0U, 0x00U })));
	VHAL_CHECK(client.IsConnected());
}


// Disconnect sends DISCONNECT (MQTT 3.1.1 section 3.14), closes the transport and resets the state. A second call finds no connection.
static void TestDisconnectBytesAndState() {
	fakeNowMs = 0U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	TestClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::ok);

	std::size_t connectSize = transport.written.size();
	VHAL_CHECK_EQ(client.Disconnect(), ResultStatus::ok);
	VHAL_CHECK(SameBytes(std::span<const uint8>(transport.written).subspan(connectSize), Bytes({ 0xE0U, 0x00U })));
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());
	VHAL_CHECK_EQ(transport.closeCount, 1);
	VHAL_CHECK_EQ(client.Disconnect(), ResultStatus::noConnection);
}


// The peer closes while the client polls: Poll returns noConnection, and the connection state is reset.
static void TestPeerCloseWhilePollingIsNoConnection() {
	fakeNowMs = 0U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	TestClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::ok);

	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(100U), ResultStatus::noConnection);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());
}


// A packet of 42 bytes (its Remaining Length is 40) over a 32-byte buffer: outOfRange, the connection closes, and no message is delivered.
static void TestPacketOverMaxPacketSizeCloses() {
	fakeNowMs = 0U;
	captured = CapturedMessage{};
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	std::vector<uint8> oversized = Concat(Bytes({ 0x30U, 0x28U, 0x00U, 0x01U, 't' }), std::vector<uint8>(37U, 0U));
	transport.Queue(oversized);
	SmallClient client(transport);
	client.SetMessageHandler(&CaptureMessage<SmallClient>);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<SmallClient>("abc")), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Poll(100U), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(captured.calls, 0);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());
}


// A malformed packet: a PINGRESP with a body. The decoder refuses it with invalidData, and the connection closes.
static void TestMalformedPacketCloses() {
	fakeNowMs = 0U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	transport.Queue(Bytes({ 0xD0U, 0x01U, 0x00U }));
	TestClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Poll(100U), ResultStatus::invalidData);
	VHAL_CHECK(!client.IsConnected());
}


// A PINGRESP with nothing outstanding is accepted, and the connection stays up.
static void TestUnsolicitedPingrespIsAccepted() {
	fakeNowMs = 0U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	transport.Queue(Bytes({ 0xD0U, 0x00U }));
	TestClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK(client.IsConnected());
}


// Each packet that the server must never send, and a reserved packet type: protocolError, and the connection closes. Each case uses its own
// client and transport.
static void TestPacketsAClientNeverReceivesAreProtocolErrors() {
	const std::array<std::vector<uint8>, 8> packets{
		Bytes({ 0x10U, 0x00U }),
		Bytes({ 0x82U, 0x02U, 0x00U, 0x01U }),
		Bytes({ 0xA2U, 0x02U, 0x00U, 0x01U }),
		Bytes({ 0xC0U, 0x00U }),
		Bytes({ 0xE0U, 0x00U }),
		Bytes({ 0x40U, 0x02U, 0x00U, 0x01U }),
		Bytes({ 0x20U, 0x02U, 0x00U, 0x00U }),
		Bytes({ 0x00U, 0x00U }),
	};
	for (const std::vector<uint8>& packet : packets) {
		fakeNowMs = 0U;
		FakeTransport transport;
		AttachClock(transport);
		transport.Queue(Connack(0U, 0U));
		transport.Queue(packet);
		TestClient client(transport);
		VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::ok);

		VHAL_CHECK_EQ(client.Poll(100U), ResultStatus::protocolError);
		VHAL_CHECK(!client.IsConnected());
		VHAL_CHECK(!transport.IsOpen());
	}
}


// The write timeout reaches the transport for every write: the CONNECT, the PUBLISH and the DISCONNECT.
static void TestWriteTimeoutReachesTheTransport() {
	fakeNowMs = 0U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	SlowClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<SlowClient>("abc")), ResultStatus::ok);
	VHAL_CHECK_EQ(transport.writeTimeouts.back(), 250U);

	VHAL_CHECK_EQ(client.Publish("t", std::span<const uint8>()), ResultStatus::ok);
	VHAL_CHECK_EQ(transport.writeTimeouts.back(), 250U);

	VHAL_CHECK_EQ(client.Disconnect(), ResultStatus::ok);
	VHAL_CHECK_EQ(transport.writeTimeouts.back(), 250U);
}


// Poll(0) takes what is readable and does not wait: the fake clock does not move.
static void TestPollZeroDoesNotWait() {
	fakeNowMs = 500U;
	FakeTransport transport;
	AttachClock(transport);
	transport.Queue(Connack(0U, 0U));
	TestClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, Options("abc")), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(fakeNowMs, 500U);
}


// Poll when not connected returns noConnection.
static void TestPollWhenNotConnectedIsNoConnection() {
	fakeNowMs = 0U;
	FakeTransport transport;
	AttachClock(transport);
	TestClient client(transport);

	VHAL_CHECK_EQ(client.Poll(100U), ResultStatus::noConnection);
	VHAL_CHECK_EQ(transport.readCount, 0);
}


int main() {
	TestConnectSendsDefaultOptionBytesAndIsAccepted();
	TestConnectSendsEveryOptionBytes();
	TestConnectSendsTheWill();
	TestRefusedConnackMapsEachCodeAndCloses();
	TestSessionPresentWithCleanSessionIsProtocolError();
	TestConnectTimeoutWithNoConnack();
	TestWrongFirstPacketIsProtocolError();
	TestConnectWhileConnectedIsBusy();
	TestOpenFailureIsReturned();
	TestPeerCloseBeforeConnackIsNoConnection();
	TestReconnectAfterDisconnectWorks();
	TestPublishBytes();
	TestPublishWithEmptyPayloadWritesOnce();
	TestPublishLargerThanMaxPacketSizeInTwoWrites();
	TestPublishWhenNotConnectedIsNoConnection();
	TestPublishWriteErrorClosesConnection();
	TestIncomingPublishReachesHandler();
	TestNoHandlerDropsTheMessage();
	TestIncomingQoS1IsProtocolError();
	TestPingreqAtKeepAliveTimeNotBefore();
	TestPingrespClearsTheOutstandingPingreq();
	TestNoPingrespClosesTheConnection();
	TestKeepAliveZeroSendsNoPingreq();
	TestClockWrapsDuringKeepAliveWait();
	TestDisconnectBytesAndState();
	TestPeerCloseWhilePollingIsNoConnection();
	TestPacketOverMaxPacketSizeCloses();
	TestMalformedPacketCloses();
	TestUnsolicitedPingrespIsAccepted();
	TestPacketsAClientNeverReceivesAreProtocolErrors();
	TestWriteTimeoutReachesTheTransport();
	TestPollZeroDoesNotWait();
	TestPollWhenNotConnectedIsNoConnection();
	return VhalCheck::Finish("TestClient");
}
