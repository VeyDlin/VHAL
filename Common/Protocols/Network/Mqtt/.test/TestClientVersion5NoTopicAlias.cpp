// A 5.0 client built without TopicAliases() sends no Topic Alias Maximum, so the server may not send a Topic Alias (MQTT 5.0 section 3.3.4, rule 1): a PUBLISH
// that carries one, even 0, is a Protocol Error and the client answers DISCONNECT 0x94 (Topic Alias invalid). A PUBLISH without an alias is still delivered.
// The bytes are written out by hand over FakeTransport and the simulated clock.
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalSystem.h>
#include <cstddef>
#include <initializer_list>
#include <string>
#include <vector>


// The clock that the client reads: the low 32 bits of the simulated system clock (VhalSim::SetMs moves it).
static uint32 SimulatedNowMs() {
	return static_cast<uint32>(VhalSim::clockMs);
}


static std::vector<uint8> Bytes(std::initializer_list<uint8> values) {
	return std::vector<uint8>(values);
}


// The bytes that a transport holds after the given position, for a test that checks the writes of one call.
static std::vector<uint8> WrittenSince(const FakeTransport& transport, std::size_t position) {
	return std::vector<uint8>(transport.written.begin() + static_cast<std::ptrdiff_t>(position), transport.written.end());
}


// The CONNECT of the default options of a 5.0 client with no Topic Alias Maximum: Clean Start 1, Keep Alive 60, Client Identifier "c".
static std::vector<uint8> ConnectWithoutAliases() {
	return Bytes({ 0x10U, 0x13U, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x05U, 0x02U, 0x00U, 0x3CU, 0x05U, 0x27U, 0x00U, 0x00U, 0x01U, 0x00U, 0x00U,
		0x01U, 'c' });
}


// A CONNACK with Session Present 0, Reason Code 0 and no properties (MQTT 5.0 section 3.2).
static std::vector<uint8> Connack5Ok() {
	return Bytes({ 0x20U, 0x03U, 0x00U, 0x00U, 0x00U });
}


// A DISCONNECT with a Reason Code and an empty property block (MQTT 5.0 section 3.14.2).
static std::vector<uint8> DisconnectWithReason(uint8 reason) {
	return Bytes({ 0xE0U, 0x02U, reason, 0x00U });
}


// The client with no topic aliases: its CONNECT has no Topic Alias Maximum.
using PlainClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<FakeTransport>()
		.Clock<&SimulatedNowMs>();
}>;


// The number of PUBLISHes that the handler has been given, and the topic of the last one.
static int deliveredCount = 0;
static std::string lastTopic;


static void CountMessage(const PlainClient::Message& message) {
	deliveredCount = deliveredCount + 1;
	lastTopic = std::string(message.topic);
}


// The clock and the records start at zero.
static void ResetTest() {
	VhalSim::SetMs(0U);
	deliveredCount = 0;
	lastTopic.clear();
}


// Connects the client, and returns the number of bytes that the CONNECT wrote, so that the test can check what follows it.
static std::size_t ConnectPlain(FakeTransport& transport, PlainClient& client) {
	transport.Queue(Connack5Ok());
	PlainClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	return transport.written.size();
}


// The server sends a PUBLISH with the Topic Alias 1: the client answers DISCONNECT 0x94 and closes, and the handler does not run.
static void TestServerTopicAliasIsDisconnectedWith0x94() {
	ResetTest();
	FakeTransport transport;
	PlainClient client(transport);
	client.SetMessageHandler(&CountMessage);
	std::size_t connected = ConnectPlain(transport, client);
	VHAL_CHECK(WrittenSince(transport, 0U) == ConnectWithoutAliases());

	transport.Queue(Bytes({ 0x30U, 0x0AU, 0x00U, 0x03U, 'a', '/', 'b', 0x03U, 0x23U, 0x00U, 0x01U, 'x' }));
	VHAL_CHECK(client.Poll(0U) == ResultStatus::invalidParameter);
	VHAL_CHECK(deliveredCount == 0);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(WrittenSince(transport, connected) == DisconnectWithReason(0x94U));
}


// A Topic Alias of 0 is refused with the same DISCONNECT 0x94, not the 0x82 of a Decode refusal (MQTT 5.0 section 3.3.4, rule 1).
static void TestServerTopicAliasZeroIsDisconnectedWith0x94() {
	ResetTest();
	FakeTransport transport;
	PlainClient client(transport);
	client.SetMessageHandler(&CountMessage);
	std::size_t connected = ConnectPlain(transport, client);

	transport.Queue(Bytes({ 0x30U, 0x0AU, 0x00U, 0x03U, 'a', '/', 'b', 0x03U, 0x23U, 0x00U, 0x00U, 'x' }));
	VHAL_CHECK(client.Poll(0U) == ResultStatus::invalidParameter);
	VHAL_CHECK(deliveredCount == 0);
	VHAL_CHECK(WrittenSince(transport, connected) == DisconnectWithReason(0x94U));
}


// A PUBLISH without a Topic Alias is still delivered with its topic, and the client keeps the connection.
static void TestServerPublishWithoutAliasIsDelivered() {
	ResetTest();
	FakeTransport transport;
	PlainClient client(transport);
	client.SetMessageHandler(&CountMessage);
	std::size_t connected = ConnectPlain(transport, client);

	transport.Queue(Bytes({ 0x30U, 0x07U, 0x00U, 0x03U, 'a', '/', 'b', 0x00U, 'x' }));
	VHAL_CHECK(client.Poll(0U) == ResultStatus::ok);
	VHAL_CHECK(deliveredCount == 1);
	VHAL_CHECK(lastTopic == "a/b");
	VHAL_CHECK(client.IsConnected());
	VHAL_CHECK(WrittenSince(transport, connected).empty());
}


int main() {
	TestServerTopicAliasIsDisconnectedWith0x94();
	TestServerTopicAliasZeroIsDisconnectedWith0x94();
	TestServerPublishWithoutAliasIsDelivered();
	return VhalCheck::Finish("TestClientVersion5NoTopicAlias");
}
