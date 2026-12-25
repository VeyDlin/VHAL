// Tests of the WebSocket route of HttpServer over the host port. The server, the session pool and the raw clients run in one thread: each
// round the clock moves one millisecond and the server steps once, then the clients read. Every wait is bounded by MaximumRounds, so a test
// that cannot finish fails instead of hanging.
#include <VHAL.h>
#include <Adapter/Port/Host/SocketAdapterHost.h>
#include <Adapter/Port/Host/SocketListenerAdapterHost.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Protocols/Network/Http/HttpServer.h>
#include <Protocols/Network/WebSocket/WebSocketRoute.h>
#include <Protocols/Network/WebSocket/WebSocketServer.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>


namespace {

// The bound of every wait, in rounds. Each round advances the clock by one millisecond and reads the clients with a short timeout.
constexpr std::size_t MaximumRounds = 500U;

// The read limit of a client, in milliseconds: a round waits this long for bytes.
constexpr uint32 ClientPollMs = 10U;

// The size of one client read.
constexpr uint32 ReadChunkBytes = 512U;

// The listener pool and the HTTP server share this many slots. A WebSocket session holds one slot of each until its socket closes.
constexpr uint8 PoolSlots = 3;

// The sessions of the WebSocket server. The pool of the server is smaller than the slots of the listener, so a full pool is reached
// with the listener still accepting.
constexpr uint8 SessionSlots = 2;

// The request line, header line and capture limits. The capture holds the handshake headers of one request.
constexpr std::size_t LineLimitBytes = 128U;
constexpr std::size_t CaptureLimitBytes = 256U;

// The largest message of a session, in payload bytes.
constexpr std::size_t MessageLimitBytes = 1024U;

// The key of the RFC 6455 example and its accept value.
constexpr std::string_view ExampleKey = "dGhlIHNhbXBsZSBub25jZQ==";
constexpr std::string_view ExampleAccept = "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=";

// The mask of every client frame. The masked payload is unmasked by the server.
constexpr std::array<uint8, 4> MaskKey = { 0x37U, 0xFAU, 0x21U, 0x3DU };

// The subprotocols that the test server accepts.
constexpr std::array<std::string_view, 1> SupportedProtocols = { "chat" };

// The size of each message of the peer-that-stops-reading test, and the most messages it sends before it gives up.
constexpr std::size_t LargeBinaryBytes = 8U * 1024U * 1024U;
constexpr std::size_t MaximumStalledSends = 32U;

// The write timeout of the peer-that-stops-reading test, and the time that its send may take in real time with some slack.
constexpr uint32 StalledWriteTimeoutMs = 200U;
constexpr uint64 StalledSlackMs = 2000U;


// The HTTP route that answers beside the WebSocket route.
void StatusHandler(HttpExchange& exchange) {
	exchange.Respond(200U, "ok");
}


// The session pool of the test server: it echoes each complete message to the session that sent it.
WebSocketServer<SessionSlots, MessageLimitBytes> chatServer;


using Routes = HttpRouteSet<+[]() {
	return KeepWebSocketHandshakeHeaders(HttpRouteBuilder()
		.Get("/status", &StatusHandler)
		.Get("/ws", &WebSocketUpgrade<chatServer>));
}>;


using Listener = SocketListenerAdapterHost<PoolSlots>;
using Server = HttpServer<Routes, PoolSlots, LineLimitBytes, CaptureLimitBytes>;


// What the callbacks of the test server recorded.
std::size_t openCount = 0U;
WebSocketSessionId lastOpenId;
std::string lastProtocol;
std::size_t closeCount = 0U;
WebSocketSessionId lastCloseId;
uint16 lastCloseCode = 0U;

// The message that the echo is assembling, and whether it is text.
std::string assembled;
bool assembledText = false;


std::span<const uint8> Bytes(std::string_view text) {
	return std::span<const uint8>(reinterpret_cast<const uint8 *>(text.data()), text.size());
}


void OnOpen(WebSocketSessionId id, std::string_view protocol) {
	openCount++;
	lastOpenId = id;
	lastProtocol.assign(protocol.data(), protocol.size());
}


void OnClose(WebSocketSessionId id, uint16 code) {
	closeCount++;
	lastCloseId = id;
	lastCloseCode = code;
}


// Collects one message, then echoes it whole to the session that sent it: text as text, binary as binary.
void OnMessage(WebSocketSessionId id, std::span<const uint8> piece, bool text, bool first, bool last) {
	if (first) {
		assembled.clear();
		assembledText = text;
	}

	assembled.append(reinterpret_cast<const char *>(piece.data()), piece.size());
	if (!last) {
		return;
	}

	if (assembledText) {
		chatServer.SendText(id, assembled);
	} else {
		chatServer.SendBinary(id, Bytes(assembled));
	}
}


void ResetState() {
	openCount = 0U;
	lastOpenId = WebSocketSessionId();
	lastProtocol.clear();
	closeCount = 0U;
	lastCloseId = WebSocketSessionId();
	lastCloseCode = 0U;
	assembled.clear();
	assembledText = false;
	chatServer.onOpen = &OnOpen;
	chatServer.onMessage = &OnMessage;
	chatServer.onClose = &OnClose;
	chatServer.SetSupportedProtocols(SupportedProtocols);
	chatServer.SetTimeouts(5000U, 1000U);
}


// A listener on port 0 and the server over it. The test starts the listener with Start(). When the fixture ends, the pool settles, so no
// session of the test outlives its socket.
class ServerFixture {
public:
	Listener listener;
	Server server;


	ServerFixture()
		: server(listener) {
		ResetState();
	}


	ServerFixture(const ServerFixture&) = delete;
	ServerFixture& operator=(const ServerFixture&) = delete;


	~ServerFixture() {
		for (std::size_t roundIndex = 0U; roundIndex < MaximumRounds; roundIndex++) {
			server.Process();
			chatServer.Process();
		}
	}


	ResultStatus Start() {
		SocketListenerAdapter::Parameters parameters;
		return listener.SetParameters(parameters);
	}
};


// One round: the clock moves one millisecond, the HTTP server steps once, and the sessions step once.
void Pump(ServerFixture& fixture) {
	VhalSim::AdvanceMs(1U);
	fixture.server.Process();
	chatServer.Process();
}


// Connects a raw client to the listener on 127.0.0.1. The client reads with a short timeout.
bool Connect(ServerFixture& fixture, SocketAdapterHost& client) {
	Result<uint16> port = fixture.listener.GetLocalPort();
	if (port.IsErr()) {
		return false;
	}

	client.SetIoTimeout(ClientPollMs);
	return client.Open("127.0.0.1", port.Value()) == ResultStatus::ok;
}


ResultStatus Send(SocketAdapterHost& client, std::string_view text) {
	return client.WriteByteArray(reinterpret_cast<const uint8 *>(text.data()), static_cast<uint32>(text.size()));
}


// Sends the text one byte at a time, so every byte is its own read on the server.
ResultStatus SendByteAtATime(SocketAdapterHost& client, std::string_view text) {
	for (std::size_t byteIndex = 0U; byteIndex < text.size(); byteIndex++) {
		ResultStatus status = Send(client, text.substr(byteIndex, 1U));
		if (status != ResultStatus::ok) {
			return status;
		}
	}

	return ResultStatus::ok;
}


// One client read, appended to received. Returns the read status: ok, timeout or the error of the connection.
ResultStatus ReadOnce(SocketAdapterHost& client, std::string& received) {
	std::array<uint8, ReadChunkBytes> buffer{};
	Result<uint32> result = client.ReadByteArray(buffer.data(), ReadChunkBytes);
	if (result.IsErr()) {
		return result.Error();
	}

	received.append(reinterpret_cast<const char *>(buffer.data()), static_cast<std::size_t>(result.Value()));
	return ResultStatus::ok;
}


// Drives the server and reads the client until received holds count bytes. False when the rounds run out first.
bool ReadBytes(ServerFixture& fixture, SocketAdapterHost& client, std::string& received, std::size_t count) {
	for (std::size_t roundIndex = 0U; roundIndex < MaximumRounds && received.size() < count; roundIndex++) {
		Pump(fixture);
		ReadOnce(client, received);
	}

	return received.size() >= count;
}


// Drives the server until the head of a response (up to its blank line) has arrived. The head is returned with its blank line, and the
// bytes after it stay in received.
bool ReadHead(ServerFixture& fixture, SocketAdapterHost& client, std::string& received, std::string& head) {
	for (std::size_t roundIndex = 0U; roundIndex < MaximumRounds; roundIndex++) {
		std::size_t end = received.find("\r\n\r\n");
		if (end != std::string::npos) {
			head = received.substr(0U, end + 4U);
			received.erase(0U, end + 4U);
			return true;
		}

		Pump(fixture);
		ReadOnce(client, received);
	}

	return false;
}


// Drives the server until the client sees the connection closed. False when the rounds run out first.
bool ReadUntilClosed(ServerFixture& fixture, SocketAdapterHost& client, std::string& received) {
	for (std::size_t roundIndex = 0U; roundIndex < MaximumRounds; roundIndex++) {
		Pump(fixture);
		if (ReadOnce(client, received) == ResultStatus::connectionClosed) {
			return true;
		}
	}

	return false;
}


// Runs the server for a number of rounds, reading the client into received. Used to check that nothing else arrives.
void Drain(ServerFixture& fixture, SocketAdapterHost& client, std::string& received, std::size_t rounds) {
	for (std::size_t roundIndex = 0U; roundIndex < rounds; roundIndex++) {
		Pump(fixture);
		ReadOnce(client, received);
	}
}


// A client frame with the payload of at most 125 bytes, masked with MaskKey.
std::string MaskedFrame(uint8 firstByte, std::string_view payload) {
	std::string frame;
	frame.push_back(static_cast<char>(firstByte));
	frame.push_back(static_cast<char>(0x80U | static_cast<uint8>(payload.size())));
	for (uint8 keyByte : MaskKey) {
		frame.push_back(static_cast<char>(keyByte));
	}

	for (std::size_t index = 0U; index < payload.size(); index++) {
		frame.push_back(static_cast<char>(static_cast<uint8>(payload[index]) ^ MaskKey[index % MaskKey.size()]));
	}

	return frame;
}


// An unmasked server frame with the payload of at most 125 bytes.
std::string ServerFrame(uint8 firstByte, std::string_view payload) {
	std::string frame;
	frame.push_back(static_cast<char>(firstByte));
	frame.push_back(static_cast<char>(static_cast<uint8>(payload.size())));
	frame.append(payload.data(), payload.size());
	return frame;
}


// The two bytes of a close code, big endian.
std::string CodeBytes(uint16 code) {
	std::string bytes;
	bytes.push_back(static_cast<char>(static_cast<uint8>(code >> 8U)));
	bytes.push_back(static_cast<char>(static_cast<uint8>(code & 0xFFU)));
	return bytes;
}


// The upgrade request of the tests, with extra header lines added before the blank line.
std::string UpgradeRequest(std::string_view extraHeaders) {
	std::string request = "GET /ws HTTP/1.1\r\nHost: test\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n";
	request += "Sec-WebSocket-Key: ";
	request += ExampleKey;
	request += "\r\nSec-WebSocket-Version: 13\r\n";
	request += extraHeaders;
	request += "\r\n";
	return request;
}


// The 101 head that the example key gets, with the protocol line when one is given.
std::string SwitchingHead(std::string_view protocolLine) {
	std::string head = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ";
	head += ExampleAccept;
	head += "\r\n";
	head += protocolLine;
	head += "\r\n";
	return head;
}


// Opens a client, sends the upgrade, and reads the 101 head. The client is left with the bytes after its head in received.
bool Upgrade(ServerFixture& fixture, SocketAdapterHost& client, std::string& received, std::string_view extraHeaders) {
	if (!Connect(fixture, client)) {
		return false;
	}

	if (Send(client, UpgradeRequest(extraHeaders)) != ResultStatus::ok) {
		return false;
	}

	std::string head;
	return ReadHead(fixture, client, received, head) && head == SwitchingHead("");
}


void SendsExpectedServerBytes(ServerFixture& fixture, SocketAdapterHost& client, std::string_view expected) {
	std::string got;
	VHAL_CHECK(ReadBytes(fixture, client, got, expected.size()));
	VHAL_CHECK_EQ(got, expected);
}


// Drives the server until a session has ended, which the close callback reports. False when the rounds run out first.
bool WaitUntilEnded(ServerFixture& fixture) {
	for (std::size_t roundIndex = 0U; roundIndex < MaximumRounds; roundIndex++) {
		if (closeCount > 0U) {
			return true;
		}

		Pump(fixture);
	}

	return false;
}


void RouteHandshakeEchoesProtocolAndCloseFromPeer() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	std::string received;
	std::string head;
	VHAL_CHECK_EQ(Send(client, UpgradeRequest("Sec-WebSocket-Protocol: chat\r\n")), ResultStatus::ok);
	VHAL_CHECK(ReadHead(fixture, client, received, head));
	VHAL_CHECK_EQ(head, SwitchingHead("Sec-WebSocket-Protocol: chat\r\n"));
	VHAL_CHECK_EQ(openCount, std::size_t(1U));
	VHAL_CHECK_EQ(lastProtocol, "chat");

	// The peer closes with 1000: the server echoes the code, closes, and reports it.
	VHAL_CHECK_EQ(Send(client, MaskedFrame(0x88U, CodeBytes(1000U))), ResultStatus::ok);
	VHAL_CHECK(ReadUntilClosed(fixture, client, received));
	VHAL_CHECK_EQ(received, ServerFrame(0x88U, CodeBytes(1000U)));
	VHAL_CHECK_EQ(closeCount, std::size_t(1U));
	VHAL_CHECK_EQ(lastCloseCode, uint16(1000U));
	VHAL_CHECK(!chatServer.IsOpen(lastCloseId));
}


void RouteTextBinaryAndPingAreEchoed() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	std::string received;
	VHAL_CHECK(Upgrade(fixture, client, received, ""));

	VHAL_CHECK_EQ(Send(client, MaskedFrame(0x81U, "hello")), ResultStatus::ok);
	SendsExpectedServerBytes(fixture, client, ServerFrame(0x81U, "hello"));

	const std::string binary = { 0x00, 0x01, static_cast<char>(0xFF) };
	VHAL_CHECK_EQ(Send(client, MaskedFrame(0x82U, binary)), ResultStatus::ok);
	SendsExpectedServerBytes(fixture, client, ServerFrame(0x82U, binary));

	VHAL_CHECK_EQ(Send(client, MaskedFrame(0x89U, "abc")), ResultStatus::ok);
	SendsExpectedServerBytes(fixture, client, ServerFrame(0x8AU, "abc"));

	VHAL_CHECK_EQ(Send(client, MaskedFrame(0x88U, CodeBytes(1000U))), ResultStatus::ok);
	VHAL_CHECK(ReadUntilClosed(fixture, client, received));
	VHAL_CHECK_EQ(lastCloseCode, uint16(1000U));
}


void RouteFragmentsAndSplitBytesAreEchoedWhole() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	std::string received;
	VHAL_CHECK(Upgrade(fixture, client, received, ""));

	// A text message in three fragments, each frame sent one byte at a time.
	VHAL_CHECK_EQ(SendByteAtATime(client, MaskedFrame(0x01U, "hel")), ResultStatus::ok);
	VHAL_CHECK_EQ(SendByteAtATime(client, MaskedFrame(0x00U, "lo")), ResultStatus::ok);
	VHAL_CHECK_EQ(SendByteAtATime(client, MaskedFrame(0x80U, "!")), ResultStatus::ok);
	SendsExpectedServerBytes(fixture, client, ServerFrame(0x81U, "hello!"));

	// A binary message in two fragments.
	VHAL_CHECK_EQ(Send(client, MaskedFrame(0x02U, "ab")), ResultStatus::ok);
	VHAL_CHECK_EQ(Send(client, MaskedFrame(0x80U, "c")), ResultStatus::ok);
	SendsExpectedServerBytes(fixture, client, ServerFrame(0x82U, "abc"));

	VHAL_CHECK_EQ(Send(client, MaskedFrame(0x88U, CodeBytes(1000U))), ResultStatus::ok);
	VHAL_CHECK(ReadUntilClosed(fixture, client, received));
}


void TwoSessionsBroadcastAndHttpBetweenFrames() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost first;
	SocketAdapterHost second;
	SocketAdapterHost plain;
	std::string firstReceived;
	std::string secondReceived;
	std::string plainReceived;
	VHAL_CHECK(Upgrade(fixture, first, firstReceived, ""));
	WebSocketSessionId firstId = lastOpenId;
	VHAL_CHECK(Upgrade(fixture, second, secondReceived, ""));
	VHAL_CHECK_EQ(openCount, std::size_t(2U));
	VHAL_CHECK(firstId.slot != lastOpenId.slot);

	// A text frame from the first session is echoed while a plain request on another connection is served.
	VHAL_CHECK(Connect(fixture, plain));
	VHAL_CHECK_EQ(Send(first, MaskedFrame(0x81U, "x")), ResultStatus::ok);
	VHAL_CHECK_EQ(Send(plain, "GET /status HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	std::string plainAnswer;
	VHAL_CHECK(ReadBytes(fixture, plain, plainAnswer, std::string_view("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok").size()));
	VHAL_CHECK_EQ(plainAnswer, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
	SendsExpectedServerBytes(fixture, first, ServerFrame(0x81U, "x"));

	// Broadcast reaches both sessions.
	VHAL_CHECK_EQ(chatServer.Broadcast("news"), ResultStatus::ok);
	SendsExpectedServerBytes(fixture, first, ServerFrame(0x81U, "news"));
	SendsExpectedServerBytes(fixture, second, ServerFrame(0x81U, "news"));

	VHAL_CHECK(chatServer.IsOpen(firstId));
	VHAL_CHECK_EQ(chatServer.SendText(firstId, "direct"), ResultStatus::ok);
	SendsExpectedServerBytes(fixture, first, ServerFrame(0x81U, "direct"));

	VHAL_CHECK_EQ(Send(first, MaskedFrame(0x88U, CodeBytes(1000U))), ResultStatus::ok);
	VHAL_CHECK_EQ(Send(second, MaskedFrame(0x88U, CodeBytes(1000U))), ResultStatus::ok);
	VHAL_CHECK(ReadUntilClosed(fixture, first, firstReceived));
	VHAL_CHECK(ReadUntilClosed(fixture, second, secondReceived));
}


void RefusalMissingKeyIs400() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	VHAL_CHECK_EQ(Send(client, "GET /ws HTTP/1.1\r\nHost: test\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\n\r\n"),
		ResultStatus::ok);
	SendsExpectedServerBytes(fixture, client, "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n");
	VHAL_CHECK_EQ(openCount, std::size_t(0U));
}


void RefusalWrongVersionIs426WithSupportedVersion() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	std::string request = "GET /ws HTTP/1.1\r\nHost: test\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n";
	request += "Sec-WebSocket-Key: ";
	request += ExampleKey;
	request += "\r\nSec-WebSocket-Version: 12\r\n\r\n";
	VHAL_CHECK_EQ(Send(client, request), ResultStatus::ok);
	SendsExpectedServerBytes(fixture, client,
		"HTTP/1.1 426 Upgrade Required\r\nSec-WebSocket-Version: 13\r\nContent-Length: 0\r\n\r\n");
	VHAL_CHECK_EQ(openCount, std::size_t(0U));
}


void RefusalBytesAfterHeadIs400WithoutSwitching() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	// The request and a byte of the next one arrive in one write, so the server cannot take the socket over.
	VHAL_CHECK_EQ(Send(client, UpgradeRequest("") + "x"), ResultStatus::ok);
	SendsExpectedServerBytes(fixture, client, "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n");
	VHAL_CHECK_EQ(openCount, std::size_t(0U));
}


void RefusalFullPoolIs503BeforeSwitching() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost first;
	SocketAdapterHost second;
	SocketAdapterHost third;
	std::string firstReceived;
	std::string secondReceived;
	VHAL_CHECK(Upgrade(fixture, first, firstReceived, ""));
	VHAL_CHECK(Upgrade(fixture, second, secondReceived, ""));

	VHAL_CHECK(Connect(fixture, third));
	VHAL_CHECK_EQ(Send(third, UpgradeRequest("")), ResultStatus::ok);
	SendsExpectedServerBytes(fixture, third, "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\n\r\n");
	VHAL_CHECK_EQ(openCount, std::size_t(2U));

	// A session that ends frees its slot for the next upgrade. The refused connection is still open, so the upgrade uses a fourth one.
	VHAL_CHECK_EQ(Send(first, MaskedFrame(0x88U, CodeBytes(1000U))), ResultStatus::ok);
	VHAL_CHECK(ReadUntilClosed(fixture, first, firstReceived));
	SocketAdapterHost fourth;
	std::string fourthReceived;
	VHAL_CHECK(Upgrade(fixture, fourth, fourthReceived, ""));
	VHAL_CHECK_EQ(openCount, std::size_t(3U));
}


void StaleIdRefusedAfterSlotIsReused() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost first;
	std::string firstReceived;
	VHAL_CHECK(Upgrade(fixture, first, firstReceived, ""));
	WebSocketSessionId oldId = lastOpenId;
	VHAL_CHECK(chatServer.IsOpen(oldId));

	VHAL_CHECK_EQ(Send(first, MaskedFrame(0x88U, CodeBytes(1000U))), ResultStatus::ok);
	VHAL_CHECK(ReadUntilClosed(fixture, first, firstReceived));
	VHAL_CHECK_EQ(closeCount, std::size_t(1U));
	VHAL_CHECK(!chatServer.IsOpen(oldId));
	VHAL_CHECK_EQ(chatServer.SendText(oldId, "late"), ResultStatus::invalidParameter);

	SocketAdapterHost second;
	std::string secondReceived;
	VHAL_CHECK(Upgrade(fixture, second, secondReceived, ""));
	WebSocketSessionId newId = lastOpenId;
	VHAL_CHECK_EQ(newId.slot, oldId.slot);
	VHAL_CHECK(newId.generation != oldId.generation);

	// The old id is still refused, and the new id reaches the new session.
	VHAL_CHECK_EQ(chatServer.SendText(oldId, "late"), ResultStatus::invalidParameter);
	VHAL_CHECK(!chatServer.IsOpen(oldId));
	VHAL_CHECK_EQ(chatServer.SendText(newId, "fresh"), ResultStatus::ok);
	SendsExpectedServerBytes(fixture, second, ServerFrame(0x81U, "fresh"));
}


void CloseFromServerEndsWithPeerReply() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	std::string received;
	VHAL_CHECK(Upgrade(fixture, client, received, ""));
	WebSocketSessionId id = lastOpenId;

	VHAL_CHECK_EQ(chatServer.Close(id, 1001U), ResultStatus::ok);
	VHAL_CHECK_EQ(chatServer.IsOpen(id), false);
	SendsExpectedServerBytes(fixture, client, ServerFrame(0x88U, CodeBytes(1001U)));

	// The peer's close frame ends the session with the code of the server's close.
	VHAL_CHECK_EQ(Send(client, MaskedFrame(0x88U, CodeBytes(1001U))), ResultStatus::ok);
	VHAL_CHECK(WaitUntilEnded(fixture));
	VHAL_CHECK(!chatServer.IsOpen(id));
	VHAL_CHECK_EQ(closeCount, std::size_t(1U));
	VHAL_CHECK_EQ(lastCloseCode, uint16(1001U));
}


void PeerThatStopsReadingFailsWithinWriteTimeoutAndLoopGoesOn() {
	ServerFixture fixture;
	chatServer.SetTimeouts(5000U, StalledWriteTimeoutMs);
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost stalled;
	std::string stalledReceived;
	VHAL_CHECK(Upgrade(fixture, stalled, stalledReceived, ""));
	WebSocketSessionId stalledId = lastOpenId;

	// The stalled peer never reads. Messages are sent until the socket buffers are full: the send that finds them full waits for the write
	// timeout and fails. The bound is MaximumStalledSends, so a socket that takes everything fails the test instead of looping.
	std::string large(LargeBinaryBytes, 'x');
	ResultStatus status = ResultStatus::ok;
	uint64 elapsedMs = 0U;
	for (std::size_t sendIndex = 0U; sendIndex < MaximumStalledSends && status == ResultStatus::ok; sendIndex++) {
		std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
		status = chatServer.BroadcastBinary(Bytes(large));
		std::chrono::steady_clock::time_point end = std::chrono::steady_clock::now();
		elapsedMs = static_cast<uint64>(std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count());
	}

	VHAL_CHECK_EQ(status, ResultStatus::timeout);
	VHAL_CHECK(elapsedMs < StalledWriteTimeoutMs + StalledSlackMs);
	VHAL_CHECK_EQ(closeCount, std::size_t(1U));
	VHAL_CHECK_EQ(lastCloseCode, uint16(1006U));
	VHAL_CHECK(!chatServer.IsOpen(stalledId));

	// The loop goes on: a plain request is served, and a new session upgrades.
	SocketAdapterHost plain;
	VHAL_CHECK(Connect(fixture, plain));
	VHAL_CHECK_EQ(Send(plain, "GET /status HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	SendsExpectedServerBytes(fixture, plain, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");

	SocketAdapterHost next;
	std::string nextReceived;
	VHAL_CHECK(Upgrade(fixture, next, nextReceived, ""));
	chatServer.SetTimeouts(5000U, 1000U);
}


void SlotReturnLetsUpgradeAtListenerLimit() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost first;
	SocketAdapterHost second;
	SocketAdapterHost idle;
	std::string firstReceived;
	std::string secondReceived;
	VHAL_CHECK(Upgrade(fixture, first, firstReceived, ""));
	VHAL_CHECK(Upgrade(fixture, second, secondReceived, ""));
	std::string idleReceived;
	VHAL_CHECK(Connect(fixture, idle));
	Drain(fixture, idle, idleReceived, 2U);

	// Every pool slot of the listener is in use: a new connection waits in the queue and gets no answer.
	SocketAdapterHost waiting;
	std::string waitingReceived;
	VHAL_CHECK(Connect(fixture, waiting));
	VHAL_CHECK_EQ(Send(waiting, UpgradeRequest("")), ResultStatus::ok);
	Drain(fixture, waiting, waitingReceived, 20U);
	VHAL_CHECK(waitingReceived.empty());
	VHAL_CHECK_EQ(openCount, std::size_t(2U));

	// The first session ends, its socket closes, and the queued connection is accepted and upgraded.
	VHAL_CHECK_EQ(Send(first, MaskedFrame(0x88U, CodeBytes(1000U))), ResultStatus::ok);
	VHAL_CHECK(ReadUntilClosed(fixture, first, firstReceived));
	std::string head;
	VHAL_CHECK(ReadHead(fixture, waiting, waitingReceived, head));
	VHAL_CHECK_EQ(head, SwitchingHead(""));
	VHAL_CHECK_EQ(openCount, std::size_t(3U));
}


}


// The passes of the sessions up to the first one that did nothing, which is not counted. The clock stands still, so the bytes that wait in the
// socket are the only reason for a pass to return true.
std::size_t PassesThatDidSomething() {
	std::size_t passes = 0U;
	while (passes < MaximumRounds && chatServer.Process()) {
		passes++;
	}

	return passes;
}


// The pool tells whether a session did something: false for a quiet session, true while the pieces of a long message wait, and true when the
// session ends.
void ProcessTellsWhenWorkMayBeLeft() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	std::string received;
	VHAL_CHECK(Upgrade(fixture, client, received, ""));
	VHAL_CHECK_EQ(PassesThatDidSomething(), std::size_t(0U));

	const std::string text(100U, 'a');
	VHAL_CHECK_EQ(Send(client, MaskedFrame(0x81U, text)), ResultStatus::ok);
	std::size_t passes = 0U;
	for (std::size_t roundIndex = 0U; roundIndex < MaximumRounds && passes == 0U; roundIndex++) {
		passes = PassesThatDidSomething();
	}

	VHAL_CHECK(passes > 0U);
	SendsExpectedServerBytes(fixture, client, ServerFrame(0x81U, text));

	VHAL_CHECK_EQ(Send(client, MaskedFrame(0x88U, CodeBytes(1000U))), ResultStatus::ok);
	passes = 0U;
	for (std::size_t roundIndex = 0U; roundIndex < MaximumRounds && passes == 0U; roundIndex++) {
		passes = PassesThatDidSomething();
	}

	VHAL_CHECK(passes > 0U);
	VHAL_CHECK_EQ(closeCount, std::size_t(1U));
	VHAL_CHECK_EQ(PassesThatDidSomething(), std::size_t(0U));
}


int main() {
	const struct TestCase {
		const char *name;
		void (*run)();
	} cases[] = {
		{ "websocket-route-handshake-protocol-close", RouteHandshakeEchoesProtocolAndCloseFromPeer },
		{ "websocket-route-text-binary-ping", RouteTextBinaryAndPingAreEchoed },
		{ "websocket-route-fragments-split-bytes", RouteFragmentsAndSplitBytesAreEchoedWhole },
		{ "websocket-route-two-sessions-broadcast-http", TwoSessionsBroadcastAndHttpBetweenFrames },
		{ "websocket-route-refusal-missing-key-400", RefusalMissingKeyIs400 },
		{ "websocket-route-refusal-version-426", RefusalWrongVersionIs426WithSupportedVersion },
		{ "websocket-route-refusal-bytes-after-head-400", RefusalBytesAfterHeadIs400WithoutSwitching },
		{ "websocket-route-refusal-full-pool-503", RefusalFullPoolIs503BeforeSwitching },
		{ "websocket-route-stale-id-refused", StaleIdRefusedAfterSlotIsReused },
		{ "websocket-route-close-from-server", CloseFromServerEndsWithPeerReply },
		{ "websocket-route-stalled-peer-write-timeout", PeerThatStopsReadingFailsWithinWriteTimeoutAndLoopGoesOn },
		{ "websocket-route-slot-return-at-listener-limit", SlotReturnLetsUpgradeAtListenerLimit },
		{ "websocket-route-process-tells-when-work-is-left", ProcessTellsWhenWorkMayBeLeft },
	};

	for (const TestCase &testCase : cases) {
		int before = VhalCheck::failCount;
		testCase.run();
		if (VhalCheck::failCount != before) {
			std::fprintf(stderr, "case failed: %s\n", testCase.name);
		}
	}

	return VhalCheck::Finish("TestWebSocketRoute");
}
