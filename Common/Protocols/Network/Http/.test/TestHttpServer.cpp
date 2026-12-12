// Tests of HttpServer over the host port. The server and a raw client run in one thread: the client reads after each Process() round,
// and the clock of the test is advanced one millisecond per round, so the timeouts are deterministic. Every wait is bounded by
// MaximumRounds; a test that cannot finish fails instead of hanging.
#include <VHAL.h>
#include <Adapter/Port/Host/SocketAdapterHost.h>
#include <Adapter/Port/Host/SocketListenerAdapterHost.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Protocols/Network/Http/HttpServer.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <thread>


namespace {

// The bound of every wait, in rounds. Each round advances the clock by one millisecond and reads the client with a short timeout.
constexpr std::size_t MaximumRounds = 500U;

// The bound of the reader thread of a large transfer, in reads. A read that waits ends after the client poll limit.
constexpr std::size_t MaximumReadRounds = 200000U;

// The read limit of the client, in milliseconds: a round waits this long for bytes.
constexpr uint32 ClientPollMs = 10U;

// The size of one client read.
constexpr uint32 ReadChunkBytes = 512U;

// The listener pool and the server share this many connection slots.
constexpr uint8 SlotCount = 4;

// The request line limit and the capture limit of the server.
constexpr std::size_t LineLimitBytes = 64U;
constexpr std::size_t CaptureLimitBytes = 64U;

// The response deadline that the slow-reader and the healthy-reader tests set, in milliseconds of real time.
constexpr uint32 ResponseDeadlineTestMs = 200U;

// A slow reader must be given up within the deadline plus SlackTestMs, and always before GiveUpBoundMs, both in real time.
constexpr uint64 SlackTestMs = 1000U;
constexpr uint64 GiveUpBoundMs = 3000U;

// The body of the large response: 4 MB in pieces of 64 KB, which is more than the socket buffers of both ends can hold.
constexpr std::size_t LargeBodyBytes = 4U * 1024U * 1024U;
constexpr std::size_t LargePieceBytes = 64U * 1024U;


// The bytes that the body receiver of an upload handler collected, and the number of pieces it was given.
std::string receivedBody;
std::size_t receivedPieces = 0U;

// What the upgrade handler got from TakeOver, and the connection it handed over (null when it was not handed over).
ResultStatus takeOverStatus = ResultStatus::ok;
SocketAdapter *upgradedSocket = nullptr;

// The piece that the large handler writes again and again, what its last write returned, and whether it has returned.
std::array<uint8, LargePieceBytes> largePiece{};
ResultStatus largeWriteStatus = ResultStatus::ok;
bool largeHandlerReturned = false;


std::span<const uint8> Bytes(std::string_view text) {
	return std::span<const uint8>(reinterpret_cast<const uint8 *>(text.data()), text.size());
}


void ResetState() {
	receivedBody.clear();
	receivedPieces = 0U;
	takeOverStatus = ResultStatus::ok;
	upgradedSocket = nullptr;
	largeWriteStatus = ResultStatus::ok;
	largeHandlerReturned = false;
}


void OkHandler(HttpExchange& exchange) {
	exchange.Respond(200U, std::string_view());
}


void HelloHandler(HttpExchange& exchange) {
	exchange.Respond(200U, "hello");
}


void DeviceHandler(HttpExchange& exchange) {
	uint32 identifier = 0U;
	if (!exchange.ReadParameter<uint32>("id", identifier)) {
		return;
	}

	std::string text = "device " + std::to_string(identifier);
	exchange.Respond(200U, text);
}


void UploadReceiver(std::span<const uint8> piece) {
	receivedBody.append(reinterpret_cast<const char *>(piece.data()), piece.size());
	receivedPieces++;
}


void UploadHandler(HttpExchange& exchange) {
	exchange.ReceiveBody(&UploadReceiver);
	exchange.Respond(200U, "ok");
}


void UpgradeHandler(HttpExchange& exchange) {
	exchange.Begin(101U);
	exchange.AddHeader("Upgrade", "echo");
	exchange.AddHeader("Connection", "Upgrade");
	exchange.EndHeaders();
	takeOverStatus = exchange.TakeOver();
	if (takeOverStatus == ResultStatus::ok) {
		upgradedSocket = &exchange.Socket();
	}
}


void ChunkedHandler(HttpExchange& exchange) {
	exchange.Begin(200U);
	exchange.StartChunked();
	exchange.WriteBody(Bytes("hello"));
	exchange.WriteBody(Bytes("world"));
	exchange.FinishBody();
}


// Writes nothing, so the server answers 500.
void SilentHandler(HttpExchange& exchange) {
	(void)exchange;
}


// Each handler below leaves its response incomplete, or complete without a body, for the incomplete-response and keep-alive tests.
void BeginOnlyHandler(HttpExchange& exchange) {
	exchange.Begin(200U);
}


void ShortBodyHandler(HttpExchange& exchange) {
	exchange.Begin(200U);
	exchange.StartBody(10U);
	exchange.WriteBody(Bytes("abcd"));
}


void UnfinishedChunkedHandler(HttpExchange& exchange) {
	exchange.Begin(200U);
	exchange.StartChunked();
	exchange.WriteBody(Bytes("hi"));
}


void NoFramingHandler(HttpExchange& exchange) {
	exchange.Begin(200U);
	exchange.EndHeaders();
}


void NoContentHandler(HttpExchange& exchange) {
	exchange.Begin(204U);
	exchange.EndHeaders();
}


void FixedLengthHandler(HttpExchange& exchange) {
	exchange.Begin(200U);
	exchange.StartBody(10U);
}


// Writes the large body in pieces, and stops at the first write that fails.
void LargeBodyHandler(HttpExchange& exchange) {
	exchange.Begin(200U);
	exchange.StartBody(LargeBodyBytes);
	for (std::size_t sent = 0U; sent < LargeBodyBytes; sent += LargePieceBytes) {
		largeWriteStatus = exchange.WriteBody(std::span<const uint8>(largePiece));
		if (largeWriteStatus != ResultStatus::ok) {
			break;
		}
	}

	if (largeWriteStatus == ResultStatus::ok) {
		exchange.FinishBody();
	}

	largeHandlerReturned = true;
}


using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder()
		.Get("/ok", &OkHandler)
		.Get("/large", &LargeBodyHandler)
		.Get("/hello", &HelloHandler)
		.Post("/upload", &UploadHandler)
		.Get("/devices/{id}", &DeviceHandler)
		.Get("/upgrade", &UpgradeHandler)
		.Get("/chunked", &ChunkedHandler)
		.Get("/silent", &SilentHandler)
		.Get("/begin-only", &BeginOnlyHandler)
		.Get("/short-body", &ShortBodyHandler)
		.Get("/unfinished-chunked", &UnfinishedChunkedHandler)
		.Get("/no-framing", &NoFramingHandler)
		.Get("/no-content", &NoContentHandler)
		.Get("/fixed-length", &FixedLengthHandler)
		.Post("/upgrade-post", &UpgradeHandler);
}>;

using Listener = SocketListenerAdapterHost<SlotCount>;
using Server = HttpServer<Routes, SlotCount, LineLimitBytes, CaptureLimitBytes>;


// A listener on port 0 and the server over it. The test starts the listener with Start().
class ServerFixture {
public:
	Listener listener;
	Server server;


	ServerFixture()
		: server(listener) {
	}


	ServerFixture(const ServerFixture&) = delete;
	ServerFixture& operator=(const ServerFixture&) = delete;


	ResultStatus Start() {
		SocketListenerAdapter::Parameters parameters;
		return listener.SetParameters(parameters);
	}
};


// One round: the clock moves one millisecond and the server steps once.
void Pump(ServerFixture& fixture) {
	VhalSim::AdvanceMs(1U);
	fixture.server.Process();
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


// Sends the text to the server. The write waits for the client's send timeout.
ResultStatus Send(SocketAdapterHost& client, std::string_view text) {
	return client.WriteByteArray(reinterpret_cast<const uint8 *>(text.data()), static_cast<uint32>(text.size()));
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


// Drives the server and reads the client until the connection is closed by the server. False when the rounds run out first, or when
// a read fails in another way.
bool ReadUntilClosed(ServerFixture& fixture, SocketAdapterHost& client, std::string& received, std::size_t rounds = MaximumRounds) {
	for (std::size_t roundIndex = 0U; roundIndex < rounds; roundIndex++) {
		Pump(fixture);
		ResultStatus status = ReadOnce(client, received);
		if (status == ResultStatus::connectionClosed) {
			return true;
		}

		if (status != ResultStatus::ok && status != ResultStatus::timeout) {
			return false;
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


constexpr std::string_view OkResponse = "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n";


void ServerGetBodylessOkReturnsExactBytes() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /ok HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, OkResponse.size()));
	VHAL_CHECK_EQ(received, OkResponse);
}


void ServerKeepAliveAnswersTwoRequests() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	const std::string_view helloResponse = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello";

	VHAL_CHECK_EQ(Send(client, "GET /hello HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	std::string first;
	VHAL_CHECK(ReadBytes(fixture, client, first, helloResponse.size()));
	VHAL_CHECK_EQ(first, helloResponse);

	VHAL_CHECK_EQ(Send(client, "GET /hello HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	std::string second;
	VHAL_CHECK(ReadBytes(fixture, client, second, helloResponse.size()));
	VHAL_CHECK_EQ(second, helloResponse);
}


void ServerConnectionCloseEndsAfterResponse() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /ok HTTP/1.1\r\nHost: test\r\nConnection: close\r\n\r\n"), ResultStatus::ok);

	std::string received;
	VHAL_CHECK(ReadUntilClosed(fixture, client, received));
	VHAL_CHECK_EQ(received, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
}


void ServerSplitRequestByteAtATime() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	const std::string_view request = "GET /ok HTTP/1.1\r\nHost: test\r\n\r\n";
	for (std::size_t byteIndex = 0U; byteIndex < request.size(); byteIndex++) {
		VHAL_CHECK_EQ(Send(client, request.substr(byteIndex, 1U)), ResultStatus::ok);
		Pump(fixture);
	}

	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, OkResponse.size()));
	VHAL_CHECK_EQ(received, OkResponse);
}


void ServerPostBodyStreamedInPieces() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	VHAL_CHECK_EQ(Send(client, "POST /upload HTTP/1.1\r\nHost: test\r\nContent-Length: 11\r\n\r\n"), ResultStatus::ok);
	Pump(fixture);
	VHAL_CHECK_EQ(Send(client, "hel"), ResultStatus::ok);
	Pump(fixture);
	VHAL_CHECK_EQ(Send(client, "lo wo"), ResultStatus::ok);
	Pump(fixture);
	VHAL_CHECK_EQ(Send(client, "rld"), ResultStatus::ok);

	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, std::string_view("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok").size()));
	VHAL_CHECK_EQ(received, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
	Drain(fixture, client, received, 20U);
	VHAL_CHECK_EQ(receivedBody, "hello world");
	VHAL_CHECK(receivedPieces >= 2U);
	VHAL_CHECK_EQ(receivedBody.size(), 11U);
}


void ServerUnknownPathIs404ThenClose() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /nowhere HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	std::string received;
	VHAL_CHECK(ReadUntilClosed(fixture, client, received));
	VHAL_CHECK_EQ(received, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
}


void ServerKnownPathOtherMethodIs405WithAllow() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "POST /hello HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	std::string received;
	VHAL_CHECK(ReadUntilClosed(fixture, client, received));
	VHAL_CHECK_EQ(
		received,
		"HTTP/1.1 405 Method Not Allowed\r\nAllow: GET, HEAD\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
}


void ServerHeadRunsGetWithoutBody() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	const std::string_view headResponse = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\n";
	VHAL_CHECK_EQ(Send(client, "HEAD /hello HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, headResponse.size()));

	// The next response starts right after the head: a body of the HEAD would appear here before it.
	VHAL_CHECK_EQ(Send(client, "GET /ok HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	std::string expected = std::string(headResponse) + std::string(OkResponse);
	VHAL_CHECK(ReadBytes(fixture, client, received, expected.size()));
	Drain(fixture, client, received, 5U);
	VHAL_CHECK_EQ(received, expected);
}


void ServerParameterReadAndNonNumberIs400() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	VHAL_CHECK_EQ(Send(client, "GET /devices/42 HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, std::string_view("HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\ndevice 42").size()));
	VHAL_CHECK_EQ(received, "HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\ndevice 42");

	VHAL_CHECK_EQ(Send(client, "GET /devices/abc HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	const std::string_view badRequest = "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n";
	std::string answer;
	VHAL_CHECK(ReadBytes(fixture, client, answer, badRequest.size()));
	VHAL_CHECK_EQ(answer, badRequest);
}


void ServerHttp11WithoutHostIs400() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /ok HTTP/1.1\r\n\r\n"), ResultStatus::ok);

	std::string received;
	VHAL_CHECK(ReadUntilClosed(fixture, client, received));
	VHAL_CHECK_EQ(received, "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
}


void ServerLongRequestLineIs414() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	// The request is shorter than one client read, so the server reads all of it before it refuses the line.
	std::string request = "GET /" + std::string(80U, 'a') + " HTTP/1.1\r\nHost: test\r\n\r\n";
	VHAL_CHECK(request.size() < ReadChunkBytes);
	VHAL_CHECK_EQ(Send(client, request), ResultStatus::ok);

	std::string received;
	VHAL_CHECK(ReadUntilClosed(fixture, client, received));
	VHAL_CHECK_EQ(received, "HTTP/1.1 414 URI Too Long\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
}


void ServerUpgradeEchoesAndFreesSlot() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	const std::string_view switching = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: echo\r\nConnection: Upgrade\r\n\r\n";
	VHAL_CHECK_EQ(Send(client, "GET /upgrade HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, switching.size()));
	VHAL_CHECK_EQ(received, switching);
	VHAL_CHECK_EQ(takeOverStatus, ResultStatus::ok);
	VHAL_CHECK(upgradedSocket != nullptr);
	if (upgradedSocket == nullptr) {
		return;
	}

	// The new owner polls its connection. The test code plays that owner: it reads the bytes and echoes them back.
	upgradedSocket->SetIoTimeout(ClientPollMs);
	VHAL_CHECK_EQ(Send(client, "ping"), ResultStatus::ok);
	std::size_t echoedCount = 0U;
	for (std::size_t roundIndex = 0U; roundIndex < MaximumRounds && echoedCount < 4U; roundIndex++) {
		Pump(fixture);
		std::array<uint8, 16> buffer{};
		Result<uint32> read = upgradedSocket->ReadByteArray(buffer.data(), 16U);
		if (read.IsOk()) {
			VHAL_CHECK_EQ(upgradedSocket->WriteByteArray(buffer.data(), read.Value()), ResultStatus::ok);
			echoedCount += static_cast<std::size_t>(read.Value());
		}
	}

	std::string echoed;
	VHAL_CHECK(ReadBytes(fixture, client, echoed, 4U));
	VHAL_CHECK_EQ(echoed, "ping");

	// The new owner closes its connection, so the pool slot is free and a new client is accepted.
	VHAL_CHECK_EQ(upgradedSocket->Close(), ResultStatus::ok);
	SocketAdapterHost second;
	VHAL_CHECK(Connect(fixture, second));
	VHAL_CHECK_EQ(Send(second, "GET /ok HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	std::string answer;
	VHAL_CHECK(ReadBytes(fixture, second, answer, OkResponse.size()));
	VHAL_CHECK_EQ(answer, OkResponse);
}


void ServerTakeOverRefusedWithPipelinedBytes() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	const std::string_view switching = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: echo\r\nConnection: Upgrade\r\n\r\n";
	std::string request = "GET /upgrade HTTP/1.1\r\nHost: test\r\n\r\nGET /ok HTTP/1.1\r\nHost: test\r\n\r\n";
	VHAL_CHECK_EQ(Send(client, request), ResultStatus::ok);

	// The 101 is written but not taken over, so the response is incomplete: the server closes and does not answer the pipelined request.
	std::string received;
	VHAL_CHECK(ReadUntilClosed(fixture, client, received));
	VHAL_CHECK_EQ(received, switching);
	VHAL_CHECK_EQ(takeOverStatus, ResultStatus::invalidData);
	VHAL_CHECK(upgradedSocket == nullptr);
}


// A request that announces a body is refused a takeover at its head, because the body bytes would otherwise reach the new owner. The
// server closes after the refused 101. The body is not sent: a client write after that close would be reset and lose the 101.
void ServerTakeOverRefusedWhenBodyIsAnnounced() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	const std::string_view switching = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: echo\r\nConnection: Upgrade\r\n\r\n";
	VHAL_CHECK_EQ(Send(client, "POST /upgrade-post HTTP/1.1\r\nHost: test\r\nContent-Length: 5\r\n\r\n"), ResultStatus::ok);

	std::string received;
	VHAL_CHECK(ReadUntilClosed(fixture, client, received));
	VHAL_CHECK_EQ(received, switching);
	VHAL_CHECK_EQ(takeOverStatus, ResultStatus::invalidData);
	VHAL_CHECK(upgradedSocket == nullptr);
}


// Checks that the server closed the connection after the expected bytes, and that a request sent on the same connection after the close
// gets no answer.
void ExpectClosedWithoutAnswer(ServerFixture& fixture, SocketAdapterHost& client, std::string_view expected) {
	std::string received;
	VHAL_CHECK(ReadUntilClosed(fixture, client, received));
	VHAL_CHECK_EQ(received, expected);

	Send(client, "GET /ok HTTP/1.1\r\nHost: test\r\n\r\n");
	std::string answer;
	Drain(fixture, client, answer, 20U);
	VHAL_CHECK_EQ(answer, "");
}


// A handler that returns after Begin, with no header block ended, leaves the response incomplete: the connection closes.
void ServerIncompleteBeginOnlyCloses() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /begin-only HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	ExpectClosedWithoutAnswer(fixture, client, "HTTP/1.1 200 OK\r\n");
}


// A fixed body of 10 bytes with only 4 written leaves the response incomplete: the connection closes.
void ServerIncompleteFixedBodyCloses() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /short-body HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	ExpectClosedWithoutAnswer(fixture, client, "HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nabcd");
}


// A chunked body that returns before FinishBody leaves the response incomplete: the connection closes.
void ServerIncompleteChunkedBodyCloses() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /unfinished-chunked HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	ExpectClosedWithoutAnswer(fixture, client, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nhi\r\n");
}


// A 200 with the header block ended and no framing has an unknown body length: the connection closes.
void ServerEndHeadersWithoutFramingCloses() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /no-framing HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	ExpectClosedWithoutAnswer(fixture, client, "HTTP/1.1 200 OK\r\n\r\n");
}


// A 204 with the header block ended is complete, so the connection stays keep-alive and answers the next request.
void ServerNoContentKeepsConnection() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	const std::string_view noContent = "HTTP/1.1 204 No Content\r\n\r\n";

	VHAL_CHECK_EQ(Send(client, "GET /no-content HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, noContent.size()));

	VHAL_CHECK_EQ(Send(client, "GET /no-content HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	VHAL_CHECK(ReadBytes(fixture, client, received, noContent.size() * 2U));
	VHAL_CHECK_EQ(received, std::string(noContent) + std::string(noContent));
}


// A HEAD response with a fixed body and no body bytes is complete, so the connection stays keep-alive and answers the next request.
void ServerHeadWithoutBodyKeepsConnection() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	const std::string_view headResponse = "HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\n";

	VHAL_CHECK_EQ(Send(client, "HEAD /fixed-length HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, headResponse.size()));
	VHAL_CHECK_EQ(received, headResponse);

	VHAL_CHECK_EQ(Send(client, "GET /ok HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	std::string answer;
	VHAL_CHECK(ReadBytes(fixture, client, answer, OkResponse.size()));
	VHAL_CHECK_EQ(answer, OkResponse);
}



// Reads the client on its own thread until count bytes have arrived. A read that fails ends the loop, so a server that closes early
// ends it too. The server's writes wait for this thread to read, so the test thread cannot read while it pumps the server.
void ReadOnThread(SocketAdapterHost& client, std::string& received, std::size_t count) {
	for (std::size_t roundIndex = 0U; roundIndex < MaximumReadRounds && received.size() < count; roundIndex++) {
		ResultStatus status = ReadOnce(client, received);
		if (status != ResultStatus::ok && status != ResultStatus::timeout) {
			return;
		}
	}
}


// The client never reads. The handler's writes fill the socket buffers and then wait, and the response deadline ends the wait: the
// server closes the connection, and a second client is served at once.
void ServerSlowReaderGivesUpAtResponseDeadline() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	fixture.server.SetResponseDeadlineMs(ResponseDeadlineTestMs);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /large HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
	for (std::size_t roundIndex = 0U; roundIndex < MaximumRounds && !largeHandlerReturned; roundIndex++) {
		Pump(fixture);
	}

	std::chrono::steady_clock::time_point finished = std::chrono::steady_clock::now();
	uint64 elapsedMs = static_cast<uint64>(std::chrono::duration_cast<std::chrono::milliseconds>(finished - started).count());
	VHAL_CHECK(largeHandlerReturned);
	// The first write blocks until the deadline, so it is the one that fails.
	VHAL_CHECK_EQ(largeWriteStatus, ResultStatus::timeout);
	VHAL_CHECK(elapsedMs >= ResponseDeadlineTestMs);
	VHAL_CHECK(elapsedMs < ResponseDeadlineTestMs + SlackTestMs);
	VHAL_CHECK(elapsedMs < GiveUpBoundMs);

	// The server closed the connection when the write failed. The client gets the bytes that fit in the socket buffers, then the close.
	// Those buffers can hold far more than MaximumRounds reads (CI hosts tune them up on loopback), so the drain is bounded by the body.
	std::string received;
	VHAL_CHECK(ReadUntilClosed(fixture, client, received, LargeBodyBytes / ReadChunkBytes + MaximumRounds));
	VHAL_CHECK(received.size() < LargeBodyBytes);

	SocketAdapterHost second;
	VHAL_CHECK(Connect(fixture, second));
	VHAL_CHECK_EQ(Send(second, "GET /ok HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	std::string answer;
	VHAL_CHECK(ReadBytes(fixture, second, answer, OkResponse.size()));
	VHAL_CHECK_EQ(answer, OkResponse);
}


// A client that reads everything gets the whole response: the deadline does not cut a healthy transfer.
void ServerFastReaderGetsWholeLargeBody() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	fixture.server.SetResponseDeadlineMs(ResponseDeadlineTestMs);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /large HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	const std::string expected = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(LargeBodyBytes) + "\r\n\r\n" +
		std::string(LargeBodyBytes, '\0');
	std::string received;
	std::thread reader(ReadOnThread, std::ref(client), std::ref(received), expected.size());
	for (std::size_t roundIndex = 0U; roundIndex < MaximumRounds && !largeHandlerReturned; roundIndex++) {
		Pump(fixture);
	}

	reader.join();
	VHAL_CHECK(largeHandlerReturned);
	VHAL_CHECK_EQ(largeWriteStatus, ResultStatus::ok);
	VHAL_CHECK(received == expected);
}


void ServerIdleTimeoutClosesSilently() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	fixture.server.SetTimeouts(100U, 5000U);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	std::string received;
	VHAL_CHECK(ReadUntilClosed(fixture, client, received));
	VHAL_CHECK_EQ(received, "");
}


void ServerRequestTimeoutSends408() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	fixture.server.SetTimeouts(5000U, 100U);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	// A partial request: its head never ends.
	VHAL_CHECK_EQ(Send(client, "GET /ok HTTP/1.1\r\nHost: test"), ResultStatus::ok);
	std::string received;
	VHAL_CHECK(ReadUntilClosed(fixture, client, received));
	VHAL_CHECK_EQ(received, "HTTP/1.1 408 Request Timeout\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
}


void ServerFullPoolWaitsForAFreeSlot() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	std::array<SocketAdapterHost, SlotCount> clients;
	for (SocketAdapterHost& client : clients) {
		VHAL_CHECK(Connect(fixture, client));
		VHAL_CHECK_EQ(Send(client, "GET /ok HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
		std::string received;
		VHAL_CHECK(ReadBytes(fixture, client, received, OkResponse.size()));
	}

	// Every slot is held by a keep-alive connection, so the fifth client is queued and not answered.
	SocketAdapterHost extra;
	VHAL_CHECK(Connect(fixture, extra));
	VHAL_CHECK_EQ(Send(extra, "GET /ok HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	std::string waiting;
	Drain(fixture, extra, waiting, 50U);
	VHAL_CHECK_EQ(waiting, "");

	// One client closes; the server frees its slot and accepts the queued client.
	VHAL_CHECK_EQ(clients[0].Close(), ResultStatus::ok);
	std::string answer;
	VHAL_CHECK(ReadBytes(fixture, extra, answer, OkResponse.size()));
	VHAL_CHECK_EQ(answer, OkResponse);
}


void ServerChunkedResponseWireBytes() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /chunked HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	const std::string_view chunked = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n5\r\nworld\r\n0\r\n\r\n";
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, chunked.size()));
	VHAL_CHECK_EQ(received, chunked);
}


void ServerNoResponseIs500() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /silent HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	const std::string_view internalError = "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 0\r\n\r\n";
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, internalError.size()));
	VHAL_CHECK_EQ(received, internalError);
}


// An HTTP/1.0 request to a streaming handler gets the raw body with no chunk framing, and the server closes after the body.
void ServerHttp10StreamEndsWithClose() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /chunked HTTP/1.0\r\nHost: test\r\nConnection: keep-alive\r\n\r\n"), ResultStatus::ok);

	std::string received;
	VHAL_CHECK(ReadUntilClosed(fixture, client, received));
	VHAL_CHECK_EQ(received, "HTTP/1.0 200 OK\r\nConnection: close\r\n\r\nhelloworld");
}


// An HTTP/1.1 request to the same streaming handler gets chunked framing, and the connection stays usable for the next request.
void ServerHttp11StreamStaysChunkedAndKeepsAlive() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	const std::string_view chunked = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n5\r\nworld\r\n0\r\n\r\n";
	VHAL_CHECK_EQ(Send(client, "GET /chunked HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, chunked.size()));
	VHAL_CHECK_EQ(received, chunked);

	VHAL_CHECK_EQ(Send(client, "GET /ok HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	std::string answer;
	VHAL_CHECK(ReadBytes(fixture, client, answer, OkResponse.size()));
	VHAL_CHECK_EQ(answer, OkResponse);
}

}


int main() {
	const struct TestCase {
		const char *name;
		void (*run)();
	} cases[] = {
		{ "http-server-get-bodyless-ok", ServerGetBodylessOkReturnsExactBytes },
		{ "http-server-keep-alive-two-requests", ServerKeepAliveAnswersTwoRequests },
		{ "http-server-connection-close-ends", ServerConnectionCloseEndsAfterResponse },
		{ "http-server-split-request", ServerSplitRequestByteAtATime },
		{ "http-server-post-body-pieces", ServerPostBodyStreamedInPieces },
		{ "http-server-unknown-path-404", ServerUnknownPathIs404ThenClose },
		{ "http-server-method-not-allowed-405", ServerKnownPathOtherMethodIs405WithAllow },
		{ "http-server-head-runs-get", ServerHeadRunsGetWithoutBody },
		{ "http-server-parameter-and-400", ServerParameterReadAndNonNumberIs400 },
		{ "http-server-http11-without-host-400", ServerHttp11WithoutHostIs400 },
		{ "http-server-long-request-line-414", ServerLongRequestLineIs414 },
		{ "http-server-upgrade-echo-and-slot", ServerUpgradeEchoesAndFreesSlot },
		{ "http-server-take-over-refused-pipelined", ServerTakeOverRefusedWithPipelinedBytes },
		{ "http-server-take-over-refused-body-announced", ServerTakeOverRefusedWhenBodyIsAnnounced },
		{ "http-server-idle-timeout", ServerIdleTimeoutClosesSilently },
		{ "http-server-request-timeout-408", ServerRequestTimeoutSends408 },
		{ "http-server-full-pool", ServerFullPoolWaitsForAFreeSlot },
		{ "http-server-chunked-response", ServerChunkedResponseWireBytes },
		{ "http-server-no-response-500", ServerNoResponseIs500 },
		{ "http-server-http10-stream-ends-with-close", ServerHttp10StreamEndsWithClose },
		{ "http-server-http11-stream-chunked-keep-alive", ServerHttp11StreamStaysChunkedAndKeepsAlive },
		{ "http-server-incomplete-begin-only-closes", ServerIncompleteBeginOnlyCloses },
		{ "http-server-incomplete-fixed-body-closes", ServerIncompleteFixedBodyCloses },
		{ "http-server-incomplete-chunked-body-closes", ServerIncompleteChunkedBodyCloses },
		{ "http-server-end-headers-without-framing-closes", ServerEndHeadersWithoutFramingCloses },
		{ "http-server-no-content-keeps-connection", ServerNoContentKeepsConnection },
		{ "http-server-head-without-body-keeps-connection", ServerHeadWithoutBodyKeepsConnection },
		{ "http-server-slow-reader-gives-up-at-deadline", ServerSlowReaderGivesUpAtResponseDeadline },
		{ "http-server-fast-reader-gets-whole-body", ServerFastReaderGetsWholeLargeBody },
	};

	for (const TestCase &testCase : cases) {
		int before = VhalCheck::failCount;
		testCase.run();
		if (VhalCheck::failCount != before) {
			std::fprintf(stderr, "case failed: %s\n", testCase.name);
		}
	}

	return VhalCheck::Finish("TestHttpServer");
}
