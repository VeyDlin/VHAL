// Tests of HttpServer over the host port. The server and a raw client run in one thread: the client reads after each Process() round,
// and the clock of the test is advanced one millisecond per round, so the timeouts are deterministic. Every wait is bounded by
// MaximumRounds; a test that cannot finish fails instead of hanging. The cases that need bytes in one read use a scripted listener.
#include "FakeSocket.h"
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

// The state of the handlers that answer later: the sum of the body of /later-sum, the runs of the step, the run that answers, and the
// calls of the abandoned callback.
uint64 laterSum = 0U;
std::size_t laterRuns = 0U;
std::size_t laterAnswerOnRun = 1U;
std::size_t laterAbandonedCount = 0U;

// The scripted socket of the order tests, and the number of bytes it had written when their abandoned callback ran.
FakeSocket *orderSocket = nullptr;
std::size_t writtenAtAbandon = 0U;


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
	laterSum = 0U;
	laterRuns = 0U;
	laterAnswerOnRun = 1U;
	laterAbandonedCount = 0U;
	orderSocket = nullptr;
	writtenAtAbandon = 0U;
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


void LaterSumReceiver(std::span<const uint8> piece) {
	for (uint8 byte : piece) {
		laterSum += byte;
	}
}


void LaterAbandoned() {
	laterAbandonedCount++;
}


// Records how many bytes the server had written to the order socket when the abandoned callback ran.
void LaterRecordingAbandoned() {
	laterAbandonedCount++;
	writtenAtAbandon = orderSocket->written.size();
}


// Answers with the sum of the body bytes, on the first run of the step.
void LaterSumStep(HttpExchange& exchange) {
	laterRuns++;
	std::string text = std::to_string(laterSum);
	exchange.Respond(200U, text);
}


void LaterSumHandler(HttpExchange& exchange) {
	laterSum = 0U;
	exchange.ReceiveBody(&LaterSumReceiver);
	exchange.RespondLater(&LaterSumStep, &LaterAbandoned);
}


// Answers "ok" on the run whose number is laterAnswerOnRun, and returns on the runs before it.
void LaterCountStep(HttpExchange& exchange) {
	laterRuns++;
	if (laterRuns < laterAnswerOnRun) {
		return;
	}

	exchange.Respond(200U, "ok");
}


void LaterCountHandler(HttpExchange& exchange) {
	exchange.RespondLater(&LaterCountStep, &LaterAbandoned);
}


void LaterLimitHandler(HttpExchange& exchange) {
	exchange.RespondLater(&LaterCountStep, &LaterAbandoned, 50U);
}


void LaterSlowHandler(HttpExchange& exchange) {
	exchange.ReceiveBody(&UploadReceiver);
	exchange.RespondLater(&LaterCountStep, &LaterAbandoned, 8000U);
}


void LaterUploadHandler(HttpExchange& exchange) {
	exchange.ReceiveBody(&UploadReceiver);
	exchange.RespondLater(&LaterCountStep, &LaterAbandoned);
}


void LaterOrderHandler(HttpExchange& exchange) {
	exchange.ReceiveBody(&UploadReceiver);
	exchange.RespondLater(&LaterCountStep, &LaterRecordingAbandoned);
}


// Starts a fixed body of 10 bytes, writes 4 of them and returns.
void LaterIncompleteStep(HttpExchange& exchange) {
	laterRuns++;
	exchange.Begin(200U);
	exchange.StartBody(10U);
	exchange.WriteBody(Bytes("abcd"));
}


void LaterIncompleteHandler(HttpExchange& exchange) {
	exchange.RespondLater(&LaterIncompleteStep);
}


// Reads the id of the path as a number in the step, and answers with it. A value that is not a number leaves the step without an answer.
void LaterDeviceStep(HttpExchange& exchange) {
	laterRuns++;
	uint32 identifier = 0U;
	if (!exchange.ReadParameter<uint32>("id", identifier)) {
		return;
	}

	std::string text = "device " + std::to_string(identifier);
	exchange.Respond(200U, text);
}


void LaterDeviceHandler(HttpExchange& exchange) {
	exchange.RespondLater(&LaterDeviceStep, &LaterAbandoned);
}


// Reads the id of the path in the handler, so a value that is not a number sets the bad-request flag before RespondLater.
void LaterFlaggedHandler(HttpExchange& exchange) {
	uint32 identifier = 0U;
	exchange.ReadParameter<uint32>("id", identifier);
	exchange.RespondLater(&LaterCountStep, &LaterAbandoned);
}


using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder()
		.Get("/ok", &OkHandler)
		.Get("/large", &LargeBodyHandler)
		.Post("/later-sum", &LaterSumHandler)
		.Get("/later-count", &LaterCountHandler)
		.Get("/later-limit", &LaterLimitHandler)
		.Post("/later-slow", &LaterSlowHandler)
		.Post("/later-upload", &LaterUploadHandler)
		.Post("/later-order", &LaterOrderHandler)
		.Get("/later-incomplete", &LaterIncompleteHandler)
		.Get("/later-device/{id}", &LaterDeviceHandler)
		.Get("/later-flagged/{id}", &LaterFlaggedHandler)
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


// A server over the scripted listener, for the tests that need bytes in one read.
class FakeServerFixture {
public:
	FakeListener listener;
	Server server;


	FakeServerFixture()
		: server(listener) {
	}


	FakeServerFixture(const FakeServerFixture&) = delete;
	FakeServerFixture& operator=(const FakeServerFixture&) = delete;
};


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
// gets no answer. An incomplete answer's gathered bytes are dropped with the connection, so expected is empty for those.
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

	ExpectClosedWithoutAnswer(fixture, client, "");
}


// A fixed body of 10 bytes with only 4 written leaves the response incomplete: the connection closes.
void ServerIncompleteFixedBodyCloses() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /short-body HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	ExpectClosedWithoutAnswer(fixture, client, "");
}


// A chunked body that returns before FinishBody leaves the response incomplete: the connection closes.
void ServerIncompleteChunkedBodyCloses() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /unfinished-chunked HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	ExpectClosedWithoutAnswer(fixture, client, "");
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


// Drives the server until the upload receiver holds count bytes. False when the rounds run out first.
bool PumpUntilBody(ServerFixture& fixture, std::size_t count) {
	for (std::size_t roundIndex = 0U; roundIndex < MaximumRounds && receivedBody.size() < count; roundIndex++) {
		Pump(fixture);
	}

	return receivedBody.size() >= count;
}


// The body of 300 bytes is answered after its last byte with the sum of the bytes, 300 times 97.
void TestLaterAnswerAfterTheBody() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	const std::string body(300U, 'a');
	VHAL_CHECK_EQ(Send(client, "POST /later-sum HTTP/1.1\r\nHost: test\r\nContent-Length: 300\r\n\r\n" + body), ResultStatus::ok);

	const std::string_view sumResponse = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\n29100";
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, sumResponse.size()));
	VHAL_CHECK_EQ(received, sumResponse);
	VHAL_CHECK_EQ(laterRuns, 1U);
	VHAL_CHECK_EQ(laterAbandonedCount, 0U);

	// The connection is kept after the answer: a second request on it is answered.
	VHAL_CHECK_EQ(Send(client, "GET /ok HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	std::string answer;
	VHAL_CHECK(ReadBytes(fixture, client, answer, OkResponse.size()));
	VHAL_CHECK_EQ(answer, OkResponse);
}


// The step answers on its fifth run. The client gets nothing before that, and no run happens after the answer.
void TestLaterStepRunsUntilItAnswers() {
	ResetState();
	laterAnswerOnRun = 5U;
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /later-count HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	std::string received;
	for (std::size_t roundIndex = 0U; roundIndex < 4U; roundIndex++) {
		Pump(fixture);
		ReadOnce(client, received);
	}

	const std::string_view answer = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
	VHAL_CHECK(received.empty());
	VHAL_CHECK(ReadBytes(fixture, client, received, answer.size()));
	VHAL_CHECK_EQ(laterRuns, 5U);
	Drain(fixture, client, received, 10U);
	VHAL_CHECK_EQ(received, answer);
	VHAL_CHECK_EQ(laterRuns, 5U);
}


// A GET has no body: the step runs in the same round as the head and answers at once.
void TestLaterWithoutABody() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /later-count HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	const std::string_view answer = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, answer.size()));
	VHAL_CHECK_EQ(received, answer);
	VHAL_CHECK_EQ(laterRuns, 1U);
}


// The step never answers and the wait limit is 50 ms. The abandoned callback runs once, the server answers 500 and keeps the
// connection, and the step does not run again.
void TestLaterWaitLimit() {
	ResetState();
	laterAnswerOnRun = 1000000U;
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /later-limit HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	const std::string_view internalError = "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 0\r\n\r\n";
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, internalError.size()));
	VHAL_CHECK_EQ(received, internalError);
	VHAL_CHECK_EQ(laterAbandonedCount, 1U);
	VHAL_CHECK(laterRuns > 1U);

	std::size_t runsAtAnswer = laterRuns;
	Drain(fixture, client, received, 20U);
	VHAL_CHECK_EQ(laterRuns, runsAtAnswer);
	VHAL_CHECK_EQ(laterAbandonedCount, 1U);
	VHAL_CHECK_EQ(received, internalError);

	// The 500 keeps the connection: a second request on it is answered, and the step does not run for it.
	VHAL_CHECK_EQ(Send(client, "GET /ok HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	VHAL_CHECK(ReadBytes(fixture, client, received, internalError.size() + OkResponse.size()));
	VHAL_CHECK_EQ(received, std::string(internalError) + std::string(OkResponse));
	VHAL_CHECK_EQ(laterRuns, runsAtAnswer);
}


// Five one-byte pieces, each 3000 ms after the one before. The request timeout is 5000 ms, so only the progress of the body keeps the
// request alive: the whole upload takes 15000 ms.
void TestLaterSlowUpload() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "POST /later-upload HTTP/1.1\r\nHost: test\r\nContent-Length: 5\r\n\r\n"), ResultStatus::ok);

	const std::string_view pieces = "abcde";
	for (std::size_t pieceIndex = 0U; pieceIndex < pieces.size(); pieceIndex++) {
		VhalSim::AdvanceMs(3000U);
		VHAL_CHECK_EQ(Send(client, pieces.substr(pieceIndex, 1U)), ResultStatus::ok);
		VHAL_CHECK(PumpUntilBody(fixture, pieceIndex + 1U));
	}

	const std::string_view answer = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, answer.size()));
	VHAL_CHECK_EQ(received, answer);
	VHAL_CHECK_EQ(receivedBody, "abcde");
	VHAL_CHECK_EQ(laterAbandonedCount, 0U);
}


// No piece arrives for more than the request timeout: 408, the abandoned callback once, and the step never runs.
void TestLaterStalledUpload() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "POST /later-upload HTTP/1.1\r\nHost: test\r\nContent-Length: 5\r\n\r\n"), ResultStatus::ok);

	for (std::size_t roundIndex = 0U; roundIndex < 5500U; roundIndex++) {
		Pump(fixture);
	}

	std::string received;
	VHAL_CHECK(ReadUntilClosed(fixture, client, received, 10U));
	VHAL_CHECK_EQ(received, "HTTP/1.1 408 Request Timeout\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
	VHAL_CHECK_EQ(laterAbandonedCount, 1U);
	VHAL_CHECK_EQ(laterRuns, 0U);
}


// The client closes after half of the body. The server frees the slot, runs the abandoned callback once, and never runs the step.
void TestLaterClientLeavesInTheBody() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "POST /later-upload HTTP/1.1\r\nHost: test\r\nContent-Length: 10\r\n\r\nabcde"), ResultStatus::ok);
	VHAL_CHECK(PumpUntilBody(fixture, 5U));

	VHAL_CHECK_EQ(client.Close(), ResultStatus::ok);
	for (std::size_t roundIndex = 0U; roundIndex < 5U; roundIndex++) {
		Pump(fixture);
	}

	VHAL_CHECK_EQ(laterAbandonedCount, 1U);
	VHAL_CHECK_EQ(laterRuns, 0U);
	VHAL_CHECK_EQ(receivedBody, "abcde");

	SocketAdapterHost second;
	VHAL_CHECK(Connect(fixture, second));
	VHAL_CHECK_EQ(Send(second, "GET /ok HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	std::string answer;
	VHAL_CHECK(ReadBytes(fixture, second, answer, OkResponse.size()));
	VHAL_CHECK_EQ(answer, OkResponse);
	VHAL_CHECK_EQ(laterAbandonedCount, 1U);
}


// With Expect: 100-continue the interim response comes before the body is sent. The step runs after the body, and the answer follows.
void TestLaterExpectContinue() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(
		Send(client, "POST /later-sum HTTP/1.1\r\nHost: test\r\nExpect: 100-continue\r\nContent-Length: 4\r\n\r\n"),
		ResultStatus::ok);

	const std::string_view interim = "HTTP/1.1 100 Continue\r\n\r\n";
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, interim.size()));
	VHAL_CHECK_EQ(received, interim);
	VHAL_CHECK_EQ(laterRuns, 0U);

	VHAL_CHECK_EQ(Send(client, "abcd"), ResultStatus::ok);
	const std::string_view answer = "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\n394";
	VHAL_CHECK(ReadBytes(fixture, client, received, interim.size() + answer.size()));
	VHAL_CHECK_EQ(received, std::string(interim) + std::string(answer));
}


// Without a deferred answer, Expect: 100-continue gets no interim response: the handler's answer is the first bytes.
void TestExpectContinueWithoutLater() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(
		Send(client, "POST /upload HTTP/1.1\r\nHost: test\r\nExpect: 100-continue\r\nContent-Length: 11\r\n\r\nhello world"),
		ResultStatus::ok);

	const std::string_view answer = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, answer.size()));
	Drain(fixture, client, received, 20U);
	VHAL_CHECK_EQ(received, answer);
	VHAL_CHECK_EQ(receivedBody, "hello world");
}


// The body and the next request arrive in one read. The step answers on its third run, so the pipelined request is not parsed: the
// answer says Connection: close, one response is written, and the connection closes.
void TestLaterPipelinedNextRequest() {
	ResetState();
	laterAnswerOnRun = 3U;
	FakeServerFixture fixture;
	fixture.listener.socket.slices.push_back(
		"POST /later-upload HTTP/1.1\r\nHost: test\r\nContent-Length: 4\r\n\r\nabcdGET /ok HTTP/1.1\r\nHost: test\r\n\r\n");
	fixture.listener.pending = true;

	for (std::size_t roundIndex = 0U; roundIndex < 3U; roundIndex++) {
		VhalSim::AdvanceMs(1U);
		fixture.server.Process();
	}

	const std::string_view answer = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
	VHAL_CHECK_EQ(fixture.listener.socket.written, answer);
	VHAL_CHECK_EQ(laterRuns, 3U);
	VHAL_CHECK_EQ(receivedBody, "abcd");
	VHAL_CHECK(!fixture.listener.socket.IsOpen());
	VHAL_CHECK_EQ(laterAbandonedCount, 0U);

	for (std::size_t roundIndex = 0U; roundIndex < 5U; roundIndex++) {
		VhalSim::AdvanceMs(1U);
		fixture.server.Process();
	}

	VHAL_CHECK_EQ(fixture.listener.socket.written, answer);
	VHAL_CHECK_EQ(laterRuns, 3U);
}


// The step starts a fixed body of 10 bytes, writes 4 and returns: the connection closes, and the abandoned callback does not run.
void TestLaterIncompleteResponse() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /later-incomplete HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	ExpectClosedWithoutAnswer(fixture, client, "");
	VHAL_CHECK_EQ(laterRuns, 1U);
	VHAL_CHECK_EQ(laterAbandonedCount, 0U);
}


// A handler without RespondLater answers before its body arrives. When the request timeout passes while the body is still missing, the
// response has started, so no 408 is written: the connection closes after the handler's own 200. A 408 for a body needs RespondLater.
void TestAbsoluteTimeoutAfterAnswerCloses() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "POST /upload HTTP/1.1\r\nHost: test\r\nContent-Length: 11\r\n\r\nhello"), ResultStatus::ok);

	const std::string_view answer = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, answer.size()));
	VHAL_CHECK_EQ(received, answer);

	for (std::size_t roundIndex = 0U; roundIndex < 5500U; roundIndex++) {
		Pump(fixture);
	}

	VHAL_CHECK(ReadUntilClosed(fixture, client, received, 10U));
	VHAL_CHECK_EQ(received, answer);
	VHAL_CHECK_EQ(receivedBody, "hello");
}


// The wait limit is 8000 ms and the step answers on its 6000th run, after the request timeout of 5000 ms has passed. While the step has
// not answered, no read is made and no timeout closes the connection: the answer arrives whole, and nothing else follows it. The upload
// limit of 2000 ms does not apply to the wait either: the body was complete at once.
void TestLaterWaitKeepsTimeoutsOff() {
	ResetState();
	laterAnswerOnRun = 6000U;
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	fixture.server.SetUploadTimeoutMs(2000U);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "POST /later-slow HTTP/1.1\r\nHost: test\r\nContent-Length: 5\r\n\r\nabcde"), ResultStatus::ok);

	for (std::size_t roundIndex = 0U; roundIndex < 6100U; roundIndex++) {
		Pump(fixture);
	}

	const std::string_view answer = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, answer.size()));
	Drain(fixture, client, received, 20U);
	VHAL_CHECK_EQ(received, answer);
	VHAL_CHECK_EQ(laterRuns, 6000U);
	VHAL_CHECK_EQ(laterAbandonedCount, 0U);
}


// The client's socket is found closed while the step has not answered. FindFreeSlot frees the slot before the next connection is
// accepted, so the abandoned callback runs once there, and the next request on the reused slot is answered.
void TestLaterClosedSlotAbandons() {
	ResetState();
	laterAnswerOnRun = 1000000U;
	FakeServerFixture fixture;
	fixture.listener.socket.slices.push_back("GET /later-count HTTP/1.1\r\nHost: test\r\n\r\n");
	fixture.listener.pending = true;
	VhalSim::AdvanceMs(1U);
	fixture.server.Process();
	VHAL_CHECK_EQ(laterRuns, 1U);
	VHAL_CHECK_EQ(laterAbandonedCount, 0U);

	fixture.listener.socket.Close();
	fixture.listener.socket.slices.push_back("GET /ok HTTP/1.1\r\nHost: test\r\n\r\n");
	fixture.listener.pending = true;
	VhalSim::AdvanceMs(1U);
	fixture.server.Process();
	VHAL_CHECK_EQ(laterAbandonedCount, 1U);
	VHAL_CHECK_EQ(laterRuns, 1U);
	VHAL_CHECK_EQ(fixture.listener.socket.written, OkResponse);
}


// The interim 100 Continue cannot be written. The connection closes at once, the abandoned callback runs once, and the step never runs.
void TestLaterContinueWriteFails() {
	ResetState();
	FakeServerFixture fixture;
	fixture.listener.socket.slices.push_back(
		"POST /later-upload HTTP/1.1\r\nHost: test\r\nExpect: 100-continue\r\nContent-Length: 4\r\n\r\n");
	fixture.listener.socket.writeStatus = ResultStatus::writeError;
	fixture.listener.pending = true;
	VhalSim::AdvanceMs(1U);
	fixture.server.Process();

	VHAL_CHECK(!fixture.listener.socket.IsOpen());
	VHAL_CHECK(fixture.listener.socket.written.empty());
	VHAL_CHECK_EQ(laterAbandonedCount, 1U);
	VHAL_CHECK_EQ(laterRuns, 0U);
}


// The body arrives in five pieces, 2000 ms apart, so the request is in progress for 8000 ms after the connection was accepted. The last
// piece completes the body while the step has not answered. The idle timeout does not apply to a request in progress, so the step
// answers as usual.
void TestLaterBodyEndsAfterIdleTime() {
	ResetState();
	laterAnswerOnRun = 100U;
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "POST /later-slow HTTP/1.1\r\nHost: test\r\nContent-Length: 5\r\n\r\na"), ResultStatus::ok);
	VHAL_CHECK(PumpUntilBody(fixture, 1U));

	const std::string_view pieces = "bcde";
	for (std::size_t pieceIndex = 0U; pieceIndex < pieces.size(); pieceIndex++) {
		for (std::size_t roundIndex = 0U; roundIndex < 2000U; roundIndex++) {
			Pump(fixture);
		}

		VHAL_CHECK_EQ(Send(client, pieces.substr(pieceIndex, 1U)), ResultStatus::ok);
		VHAL_CHECK(PumpUntilBody(fixture, pieceIndex + 2U));
	}

	const std::string_view answer = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, answer.size()));
	VHAL_CHECK_EQ(received, answer);
	VHAL_CHECK_EQ(receivedBody, "abcde");
	VHAL_CHECK_EQ(laterAbandonedCount, 0U);
}


// The step answers in its first run, and a malformed request follows in the same read. The answer is complete, the malformed request is
// refused with 400 and the connection closes, and the abandoned callback does not run: the request had an answer.
void TestLaterMalformedNextRequestAfterAnswer() {
	ResetState();
	FakeServerFixture fixture;
	fixture.listener.socket.slices.push_back("GET /later-count HTTP/1.1\r\nHost: test\r\n\r\nBROKEN\r\n\r\n");
	fixture.listener.pending = true;
	for (std::size_t roundIndex = 0U; roundIndex < 3U; roundIndex++) {
		VhalSim::AdvanceMs(1U);
		fixture.server.Process();
	}

	const std::string expected =
		std::string("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok") + "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
	VHAL_CHECK_EQ(fixture.listener.socket.written, expected);
	VHAL_CHECK_EQ(laterRuns, 1U);
	VHAL_CHECK_EQ(laterAbandonedCount, 0U);
	VHAL_CHECK(!fixture.listener.socket.IsOpen());
}


// Sends the head, then one byte of pieces every intervalMs. The clock is measured from the round that reads the head. The loop ends when
// the abandoned callback has run, or when maxMs has passed. Returns the time from the head to the end of the loop, in milliseconds.
uint32 TrickleUpload(
	ServerFixture& fixture,
	SocketAdapterHost& client,
	std::string_view head,
	std::string_view pieces,
	uint32 intervalMs,
	uint32 maxMs)
{
	VHAL_CHECK_EQ(Send(client, head), ResultStatus::ok);
	Pump(fixture);
	const uint32 startTick = System::GetTick32();
	const uint32 pieceCount = static_cast<uint32>(pieces.size());
	uint32 sent = 0U;
	uint32 elapsedMs = 0U;
	while (laterAbandonedCount == 0U && elapsedMs < maxMs) {
		Pump(fixture);
		elapsedMs = System::GetTick32() - startTick;
		// A piece is not sent once the server has closed the request: the write would meet a reset.
		if (laterAbandonedCount == 0U && sent < pieceCount && elapsedMs == (sent + 1U) * intervalMs) {
			VHAL_CHECK_EQ(Send(client, pieces.substr(sent, 1U)), ResultStatus::ok);
			sent++;
		}
	}

	return elapsedMs;
}


// One byte every 4000 ms of a body of 5 bytes. The limit is 20000 ms from the first byte: the request is answered 408 at that tick and not
// before, the abandoned callback runs once, the step never runs, and the connection closes.
void TestLaterTrickledUpload() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	fixture.server.SetUploadTimeoutMs(20000U);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	const uint32 elapsedMs = TrickleUpload(
		fixture,
		client,
		"POST /later-upload HTTP/1.1\r\nHost: test\r\nContent-Length: 5\r\n\r\n",
		"abcd",
		4000U,
		30000U
	);
	VHAL_CHECK_EQ(elapsedMs, 20000U);
	VHAL_CHECK_EQ(laterAbandonedCount, 1U);
	VHAL_CHECK_EQ(laterRuns, 0U);
	VHAL_CHECK_EQ(receivedBody, "abcd");

	std::string received;
	VHAL_CHECK(ReadUntilClosed(fixture, client, received, 10U));
	VHAL_CHECK_EQ(received, "HTTP/1.1 408 Request Timeout\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");

	// The slot is free: a new client is served.
	SocketAdapterHost second;
	VHAL_CHECK(Connect(fixture, second));
	VHAL_CHECK_EQ(Send(second, "GET /ok HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	std::string answer;
	VHAL_CHECK(ReadBytes(fixture, second, answer, OkResponse.size()));
	VHAL_CHECK_EQ(answer, OkResponse);
	VHAL_CHECK_EQ(laterAbandonedCount, 1U);
}


// With the default limit of 120000 ms, a body that moves for 100 s is answered 200 on the same connection, and a body that moves past
// 120 s ends with 408.
void TestLaterUploadLimitDefault() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	// 25 bytes, one every 4000 ms: the last byte comes at 100000 ms after the head.
	const std::string_view slowPieces = "abcdefghijklmnopqrstuvwxy";
	TrickleUpload(
		fixture,
		client,
		"POST /later-upload HTTP/1.1\r\nHost: test\r\nContent-Length: 25\r\n\r\n",
		slowPieces,
		4000U,
		101000U
	);
	VHAL_CHECK_EQ(laterAbandonedCount, 0U);
	VHAL_CHECK_EQ(receivedBody, slowPieces);

	const std::string_view answer = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, answer.size()));
	VHAL_CHECK_EQ(received, answer);
	VHAL_CHECK_EQ(laterRuns, 1U);

	// 40 bytes, one every 4000 ms on the same connection: the limit passes at 120000 ms after the head, before the 30th piece.
	const std::string_view longPieces = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmn";
	const uint32 elapsedMs = TrickleUpload(
		fixture,
		client,
		"POST /later-upload HTTP/1.1\r\nHost: test\r\nContent-Length: 40\r\n\r\n",
		longPieces,
		4000U,
		125000U
	);
	VHAL_CHECK_EQ(elapsedMs, 120000U);
	VHAL_CHECK_EQ(laterAbandonedCount, 1U);
	VHAL_CHECK_EQ(laterRuns, 1U);

	std::string timedOut;
	VHAL_CHECK(ReadUntilClosed(fixture, client, timedOut, 10U));
	VHAL_CHECK_EQ(timedOut, "HTTP/1.1 408 Request Timeout\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
}


// The same as TestLaterTrickledUpload, with the clock 2000 ms below the wrap of the 32-bit tick: the limit passes after the wrap.
void TestLaterUploadLimitAcrossTheTickWrap() {
	ResetState();
	VhalSim::SetMs(0xFFFFFFFFULL - 2000ULL);
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	fixture.server.SetUploadTimeoutMs(20000U);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	const uint32 elapsedMs = TrickleUpload(
		fixture,
		client,
		"POST /later-upload HTTP/1.1\r\nHost: test\r\nContent-Length: 5\r\n\r\n",
		"abcd",
		4000U,
		30000U
	);
	VHAL_CHECK_EQ(elapsedMs, 20000U);
	VHAL_CHECK(VhalSim::clockMs > 0xFFFFFFFFULL);
	VHAL_CHECK_EQ(laterAbandonedCount, 1U);
	VHAL_CHECK_EQ(laterRuns, 0U);
	VHAL_CHECK_EQ(receivedBody, "abcd");

	std::string received;
	VHAL_CHECK(ReadUntilClosed(fixture, client, received, 10U));
	VHAL_CHECK_EQ(received, "HTTP/1.1 408 Request Timeout\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
}


// A piece that is read in the Process() in which the limit passes does not save the request: the 408 comes first, and the piece is not
// delivered to the receiver. The piece is still unread when the server closes, so the client may see a reset instead of the 408. The test
// checks the server side only.
void TestLaterUploadLimitPieceDoesNotSave() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	// The request timeout of 5000 ms would end the request before the piece at 19999 ms, so it is longer here.
	fixture.server.SetTimeouts(5000U, 30000U);
	fixture.server.SetUploadTimeoutMs(20000U);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));

	const uint32 elapsedMs = TrickleUpload(
		fixture,
		client,
		"POST /later-upload HTTP/1.1\r\nHost: test\r\nContent-Length: 5\r\n\r\n",
		"a",
		19999U,
		30000U
	);
	VHAL_CHECK_EQ(elapsedMs, 20000U);
	VHAL_CHECK_EQ(laterAbandonedCount, 1U);
	VHAL_CHECK(receivedBody.empty());
	VHAL_CHECK_EQ(laterRuns, 0U);
}


// The step reads an id that is not a number: the server answers 400 at the first run of the step, the abandoned callback runs once before
// it, the step does not run again, and a second request on the connection is answered.
void TestLaterBadRequestInTheStep() {
	ResetState();
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /later-device/x HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	const std::string_view badRequest = "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n";
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, badRequest.size()));
	VHAL_CHECK_EQ(received, badRequest);
	VHAL_CHECK_EQ(laterRuns, 1U);
	VHAL_CHECK_EQ(laterAbandonedCount, 1U);

	Drain(fixture, client, received, 20U);
	VHAL_CHECK_EQ(laterRuns, 1U);
	VHAL_CHECK_EQ(laterAbandonedCount, 1U);
	VHAL_CHECK_EQ(received, badRequest);

	VHAL_CHECK_EQ(Send(client, "GET /ok HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);
	VHAL_CHECK(ReadBytes(fixture, client, received, badRequest.size() + OkResponse.size()));
	VHAL_CHECK_EQ(received, std::string(badRequest) + std::string(OkResponse));
	VHAL_CHECK_EQ(laterRuns, 1U);
}


// The handler sets the bad-request flag and then calls RespondLater, and the step answers in its first run: the answer wins, and the
// abandoned callback does not run.
void TestLaterStepAnswersDespiteTheFlag() {
	ResetState();
	laterAnswerOnRun = 1U;
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /later-flagged/x HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	const std::string_view answer = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, answer.size()));
	Drain(fixture, client, received, 10U);
	VHAL_CHECK_EQ(received, answer);
	VHAL_CHECK_EQ(laterRuns, 1U);
	VHAL_CHECK_EQ(laterAbandonedCount, 0U);
}


// The handler sets the bad-request flag and then calls RespondLater, and the step does not answer in its first run: the first run decides,
// so the server answers 400 at once, and the step does not run again.
void TestLaterHandlerFlagDecidesAtFirstRun() {
	ResetState();
	laterAnswerOnRun = 3U;
	ServerFixture fixture;
	VHAL_CHECK_EQ(fixture.Start(), ResultStatus::ok);
	SocketAdapterHost client;
	VHAL_CHECK(Connect(fixture, client));
	VHAL_CHECK_EQ(Send(client, "GET /later-flagged/x HTTP/1.1\r\nHost: test\r\n\r\n"), ResultStatus::ok);

	const std::string_view badRequest = "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n";
	std::string received;
	VHAL_CHECK(ReadBytes(fixture, client, received, badRequest.size()));
	Drain(fixture, client, received, 10U);
	VHAL_CHECK_EQ(received, badRequest);
	VHAL_CHECK_EQ(laterRuns, 1U);
	VHAL_CHECK_EQ(laterAbandonedCount, 1U);
}


// The upload limit passes with a deferred request that has no answer: the abandoned callback runs before the 408 is written, so no byte
// of the answer is out when it runs.
void TestLaterAbandonedBeforeTimeoutAnswer() {
	ResetState();
	FakeServerFixture fixture;
	orderSocket = &fixture.listener.socket;
	fixture.listener.socket.slices.push_back("POST /later-order HTTP/1.1\r\nHost: test\r\nContent-Length: 5\r\n\r\nab");
	fixture.listener.socket.endStatus = ResultStatus::timeout;
	fixture.listener.pending = true;
	fixture.server.SetTimeouts(30000U, 30000U);
	fixture.server.SetUploadTimeoutMs(20000U);
	for (std::size_t roundIndex = 0U; roundIndex < 25U; roundIndex++) {
		VhalSim::AdvanceMs(1000U);
		fixture.server.Process();
	}

	VHAL_CHECK_EQ(laterAbandonedCount, 1U);
	VHAL_CHECK_EQ(writtenAtAbandon, 0U);
	VHAL_CHECK_EQ(orderSocket->written, "HTTP/1.1 408 Request Timeout\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
}


// Pushes one request into the scripted socket and runs the server for rounds milliseconds.
void ServeScripted(FakeServerFixture& fixture, std::string_view request, std::size_t rounds) {
	fixture.listener.socket.slices.push_back(std::string(request));
	fixture.listener.pending = true;
	for (std::size_t roundIndex = 0U; roundIndex < rounds; roundIndex++) {
		VhalSim::AdvanceMs(1U);
		fixture.server.Process();
	}
}


// A server with no write buffer, over the scripted listener.
using UnbufferedServer = HttpServer<Routes, SlotCount, LineLimitBytes, CaptureLimitBytes, 0U>;

class UnbufferedFakeServerFixture {
public:
	FakeListener listener;
	UnbufferedServer server;


	UnbufferedFakeServerFixture()
		: server(listener) {
	}


	UnbufferedFakeServerFixture(const UnbufferedFakeServerFixture&) = delete;
	UnbufferedFakeServerFixture& operator=(const UnbufferedFakeServerFixture&) = delete;
};


// The answers of the handlers and the ones the server makes itself each reach the socket in one write, with the bytes of the answer.
void ServerSmallAnswersAreOneWrite() {
	struct Case {
		std::string_view request;
		std::string_view answer;
	};
	const Case cases[] = {
		{ "GET /hello HTTP/1.1\r\nHost: test\r\n\r\n", "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello" },
		{ "HEAD /hello HTTP/1.1\r\nHost: test\r\n\r\n", "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\n" },
		{ "GET /no-content HTTP/1.1\r\nHost: test\r\n\r\n", "HTTP/1.1 204 No Content\r\n\r\n" },
		{ "GET /ok HTTP/1.1\r\n\r\n", "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n" },
		{ "GET /nowhere HTTP/1.1\r\nHost: test\r\n\r\n", "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n" },
		{
			"POST /hello HTTP/1.1\r\nHost: test\r\n\r\n",
			"HTTP/1.1 405 Method Not Allowed\r\nAllow: GET, HEAD\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
		},
		{ "GET /silent HTTP/1.1\r\nHost: test\r\n\r\n", "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 0\r\n\r\n" },
	};
	for (const Case& testCase : cases) {
		ResetState();
		FakeServerFixture fixture;
		ServeScripted(fixture, testCase.request, 20U);
		VHAL_CHECK_EQ(fixture.listener.socket.writeSizes.size(), 1U);
		VHAL_CHECK_EQ(fixture.listener.socket.written, testCase.answer);
	}
}


// A request that never completes gets its 408 in one write, once the request timeout has passed.
void ServerRequestTimeoutAnswerIsOneWrite() {
	ResetState();
	FakeServerFixture fixture;
	fixture.listener.socket.endStatus = ResultStatus::timeout;
	ServeScripted(fixture, "GET /ok HTTP/1.1\r\nHost: test\r\n", 6000U);
	VHAL_CHECK_EQ(fixture.listener.socket.writeSizes.size(), 1U);
	VHAL_CHECK_EQ(
		fixture.listener.socket.written,
		"HTTP/1.1 408 Request Timeout\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
}


// A socket that fails its first, second or third write stops the large answer at that write, and the connection closes. The bytes
// before the failure are the ones the socket accepted.
void ServerFailedWriteStopsAndCloses() {
	const std::size_t allowedWrites[] = { 0U, 1U, 2U };
	const std::string head = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(LargeBodyBytes) + "\r\n\r\n";
	for (std::size_t allowed : allowedWrites) {
		ResetState();
		FakeServerFixture fixture;
		fixture.listener.socket.writesAllowed = allowed;
		ServeScripted(fixture, "GET /large HTTP/1.1\r\nHost: test\r\n\r\n", 20U);
		VHAL_CHECK(largeHandlerReturned);
		VHAL_CHECK_EQ(largeWriteStatus, ResultStatus::writeError);
		VHAL_CHECK(!fixture.listener.socket.IsOpen());
		VHAL_CHECK_EQ(fixture.listener.socket.writeSizes.size(), allowed);

		std::string expected = allowed == 0U ? std::string() : head;
		if (allowed == 2U) {
			expected += std::string(LargePieceBytes, '\0');
		}

		VHAL_CHECK_EQ(fixture.listener.socket.written, expected);
	}
}


// The 101 head of a take-over is written before the new owner gets the socket, so the owner's first byte follows it.
void ServerTakeOverWritesHeadBeforeOwnerBytes() {
	ResetState();
	FakeServerFixture fixture;
	ServeScripted(fixture, "GET /upgrade HTTP/1.1\r\nHost: test\r\n\r\n", 5U);
	const std::string_view switching = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: echo\r\nConnection: Upgrade\r\n\r\n";
	VHAL_CHECK_EQ(takeOverStatus, ResultStatus::ok);
	VHAL_CHECK(upgradedSocket == &fixture.listener.socket);
	VHAL_CHECK_EQ(fixture.listener.socket.writeSizes.size(), 1U);
	VHAL_CHECK_EQ(fixture.listener.socket.written, switching);

	std::array<uint8, 1> ownerByte{ 'x' };
	VHAL_CHECK_EQ(upgradedSocket->WriteByteArray(ownerByte.data(), 1U), ResultStatus::ok);
	VHAL_CHECK_EQ(fixture.listener.socket.written, std::string(switching) + "x");
}


// A take-over whose 101 head cannot be written is not a take-over: the handler gets the write error, the owner gets no socket, and the
// connection closes.
void ServerTakeOverWithFailedHeadIsRefused() {
	ResetState();
	FakeServerFixture fixture;
	fixture.listener.socket.writesAllowed = 0U;
	ServeScripted(fixture, "GET /upgrade HTTP/1.1\r\nHost: test\r\n\r\n", 5U);
	VHAL_CHECK_EQ(takeOverStatus, ResultStatus::writeError);
	VHAL_CHECK(upgradedSocket == nullptr);
	VHAL_CHECK(!fixture.listener.socket.IsOpen());
	VHAL_CHECK(fixture.listener.socket.written.empty());
}


// The bytes that an incomplete answer gathered are dropped with its connection, so the next connection gets exactly its own answer.
void ServerIncompleteAnswerBytesStayWithItsConnection() {
	ResetState();
	FakeServerFixture fixture;
	ServeScripted(fixture, "GET /begin-only HTTP/1.1\r\nHost: test\r\n\r\n", 10U);
	VHAL_CHECK(!fixture.listener.socket.IsOpen());
	ServeScripted(fixture, "GET /ok HTTP/1.1\r\nHost: test\r\n\r\n", 10U);
	VHAL_CHECK_EQ(fixture.listener.socket.written, OkResponse);
}


// With no write buffer each part of the answer is a write of its own, as before the buffer: the answer of /ok takes nine writes.
void ServerWithoutWriteBufferWritesEachPart() {
	ResetState();
	UnbufferedFakeServerFixture fixture;
	fixture.listener.socket.slices.push_back("GET /ok HTTP/1.1\r\nHost: test\r\n\r\n");
	fixture.listener.pending = true;
	for (std::size_t roundIndex = 0U; roundIndex < 20U; roundIndex++) {
		VhalSim::AdvanceMs(1U);
		fixture.server.Process();
	}

	VHAL_CHECK_EQ(fixture.listener.socket.writeSizes.size(), 9U);
	VHAL_CHECK_EQ(fixture.listener.socket.written, OkResponse);
}


// The 100 Continue goes out when the handler returns. The step answers in its third run, and that answer is one write after it.
void ServerLaterAnswerOnThirdRunAfterContinue() {
	ResetState();
	laterAnswerOnRun = 3U;
	FakeServerFixture fixture;
	fixture.listener.socket.slices.push_back(
		"POST /later-upload HTTP/1.1\r\nHost: test\r\nExpect: 100-continue\r\nContent-Length: 4\r\n\r\n");
	fixture.listener.socket.slices.push_back("abcd");
	fixture.listener.pending = true;
	const std::string_view continueLine = "HTTP/1.1 100 Continue\r\n\r\n";
	const std::string_view answer = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";

	VhalSim::AdvanceMs(1U);
	fixture.server.Process();
	VHAL_CHECK_EQ(fixture.listener.socket.writeSizes.size(), 1U);
	VHAL_CHECK_EQ(fixture.listener.socket.written, continueLine);

	for (std::size_t roundIndex = 0U; roundIndex < 5U; roundIndex++) {
		VhalSim::AdvanceMs(1U);
		fixture.server.Process();
	}

	VHAL_CHECK_EQ(laterRuns, 3U);
	VHAL_CHECK_EQ(receivedBody, "abcd");
	VHAL_CHECK_EQ(fixture.listener.socket.writeSizes.size(), 2U);
	VHAL_CHECK_EQ(fixture.listener.socket.written, std::string(continueLine) + std::string(answer));
}


// The passes of the server up to the first one that did nothing, which is not counted.
std::size_t PassesThatDidSomething(FakeServerFixture& fixture) {
	std::size_t passes = 0U;
	while (passes < MaximumRounds && fixture.server.Process()) {
		passes++;
	}

	return passes;
}


// A loop that sleeps after a pass that returned false leaves nothing in the socket: the whole request has come, it is longer than one read of the
// server, and it is answered before the first false.
void ServerProcessReturnsTrueWhileBytesWait() {
	ResetState();
	FakeServerFixture fixture;
	fixture.listener.socket.endStatus = ResultStatus::timeout;
	VHAL_CHECK(!fixture.server.Process());

	std::string request = "GET /hello HTTP/1.1\r\nHost: test\r\n";
	for (std::size_t line = 0U; line < 10U; line++) {
		request += "X-Note: 0123456789012345678901234567890123456789\r\n";
	}

	fixture.listener.socket.slices.push_back(request + "\r\n");
	fixture.listener.pending = true;
	VHAL_CHECK(PassesThatDidSomething(fixture) > 1U);
	VHAL_CHECK_EQ(fixture.listener.socket.written, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello");
}


// A step that has not answered is no progress, and its answer is, since the next request may wait in the socket already.
void ServerProcessReturnsFalseWhileTheStepWaits() {
	ResetState();
	laterAnswerOnRun = 3U;
	FakeServerFixture fixture;
	fixture.listener.socket.endStatus = ResultStatus::timeout;
	fixture.listener.socket.slices.push_back("GET /later-count HTTP/1.1\r\nHost: test\r\n\r\n");
	fixture.listener.socket.slices.push_back("GET /ok HTTP/1.1\r\nHost: test\r\n\r\n");
	fixture.listener.pending = true;

	VHAL_CHECK(fixture.server.Process());
	VHAL_CHECK_EQ(laterRuns, 1U);
	VHAL_CHECK(!fixture.server.Process());
	VHAL_CHECK_EQ(laterRuns, 2U);
	VHAL_CHECK(fixture.server.Process());
	VHAL_CHECK_EQ(laterRuns, 3U);
	VHAL_CHECK_EQ(PassesThatDidSomething(fixture), 1U);
	VHAL_CHECK(fixture.listener.socket.written.ends_with(OkResponse));
}


// A connection that is closed gives its slot back, so the pass that closes it returns true: by the idle time-out, and by the peer.
void ServerProcessReturnsTrueForAClose() {
	ResetState();
	FakeServerFixture fixture;
	fixture.server.SetTimeouts(100U, 5000U);
	fixture.listener.socket.endStatus = ResultStatus::timeout;
	fixture.listener.pending = true;
	VHAL_CHECK_EQ(PassesThatDidSomething(fixture), 1U);
	VhalSim::AdvanceMs(100U);
	VHAL_CHECK_EQ(PassesThatDidSomething(fixture), 1U);
	VHAL_CHECK(!fixture.listener.socket.IsOpen());

	fixture.listener.pending = true;
	VHAL_CHECK_EQ(PassesThatDidSomething(fixture), 1U);
	fixture.listener.socket.endStatus = ResultStatus::connectionClosed;
	VHAL_CHECK_EQ(PassesThatDidSomething(fixture), 1U);
	VHAL_CHECK(!fixture.listener.socket.IsOpen());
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
		{ "http-server-later-answer-after-body", TestLaterAnswerAfterTheBody },
		{ "http-server-later-step-runs-until-it-answers", TestLaterStepRunsUntilItAnswers },
		{ "http-server-later-without-body", TestLaterWithoutABody },
		{ "http-server-later-wait-limit", TestLaterWaitLimit },
		{ "http-server-later-slow-upload", TestLaterSlowUpload },
		{ "http-server-later-stalled-upload", TestLaterStalledUpload },
		{ "http-server-later-client-leaves-in-body", TestLaterClientLeavesInTheBody },
		{ "http-server-later-expect-continue", TestLaterExpectContinue },
		{ "http-server-expect-continue-without-later", TestExpectContinueWithoutLater },
		{ "http-server-later-pipelined-next-request", TestLaterPipelinedNextRequest },
		{ "http-server-later-incomplete-response", TestLaterIncompleteResponse },
		{ "http-server-absolute-timeout-after-answer-closes", TestAbsoluteTimeoutAfterAnswerCloses },
		{ "http-server-later-wait-keeps-timeouts-off", TestLaterWaitKeepsTimeoutsOff },
		{ "http-server-later-body-ends-after-idle-time", TestLaterBodyEndsAfterIdleTime },
		{ "http-server-later-closed-slot-abandons", TestLaterClosedSlotAbandons },
		{ "http-server-later-continue-write-fails", TestLaterContinueWriteFails },
		{ "http-server-later-malformed-next-after-answer", TestLaterMalformedNextRequestAfterAnswer },
		{ "http-server-later-bad-request-in-step", TestLaterBadRequestInTheStep },
		{ "http-server-later-step-answers-despite-flag", TestLaterStepAnswersDespiteTheFlag },
		{ "http-server-later-handler-flag-decides-at-first-run", TestLaterHandlerFlagDecidesAtFirstRun },
		{ "http-server-later-trickled-upload", TestLaterTrickledUpload },
		{ "http-server-later-upload-limit-default", TestLaterUploadLimitDefault },
		{ "http-server-later-upload-limit-piece-does-not-save", TestLaterUploadLimitPieceDoesNotSave },
		{ "http-server-later-upload-limit-across-tick-wrap", TestLaterUploadLimitAcrossTheTickWrap },
		{ "http-server-later-abandoned-before-timeout-answer", TestLaterAbandonedBeforeTimeoutAnswer },
		{ "http-server-small-answers-one-write", ServerSmallAnswersAreOneWrite },
		{ "http-server-request-timeout-one-write", ServerRequestTimeoutAnswerIsOneWrite },
		{ "http-server-failed-write-stops-and-closes", ServerFailedWriteStopsAndCloses },
		{ "http-server-take-over-writes-head-first", ServerTakeOverWritesHeadBeforeOwnerBytes },
		{ "http-server-take-over-failed-head-refused", ServerTakeOverWithFailedHeadIsRefused },
		{ "http-server-incomplete-bytes-stay-with-connection", ServerIncompleteAnswerBytesStayWithItsConnection },
		{ "http-server-without-write-buffer", ServerWithoutWriteBufferWritesEachPart },
		{ "http-server-later-third-run-after-continue", ServerLaterAnswerOnThirdRunAfterContinue },
		{ "http-server-process-true-while-bytes-wait", ServerProcessReturnsTrueWhileBytesWait },
		{ "http-server-process-false-while-step-waits", ServerProcessReturnsFalseWhileTheStepWaits },
		{ "http-server-process-true-for-a-close", ServerProcessReturnsTrueForAClose },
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
