// The WebSocket transport over the scripted socket of .test/include. The handshake request and the subprotocol it offers, the answers that
// select another subprotocol or none, Write as masked binary frames, Read as a stream over the messages (a message read in pieces, two
// packets in one frame, one packet over two frames, several messages queued, a full buffer), a text frame, a peer close, a timeout, Close,
// and Mqtt::Client over the transport, which connects, publishes and receives a PUBLISH. The random source gives the nonce of RFC 6455 1.3,
// so the accept value of the handshake is the RFC's.
#include "ScriptedSocket.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/ClientBuilder.h>
#include <Protocols/Network/Mqtt/Transport.h>
#include <Protocols/Network/Mqtt/WebSocketTransport.h>
#include <TestRunner.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/IAllocator.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>


namespace {


using Frame = std::vector<uint8>;


// The four words of the nonce "the sample nonce" (RFC 6455 1.3), which the handshake key is made from, and then the mask of every
// frame, which is the RFC's example mask (RFC 6455 5.7).
class ScriptedRandom {
private:
	static constexpr std::array<uint32, 4> kNonce = { 0x74686520U, 0x73616D70U, 0x6C65206EU, 0x6F6E6365U };
	static constexpr uint32 kMask = 0x37FA213DU;
	size_t calls = 0;


public:
	uint32 Next() {
		size_t index = calls;
		calls++;
		if (index < kNonce.size()) {
			return kNonce[index];
		}

		return kMask;
	}
};


// A transport over the scripted socket, with a heap for the reassembly of messages, the socket's simulated clock, and the random source above.
struct Rig {
	ScriptedSocket socket;
	ScriptedRandom random;
	Memory::Heap<Memory::IncrementalDefrag<8>> heap;
	Memory::AllocatorOf<Memory::Heap<Memory::IncrementalDefrag<8>>> memory;
	Mqtt::WebSocketTransport<ScriptedSocket, 512> transport;

	explicit Rig(std::string_view path = "/mqtt", bool useTls = false)
		: heap(16384)
		, memory(heap)
		, transport(
			socket,
			memory,
			[this]() -> uint32 {
				return random.Next();
			},
			[this]() -> uint32 {
				return socket.nowMs;
			},
			path,
			useTls) {
	}
};


// The answer that selects "mqtt", which is the accept value of the nonce above.
const std::string kAcceptedHead =
	"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
	"Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\nSec-WebSocket-Protocol: mqtt\r\n\r\n";


const std::string kNoSubprotocolHead =
	"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
	"Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n\r\n";


const std::string kOtherSubprotocolHead =
	"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
	"Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\nSec-WebSocket-Protocol: other\r\n\r\n";


// A server frame (RFC 6455 5.2). Server frames are not masked (RFC 6455 5.1).
Frame ServerFrame(bool fin, uint8 opcode, const Frame& payload) {
	Frame out;
	out.push_back(static_cast<uint8>((fin ? 0x80U : 0x00U) | opcode));
	if (payload.size() < 126) {
		out.push_back(static_cast<uint8>(payload.size()));
	} else {
		out.push_back(126);
		out.push_back(static_cast<uint8>(payload.size() >> 8));
		out.push_back(static_cast<uint8>(payload.size()));
	}

	out.insert(out.end(), payload.begin(), payload.end());
	return out;
}


Frame BinaryFrame(const std::string& text) {
	return ServerFrame(true, 0x2, Bytes(text));
}


// The handshake request: the text up to and including its blank line.
std::string RequestText(const ScriptedSocket& socket) {
	std::string text(socket.written.begin(), socket.written.end());
	size_t end = text.find("\r\n\r\n");
	if (end == std::string::npos) {
		return text;
	}

	return text.substr(0, end + 4);
}


// One masked frame the client wrote after its handshake request. The payload is unmasked with the mask in its header (RFC 6455 5.3).
struct ClientFrame {
	uint8 firstByte = 0;
	Frame payload;
};


std::vector<ClientFrame> ClientFrames(const ScriptedSocket& socket) {
	std::vector<ClientFrame> frames;
	size_t position = RequestText(socket).size();
	while (position + 2 <= socket.written.size()) {
		ClientFrame frame;
		frame.firstByte = socket.written[position];
		size_t length = static_cast<size_t>(socket.written[position + 1] & 0x7FU);
		position += 2;
		if (length == 126) {
			length = (static_cast<size_t>(socket.written[position]) << 8U) | static_cast<size_t>(socket.written[position + 1]);
			position += 2;
		}

		std::array<uint8, 4> mask = { socket.written[position], socket.written[position + 1], socket.written[position + 2], socket.written[position + 3] };
		position += 4;
		for (size_t i = 0; i < length; i++) {
			frame.payload.push_back(static_cast<uint8>(socket.written[position + i] ^ mask[i & 3U]));
		}

		position += length;
		frames.push_back(frame);
	}

	return frames;
}


// Queues the answer (with whatever follows it in the same read) and opens the transport.
ResultStatus OpenWith(Rig& rig, const std::string& head, const Frame& following) {
	rig.socket.Queue(Concat(Bytes(head), following));
	return rig.transport.Open("broker.example", 1883U);
}


ResultStatus OpenWith(Rig& rig, const std::string& head) {
	return OpenWith(rig, head, Frame());
}


Result<uint32> ReadInto(Rig& rig, std::array<uint8, 64>& buffer, size_t size, uint32 timeoutMs) {
	return rig.transport.Read(std::span<uint8>(buffer.data(), size), timeoutMs);
}


std::string_view TextOf(const std::array<uint8, 64>& buffer, uint32 count) {
	return std::string_view(reinterpret_cast<const char*>(buffer.data()), count);
}


// The status of a Read that did not return bytes; ok when it did.
ResultStatus StatusOf(const Result<uint32>& received) {
	return received.IsErr() ? received.Error() : ResultStatus::ok;
}


}


static_assert(Mqtt::Transport<Mqtt::WebSocketTransport<ScriptedSocket, 512>>, "WebSocketTransport over ScriptedSocket must satisfy Mqtt::Transport");
static_assert(Mqtt::Transport<Mqtt::WebSocketTransport<SocketAdapter>>, "WebSocketTransport over SocketAdapter must satisfy Mqtt::Transport");


TEST_CASE(HandshakeOffersTheMqttSubprotocol) {
	Rig rig;
	VHAL_CHECK_EQ(OpenWith(rig, kAcceptedHead), ResultStatus::ok);
	std::string request = RequestText(rig.socket);
	VHAL_CHECK(request.find("GET /mqtt HTTP/1.1\r\n") == 0);
	VHAL_CHECK(request.find("Host: broker.example:1883\r\n") != std::string::npos);
	VHAL_CHECK(request.find("Sec-WebSocket-Protocol: mqtt\r\n") != std::string::npos);
	VHAL_CHECK(rig.socket.lastHost == "broker.example");
	VHAL_CHECK_EQ(rig.socket.lastPort, static_cast<uint16>(1883));
	VHAL_CHECK(rig.transport.IsOpen());
}


TEST_CASE(OpenUsesThePathAndTheScheme) {
	Rig rig("/broker/mqtt", true);
	VHAL_CHECK_EQ(OpenWith(rig, kAcceptedHead), ResultStatus::ok);
	std::string request = RequestText(rig.socket);
	VHAL_CHECK(request.find("GET /broker/mqtt HTTP/1.1\r\n") == 0);
	VHAL_CHECK(rig.socket.GetParameters().protocol == SocketAdapter::Protocol::Tls);
}


TEST_CASE(ServerSelectingAnotherSubprotocolIsRefused) {
	Rig rig;
	VHAL_CHECK_EQ(OpenWith(rig, kOtherSubprotocolHead), ResultStatus::protocolError);
	VHAL_CHECK(!rig.transport.IsOpen());
	VHAL_CHECK_EQ(rig.socket.closeCount, 1);
}


TEST_CASE(ServerSelectingNoSubprotocolIsRefusedAndClosed) {
	Rig rig;
	VHAL_CHECK_EQ(OpenWith(rig, kNoSubprotocolHead), ResultStatus::protocolError);
	VHAL_CHECK(!rig.transport.IsOpen());
	std::vector<ClientFrame> frames = ClientFrames(rig.socket);
	VHAL_CHECK_EQ(frames.size(), 1U);
	VHAL_CHECK_EQ(frames[0].firstByte, 0x88U);
	VHAL_CHECK_EQ(frames[0].payload.size(), 2U);
	VHAL_CHECK_EQ(frames[0].payload[0], 0x03U);
	VHAL_CHECK_EQ(frames[0].payload[1], 0xEAU);
}


TEST_CASE(WriteSendsEachCallAsOneBinaryFrame) {
	Rig rig;
	VHAL_CHECK_EQ(OpenWith(rig, kAcceptedHead), ResultStatus::ok);
	std::array<uint8, 3> head = { 0x10U, 0x00U, 0x01U };
	std::array<uint8, 2> payload = { 'h', 'i' };
	VHAL_CHECK_EQ(rig.transport.Write(std::span<const uint8>(head), 250U), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.socket.ioTimeoutMs, 250U);
	VHAL_CHECK_EQ(rig.transport.Write(std::span<const uint8>(payload), 250U), ResultStatus::ok);

	std::vector<ClientFrame> frames = ClientFrames(rig.socket);
	VHAL_CHECK_EQ(frames.size(), 2U);
	VHAL_CHECK_EQ(frames[0].firstByte, 0x82U);
	VHAL_CHECK(frames[0].payload == Frame(head.begin(), head.end()));
	VHAL_CHECK_EQ(frames[1].firstByte, 0x82U);
	VHAL_CHECK(frames[1].payload == Frame(payload.begin(), payload.end()));
}


TEST_CASE(WriteOfNothingSendsNothing) {
	Rig rig;
	VHAL_CHECK_EQ(OpenWith(rig, kAcceptedHead), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.transport.Write(std::span<const uint8>(), 100U), ResultStatus::ok);
	VHAL_CHECK(ClientFrames(rig.socket).empty());
}


TEST_CASE(ReadReturnsAMessageLargerThanTheCallerBufferInPieces) {
	Rig rig;
	VHAL_CHECK_EQ(OpenWith(rig, kAcceptedHead, BinaryFrame("0123456789")), ResultStatus::ok);
	std::array<uint8, 64> buffer{};

	Result<uint32> first = ReadInto(rig, buffer, 4, 100U);
	VHAL_CHECK_EQ(first.Value(), 4U);
	VHAL_CHECK(TextOf(buffer, 4) == "0123");

	Result<uint32> second = ReadInto(rig, buffer, 4, 100U);
	VHAL_CHECK_EQ(second.Value(), 4U);
	VHAL_CHECK(TextOf(buffer, 4) == "4567");

	Result<uint32> third = ReadInto(rig, buffer, 4, 100U);
	VHAL_CHECK_EQ(third.Value(), 2U);
	VHAL_CHECK(TextOf(buffer, 2) == "89");

	Result<uint32> none = ReadInto(rig, buffer, 4, 100U);
	VHAL_CHECK_EQ(none.Value(), 0U);
}


TEST_CASE(ReadReturnsTwoPacketsInOneFrameAsOneStream) {
	Rig rig;
	VHAL_CHECK_EQ(OpenWith(rig, kAcceptedHead, BinaryFrame("ABCDE")), ResultStatus::ok);
	std::array<uint8, 64> buffer{};
	Result<uint32> received = ReadInto(rig, buffer, 16, 100U);
	VHAL_CHECK_EQ(received.Value(), 5U);
	VHAL_CHECK(TextOf(buffer, 5) == "ABCDE");
}


TEST_CASE(ReadJoinsOnePacketSplitAcrossTwoFrames) {
	Rig rig;
	VHAL_CHECK_EQ(OpenWith(rig, kAcceptedHead, BinaryFrame("AB")), ResultStatus::ok);
	rig.socket.Queue(BinaryFrame("CD"));
	std::array<uint8, 64> buffer{};
	Result<uint32> received = ReadInto(rig, buffer, 16, 100U);
	VHAL_CHECK_EQ(received.Value(), 4U);
	VHAL_CHECK(TextOf(buffer, 4) == "ABCD");
}


TEST_CASE(ReadJoinsOnePacketSplitAcrossAFragmentedMessage) {
	Rig rig;
	VHAL_CHECK_EQ(OpenWith(rig, kAcceptedHead, ServerFrame(false, 0x2, Bytes("AB"))), ResultStatus::ok);
	rig.socket.Queue(ServerFrame(true, 0x0, Bytes("CD")));
	std::array<uint8, 64> buffer{};
	Result<uint32> received = ReadInto(rig, buffer, 16, 100U);
	VHAL_CHECK_EQ(received.Value(), 4U);
	VHAL_CHECK(TextOf(buffer, 4) == "ABCD");
}


TEST_CASE(ReadQueuesSeveralMessagesInOrder) {
	Rig rig;
	VHAL_CHECK_EQ(OpenWith(rig, kAcceptedHead, BinaryFrame("one")), ResultStatus::ok);
	rig.socket.Queue(BinaryFrame("two"));
	rig.socket.Queue(BinaryFrame("six"));
	std::array<uint8, 64> buffer{};
	Result<uint32> received = ReadInto(rig, buffer, 64, 100U);
	VHAL_CHECK_EQ(received.Value(), 9U);
	VHAL_CHECK(TextOf(buffer, 9) == "onetwosix");
}


TEST_CASE(FullReceiveBufferFailsAfterTheBufferedBytes) {
	Rig rig;
	// The transport's buffer holds 512 bytes. Two 300-byte messages arrive in one Poll: the second does not fit.
	Frame first(300, 'a');
	Frame second(300, 'b');
	VHAL_CHECK_EQ(OpenWith(rig, kAcceptedHead, ServerFrame(true, 0x2, first)), ResultStatus::ok);
	rig.socket.Queue(ServerFrame(true, 0x2, second));
	std::array<uint8, 512> large{};
	Result<uint32> received = rig.transport.Read(std::span<uint8>(large), 100U);
	VHAL_CHECK_EQ(received.Value(), 300U);
	VHAL_CHECK_EQ(large[0], static_cast<uint8>('a'));
	VHAL_CHECK_EQ(large[299], static_cast<uint8>('a'));

	Result<uint32> failed = rig.transport.Read(std::span<uint8>(large), 100U);
	VHAL_CHECK_EQ(StatusOf(failed), ResultStatus::bufferOverflow);
	VHAL_CHECK(!rig.transport.IsOpen());
	std::vector<ClientFrame> frames = ClientFrames(rig.socket);
	VHAL_CHECK(!frames.empty());
	VHAL_CHECK_EQ(frames.back().firstByte, 0x88U);
	VHAL_CHECK_EQ(frames.back().payload.size(), 2U);
	VHAL_CHECK_EQ(frames.back().payload[0], 0x03U);
	VHAL_CHECK_EQ(frames.back().payload[1], 0xF1U);
}


TEST_CASE(TextFrameIsAProtocolErrorAfterTheBufferedBytes) {
	Rig rig;
	VHAL_CHECK_EQ(OpenWith(rig, kAcceptedHead, BinaryFrame("XY")), ResultStatus::ok);
	rig.socket.Queue(ServerFrame(true, 0x1, Bytes("hi")));
	std::array<uint8, 64> buffer{};

	Result<uint32> bytes = ReadInto(rig, buffer, 16, 100U);
	VHAL_CHECK_EQ(bytes.Value(), 2U);
	VHAL_CHECK(TextOf(buffer, 2) == "XY");

	Result<uint32> refused = ReadInto(rig, buffer, 16, 100U);
	VHAL_CHECK_EQ(StatusOf(refused), ResultStatus::protocolError);
	VHAL_CHECK(!rig.transport.IsOpen());
	std::vector<ClientFrame> frames = ClientFrames(rig.socket);
	VHAL_CHECK(!frames.empty());
	VHAL_CHECK_EQ(frames.back().firstByte, 0x88U);
	VHAL_CHECK_EQ(frames.back().payload[0], 0x03U);
	VHAL_CHECK_EQ(frames.back().payload[1], 0xEBU);
}


TEST_CASE(PeerCloseGivesNoConnectionAfterTheBufferedBytes) {
	Rig rig;
	VHAL_CHECK_EQ(OpenWith(rig, kAcceptedHead, BinaryFrame("Z")), ResultStatus::ok);
	rig.socket.Queue(ServerFrame(true, 0x8, Frame{ 0x03U, 0xE8U }));
	std::array<uint8, 64> buffer{};

	Result<uint32> bytes = ReadInto(rig, buffer, 16, 100U);
	VHAL_CHECK_EQ(bytes.Value(), 1U);
	VHAL_CHECK(TextOf(buffer, 1) == "Z");

	Result<uint32> closed = ReadInto(rig, buffer, 16, 100U);
	VHAL_CHECK_EQ(StatusOf(closed), ResultStatus::noConnection);
	VHAL_CHECK(!rig.transport.IsOpen());
}


TEST_CASE(ReadWithNothingArrivingReturnsZero) {
	Rig rig;
	VHAL_CHECK_EQ(OpenWith(rig, kAcceptedHead), ResultStatus::ok);
	std::array<uint8, 64> buffer{};
	uint32 before = rig.socket.nowMs;
	Result<uint32> none = ReadInto(rig, buffer, 16, 0U);
	VHAL_CHECK_EQ(none.Value(), 0U);
	VHAL_CHECK_EQ(rig.socket.nowMs, before);

	Result<uint32> waited = ReadInto(rig, buffer, 16, 100U);
	VHAL_CHECK_EQ(waited.Value(), 0U);
	VHAL_CHECK(rig.transport.IsOpen());
}


TEST_CASE(CloseSendsACloseFrameAndWaitsForTheAnswer) {
	Rig rig;
	VHAL_CHECK_EQ(OpenWith(rig, kAcceptedHead, ServerFrame(true, 0x8, Frame{ 0x03U, 0xE8U })), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.transport.Close(), ResultStatus::ok);
	VHAL_CHECK(!rig.transport.IsOpen());
	VHAL_CHECK_EQ(rig.socket.closeCount, 1);
	std::vector<ClientFrame> frames = ClientFrames(rig.socket);
	VHAL_CHECK_EQ(frames.size(), 1U);
	VHAL_CHECK_EQ(frames[0].firstByte, 0x88U);
	VHAL_CHECK_EQ(frames[0].payload[1], 0xE8U);
}


// The clock of the client is the simulated clock of the socket under test. The socket advances it on each empty read, so a client wait ends.
static const ScriptedSocket* clockSocket = nullptr;


static uint32 WebSocketTestNowMs() {
	return (clockSocket != nullptr) ? clockSocket->nowMs : 0U;
}


using WebSocketMqttClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Transport<Mqtt::WebSocketTransport<ScriptedSocket, 512>>().MaxPacketSize(256U).Clock<&WebSocketTestNowMs>();
}>;


// The last PUBLISH that the client's handler received.
struct Received {
	int count = 0;
	std::string topic;
	std::string payload;
};


static Received lastDelivery;


static void RecordMessage(const WebSocketMqttClient::Message& message) {
	lastDelivery.count++;
	lastDelivery.topic = std::string(message.topic);
	lastDelivery.payload = std::string(reinterpret_cast<const char*>(message.payload.data()), message.payload.size());
}


TEST_CASE(MqttClientConnectsPublishesAndReceivesOverWebSocket) {
	lastDelivery = Received();
	Rig rig;
	Frame connack = { 0x20U, 0x02U, 0x00U, 0x00U };
	// The client opens the transport itself in Connect, so the answer is queued here and not opened.
	rig.socket.Queue(Concat(Bytes(kAcceptedHead), ServerFrame(true, 0x2, connack)));
	clockSocket = &rig.socket;

	WebSocketMqttClient client(rig.transport);
	WebSocketMqttClient::ConnectOptions options;
	options.clientIdentifier = "vhal";
	VHAL_CHECK_EQ(client.Connect("broker.example", 1883U, options), ResultStatus::ok);
	client.SetMessageHandler(&RecordMessage);

	std::string text = "hi";
	VHAL_CHECK_EQ(client.Publish("a/b", std::span<const uint8>(Bytes(text)), false), ResultStatus::ok);
	// The client writes a PUBLISH as its head and then its payload, two binary messages (MQTT-6.0.0-2 allows it).
	std::vector<ClientFrame> sent = ClientFrames(rig.socket);
	VHAL_CHECK_EQ(sent.size(), 3U);
	VHAL_CHECK_EQ(sent[0].payload[0], 0x10U);
	VHAL_CHECK_EQ(sent[1].payload[0], 0x30U);
	VHAL_CHECK(sent[2].payload == Frame({ 'h', 'i' }));

	Frame publish = { 0x30U, 0x07U, 0x00U, 0x03U, 'a', '/', 'b', 'h', 'i' };
	rig.socket.Queue(ServerFrame(true, 0x2, publish));
	VHAL_CHECK_EQ(client.Poll(100U), ResultStatus::ok);
	VHAL_CHECK_EQ(lastDelivery.count, 1);
	VHAL_CHECK(lastDelivery.topic == "a/b");
	VHAL_CHECK(lastDelivery.payload == "hi");
	clockSocket = nullptr;
}


int main() {
	TestRunner::RunAll();
	return VhalCheck::Finish("TestWebSocketTransport");
}
