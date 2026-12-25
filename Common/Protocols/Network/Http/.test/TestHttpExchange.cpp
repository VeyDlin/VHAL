// Unit tests for HttpExchange. The writer runs against a FakeSocket, which records every byte written. The exact bytes of each
// response are compared, and every refusal is checked to write nothing.
#include "FakeSocket.h"
#include <VHAL.h>
#include <VhalCheck.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRequestParser.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/Callback/Ref.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/TextNumber/TextNumber.h>
#include <array>
#include <cstddef>
#include <cstdio>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>


namespace {

constexpr std::string_view KeptNameTable[] = { "X-Token", "X-Empty" };
const std::span<const std::string_view> KeptNames(KeptNameTable);

// The bytes that the receiver of the body collected.
std::string ReceivedBody;


// The value of the kept header at index: X-Token is "abc", X-Empty is "". Any other index is not in the request.
bool CapturedValue(std::size_t index, std::string_view& value) {
	if (index == 0U) {
		value = "abc";
		return true;
	}

	if (index == 1U) {
		value = "";
		return true;
	}

	return false;
}


std::span<const uint8> Bytes(std::string_view text) {
	return std::span<const uint8>(reinterpret_cast<const uint8 *>(text.data()), text.size());
}


HttpRequestHead MakeHead(HttpRequestMethod method, HttpVersion version, std::string_view target, bool keepAlive) {
	HttpRequestHead head;
	head.method = method;
	head.version = version;
	head.target = target;
	head.keepAlive = keepAlive;
	return head;
}


// The exchange of a request to pattern /items/{id}. The path is given by the caller, as the server gives it. The writer gathers into
// writeBuffer; an empty buffer writes every part straight to the connection.
HttpExchange MakeExchange(
	const HttpRequestHead& head,
	std::string_view path,
	SocketAdapter& connection,
	bool pipelined,
	std::span<uint8> writeBuffer = {})
{
	return HttpExchange(
		head,
		"/items/{id}",
		path,
		connection,
		pipelined,
		KeptNames,
		CapturedValue,
		writeBuffer);
}


// A 200 response to a keep-alive HTTP/1.1 GET, the exchange most tests start from.
HttpExchange MakeGet(SocketAdapter& connection) {
	HttpRequestHead head = MakeHead(HttpRequestMethod::Get, HttpVersion::Http11, "/items/42", true);
	return MakeExchange(head, "/items/42", connection, false);
}


// The same keep-alive HTTP/1.1 GET, with its writer gathering into buffer.
HttpExchange MakeGathering(SocketAdapter& connection, std::span<uint8> buffer) {
	HttpRequestHead head = MakeHead(HttpRequestMethod::Get, HttpVersion::Http11, "/items/42", true);
	return MakeExchange(head, "/items/42", connection, false, buffer);
}


// Checks the sizes of the writes that reached the socket, in order.
void CheckWriteSizes(const FakeSocket& socket, std::initializer_list<std::size_t> sizes) {
	VHAL_CHECK_EQ(socket.writeSizes.size(), sizes.size());
	std::size_t index = 0U;
	for (std::size_t size : sizes) {
		if (index < socket.writeSizes.size()) {
			VHAL_CHECK_EQ(static_cast<std::size_t>(socket.writeSizes[index]), size);
		}

		index++;
	}
}


void ExchangeKeepAliveBytes11() {
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(exchange.AddHeader("Content-Type", "text/plain") == ResultStatus::ok);
	VHAL_CHECK(exchange.StartBody(2U) == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes("ok")) == ResultStatus::ok);
	VHAL_CHECK(exchange.FinishBody() == ResultStatus::ok);
	VHAL_CHECK(socket.written == "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 2\r\n\r\nok");
}


void ExchangeKeepAliveHeaderHttp10() {
	FakeSocket socket;
	HttpRequestHead head = MakeHead(HttpRequestMethod::Get, HttpVersion::Http10, "/items/42", true);
	HttpExchange exchange = MakeExchange(head, "/items/42", socket, false);
	VHAL_CHECK(exchange.Respond(200U, "ok") == ResultStatus::ok);
	VHAL_CHECK(socket.written == "HTTP/1.0 200 OK\r\nContent-Length: 2\r\nConnection: keep-alive\r\n\r\nok");
}


// Respond() without a body. A 204 carries no Content-Length and no Transfer-Encoding, and a body for it is refused (RFC 9110 section 8.6, RFC 9112
// section 6.1). Another status says Content-Length: 0, so that the client does not wait.
void ExchangeRespondWithoutBody() {
	FakeSocket socket;
	HttpRequestHead head = MakeHead(HttpRequestMethod::Get, HttpVersion::Http11, "/items/42", true);
	HttpExchange exchange = MakeExchange(head, "/items/42", socket, false);
	VHAL_CHECK(exchange.Respond(204U) == ResultStatus::ok);
	VHAL_CHECK(exchange.ResponseComplete());
	VHAL_CHECK(socket.written == "HTTP/1.1 204 No Content\r\n\r\n");

	FakeSocket socketCreated;
	HttpExchange exchangeCreated = MakeExchange(head, "/items/42", socketCreated, false);
	VHAL_CHECK(exchangeCreated.Respond(201U) == ResultStatus::ok);
	VHAL_CHECK(socketCreated.written == "HTTP/1.1 201 Created\r\nContent-Length: 0\r\n\r\n");

	FakeSocket socketBody;
	HttpExchange exchangeBody = MakeExchange(head, "/items/42", socketBody, false);
	VHAL_CHECK(exchangeBody.Begin(204U) == ResultStatus::ok);
	VHAL_CHECK(exchangeBody.StartBody(1U) == ResultStatus::invalidParameter);
	VHAL_CHECK(exchangeBody.StartChunked() == ResultStatus::invalidParameter);
	VHAL_CHECK(exchangeBody.StartBody(0U) == ResultStatus::ok);
	VHAL_CHECK(exchangeBody.FinishBody() == ResultStatus::ok);
	VHAL_CHECK(socketBody.written == "HTTP/1.1 204 No Content\r\n\r\n");
}


void ExchangeCloseHeaderWhenNotKeepAlive() {
	FakeSocket socket11;
	HttpRequestHead head11 = MakeHead(HttpRequestMethod::Get, HttpVersion::Http11, "/items/42", false);
	HttpExchange exchange11 = MakeExchange(head11, "/items/42", socket11, false);
	VHAL_CHECK(exchange11.Respond(404U, "no") == ResultStatus::ok);
	VHAL_CHECK(socket11.written == "HTTP/1.1 404 Not Found\r\nContent-Length: 2\r\nConnection: close\r\n\r\nno");

	FakeSocket socket10;
	HttpRequestHead head10 = MakeHead(HttpRequestMethod::Get, HttpVersion::Http10, "/items/42", false);
	HttpExchange exchange10 = MakeExchange(head10, "/items/42", socket10, false);
	VHAL_CHECK(exchange10.Respond(404U, "no") == ResultStatus::ok);
	VHAL_CHECK(socket10.written == "HTTP/1.0 404 Not Found\r\nContent-Length: 2\r\nConnection: close\r\n\r\nno");
}


void ExchangeChunkedBytes() {
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(exchange.StartChunked() == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes("hello")) == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes("")) == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes("abcdefghijklmnopqrstuvwxyz")) == ResultStatus::ok);
	VHAL_CHECK(exchange.FinishBody() == ResultStatus::ok);
	VHAL_CHECK(socket.written ==
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n1a\r\nabcdefghijklmnopqrstuvwxyz\r\n0\r\n\r\n");
}


// An HTTP/1.0 client does not read chunked framing, so the body runs until the connection closes.
void ExchangeChunkedConnectionHeader() {
	FakeSocket socket;
	HttpRequestHead head = MakeHead(HttpRequestMethod::Get, HttpVersion::Http10, "/items/42", true);
	HttpExchange exchange = MakeExchange(head, "/items/42", socket, false);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(exchange.StartChunked() == ResultStatus::ok);
	VHAL_CHECK(socket.written == "HTTP/1.0 200 OK\r\nConnection: close\r\n\r\n");
}


void ExchangeHttp10StreamWritesRawBody() {
	FakeSocket socket;
	HttpRequestHead head = MakeHead(HttpRequestMethod::Get, HttpVersion::Http10, "/items/42", true);
	HttpExchange exchange = MakeExchange(head, "/items/42", socket, false);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(exchange.StartChunked() == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes("hello")) == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes("")) == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes("world")) == ResultStatus::ok);
	VHAL_CHECK(exchange.FinishBody() == ResultStatus::ok);
	VHAL_CHECK(socket.written == "HTTP/1.0 200 OK\r\nConnection: close\r\n\r\nhelloworld");
}


void ExchangeHeadSuppressesBody() {
	FakeSocket socket;
	HttpRequestHead head = MakeHead(HttpRequestMethod::Head, HttpVersion::Http11, "/items/42", true);
	HttpExchange exchange = MakeExchange(head, "/items/42", socket, false);
	VHAL_CHECK(exchange.Respond(200U, "body") == ResultStatus::ok);
	VHAL_CHECK(socket.written == "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\n");
}


void ExchangeHeadSuppressesChunkedBody() {
	FakeSocket socket;
	HttpRequestHead head = MakeHead(HttpRequestMethod::Head, HttpVersion::Http11, "/items/42", true);
	HttpExchange exchange = MakeExchange(head, "/items/42", socket, false);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(exchange.StartChunked() == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes("x")) == ResultStatus::ok);
	VHAL_CHECK(exchange.FinishBody() == ResultStatus::ok);
	VHAL_CHECK(socket.written == "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n");
}


void ExchangeRespondSpanAndText() {
	FakeSocket socketSpan;
	HttpRequestHead head = MakeHead(HttpRequestMethod::Get, HttpVersion::Http11, "/items/42", true);
	HttpExchange exchangeSpan = MakeExchange(head, "/items/42", socketSpan, false);
	VHAL_CHECK(exchangeSpan.Respond(201U, Bytes("made")) == ResultStatus::ok);
	VHAL_CHECK(socketSpan.written == "HTTP/1.1 201 Created\r\nContent-Length: 4\r\n\r\nmade");

	FakeSocket socketText;
	HttpExchange exchangeText = MakeExchange(head, "/items/42", socketText, false);
	VHAL_CHECK(exchangeText.Respond(204U, "") == ResultStatus::ok);
	VHAL_CHECK(socketText.written == "HTTP/1.1 204 No Content\r\n\r\n");
}


// Each write takes the time left before the deadline, and sets the I/O timeout of the socket to it for that one write.
void ExchangeDeadlineSetsRemainingTimeForEachWrite() {
	VhalSim::SetMs(1000U);
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	exchange.SetDeadline(1100U);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(!socket.writeTimeouts.empty() && socket.writeTimeouts.back() == 100U);

	VhalSim::AdvanceMs(40U);
	VHAL_CHECK(exchange.AddHeader("X-Step", "one") == ResultStatus::ok);
	VHAL_CHECK(socket.writeTimeouts.back() == 60U);
	VHAL_CHECK(!exchange.ResponseFailed());
}


// Once nothing remains, the write fails with timeout before it reaches the socket, and the failure sticks: later writes write nothing.
void ExchangeDeadlinePassedFailsWriteWithoutWriting() {
	VhalSim::SetMs(1000U);
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	exchange.SetDeadline(1100U);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VhalSim::AdvanceMs(100U);

	const std::string writtenBefore = socket.written;
	const std::size_t writesBefore = socket.writeTimeouts.size();
	VHAL_CHECK(exchange.AddHeader("X-Late", "1") == ResultStatus::timeout);
	VHAL_CHECK(exchange.ResponseFailed());
	VHAL_CHECK(exchange.AddHeader("X-Later", "2") == ResultStatus::timeout);
	VHAL_CHECK(socket.written == writtenBefore);
	VHAL_CHECK(socket.writeTimeouts.size() == writesBefore);
}


// The tick wraps every 2^32 ms. A deadline that is 100 ms after a tick near the wrap is still 100 ms away after the wrap.
void ExchangeDeadlineAcrossTickWrap() {
	VhalSim::SetMs(static_cast<uint64>(0xFFFFFFF0U));
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	exchange.SetDeadline(0xFFFFFFF0U + 100U);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(!socket.writeTimeouts.empty() && socket.writeTimeouts.back() == 100U);

	VhalSim::AdvanceMs(60U);
	VHAL_CHECK(exchange.AddHeader("X-Wrap", "1") == ResultStatus::ok);
	VHAL_CHECK(socket.writeTimeouts.back() == 40U);

	VhalSim::AdvanceMs(40U);
	VHAL_CHECK(exchange.AddHeader("X-Late", "2") == ResultStatus::timeout);
}


// A deadline 5 ms behind the tick is passed. Its difference is a large uint32 with the top bit set, which the signed check refuses.
void ExchangeDeadlineBehindTickIsPassed() {
	VhalSim::SetMs(16U);
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	exchange.SetDeadline(11U);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::timeout);
	VHAL_CHECK(socket.written.empty());
	VHAL_CHECK(exchange.ResponseFailed());
}


void ExchangeSwitchingProtocolsTakeOver() {
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	VHAL_CHECK(exchange.Begin(101U) == ResultStatus::ok);
	VHAL_CHECK(exchange.AddHeader("Upgrade", "websocket") == ResultStatus::ok);
	VHAL_CHECK(exchange.AddHeader("Connection", "Upgrade") == ResultStatus::ok);
	VHAL_CHECK(exchange.EndHeaders() == ResultStatus::ok);
	VHAL_CHECK(socket.written == "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n\r\n");
	VHAL_CHECK(exchange.TakeOver() == ResultStatus::ok);
	VHAL_CHECK(exchange.TakenOver());
	VHAL_CHECK(&exchange.Socket() == &socket);
}


void ExchangeEndHeadersAddsNoConnectionHeader() {
	FakeSocket socket;
	HttpRequestHead head = MakeHead(HttpRequestMethod::Get, HttpVersion::Http11, "/items/42", false);
	HttpExchange exchange = MakeExchange(head, "/items/42", socket, false);
	VHAL_CHECK(exchange.Begin(101U) == ResultStatus::ok);
	VHAL_CHECK(exchange.EndHeaders() == ResultStatus::ok);
	VHAL_CHECK(socket.written == "HTTP/1.1 101 Switching Protocols\r\n\r\n");
}


void ExchangeTakeOverRefusedWithPipelinedBytes() {
	FakeSocket socket;
	HttpRequestHead head = MakeHead(HttpRequestMethod::Get, HttpVersion::Http11, "/items/42", true);
	HttpExchange exchange = MakeExchange(head, "/items/42", socket, true);
	VHAL_CHECK(exchange.Begin(101U) == ResultStatus::ok);
	VHAL_CHECK(exchange.EndHeaders() == ResultStatus::ok);
	std::string written = socket.written;
	VHAL_CHECK(exchange.TakeOver() == ResultStatus::invalidData);
	VHAL_CHECK(!exchange.TakenOver());
	VHAL_CHECK(socket.written == written);
}


void ExchangeWritesRefusedAfterTakeOver() {
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	VHAL_CHECK(exchange.Begin(101U) == ResultStatus::ok);
	VHAL_CHECK(exchange.EndHeaders() == ResultStatus::ok);
	VHAL_CHECK(exchange.TakeOver() == ResultStatus::ok);
	std::string written = socket.written;
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::invalidData);
	VHAL_CHECK(exchange.AddHeader("X-Late", "1") == ResultStatus::invalidData);
	VHAL_CHECK(exchange.StartBody(1U) == ResultStatus::invalidData);
	VHAL_CHECK(exchange.EndHeaders() == ResultStatus::invalidData);
	VHAL_CHECK(exchange.WriteBody(Bytes("x")) == ResultStatus::invalidData);
	VHAL_CHECK(exchange.FinishBody() == ResultStatus::invalidData);
	VHAL_CHECK(exchange.TakeOver() == ResultStatus::invalidData);
	VHAL_CHECK(socket.written == written);
}


void ExchangeTakeOverNeedsEndHeaders() {
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	VHAL_CHECK(exchange.TakeOver() == ResultStatus::invalidParameter);
	VHAL_CHECK(exchange.Begin(101U) == ResultStatus::ok);
	VHAL_CHECK(exchange.TakeOver() == ResultStatus::invalidParameter);
	VHAL_CHECK(!exchange.TakenOver());
	FakeSocket fixedSocket;
	HttpExchange fixedExchange = MakeGet(fixedSocket);
	VHAL_CHECK(fixedExchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(fixedExchange.StartBody(0U) == ResultStatus::ok);
	VHAL_CHECK(fixedExchange.TakeOver() == ResultStatus::invalidParameter);
	VHAL_CHECK(!fixedExchange.TakenOver());
}


void ExchangeWrongCallOrderWritesNothing() {
	{
		FakeSocket socket;
		HttpExchange exchange = MakeGet(socket);
		VHAL_CHECK(exchange.WriteBody(Bytes("x")) == ResultStatus::invalidParameter);
		VHAL_CHECK(exchange.AddHeader("X-Early", "1") == ResultStatus::invalidParameter);
		VHAL_CHECK(exchange.StartBody(1U) == ResultStatus::invalidParameter);
		VHAL_CHECK(exchange.StartChunked() == ResultStatus::invalidParameter);
		VHAL_CHECK(exchange.EndHeaders() == ResultStatus::invalidParameter);
		VHAL_CHECK(exchange.FinishBody() == ResultStatus::invalidParameter);
		VHAL_CHECK(socket.written.empty());
	}

	{
		FakeSocket socket;
		HttpExchange exchange = MakeGet(socket);
		VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
		std::string written = socket.written;
		VHAL_CHECK(exchange.Begin(200U) == ResultStatus::invalidParameter);
		VHAL_CHECK(exchange.WriteBody(Bytes("x")) == ResultStatus::invalidParameter);
		VHAL_CHECK(exchange.FinishBody() == ResultStatus::invalidParameter);
		VHAL_CHECK(socket.written == written);
	}

	{
		FakeSocket socket;
		HttpExchange exchange = MakeGet(socket);
		VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
		VHAL_CHECK(exchange.StartBody(2U) == ResultStatus::ok);
		std::string written = socket.written;
		VHAL_CHECK(exchange.StartBody(2U) == ResultStatus::invalidParameter);
		VHAL_CHECK(exchange.StartChunked() == ResultStatus::invalidParameter);
		VHAL_CHECK(exchange.EndHeaders() == ResultStatus::invalidParameter);
		VHAL_CHECK(exchange.AddHeader("X-Late", "1") == ResultStatus::invalidParameter);
		VHAL_CHECK(socket.written == written);
	}

	{
		FakeSocket socket;
		HttpExchange exchange = MakeGet(socket);
		VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
		VHAL_CHECK(exchange.EndHeaders() == ResultStatus::ok);
		std::string written = socket.written;
		VHAL_CHECK(exchange.FinishBody() == ResultStatus::invalidParameter);
		VHAL_CHECK(exchange.WriteBody(Bytes("x")) == ResultStatus::invalidParameter);
		VHAL_CHECK(exchange.WriteBody(Bytes("")) == ResultStatus::ok);
		VHAL_CHECK(exchange.StartBody(0U) == ResultStatus::invalidParameter);
		VHAL_CHECK(socket.written == written);
	}

	{
		FakeSocket socket;
		HttpExchange exchange = MakeGet(socket);
		VHAL_CHECK(exchange.Respond(200U, "ok") == ResultStatus::ok);
		std::string written = socket.written;
		VHAL_CHECK(exchange.Begin(200U) == ResultStatus::invalidParameter);
		VHAL_CHECK(exchange.WriteBody(Bytes("x")) == ResultStatus::invalidParameter);
		VHAL_CHECK(exchange.FinishBody() == ResultStatus::invalidParameter);
		VHAL_CHECK(exchange.TakeOver() == ResultStatus::invalidParameter);
		VHAL_CHECK(socket.written == written);
	}
}


void ExchangeWrongLengthRefused() {
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(exchange.StartBody(3U) == ResultStatus::ok);
	std::string written = socket.written;
	VHAL_CHECK(exchange.WriteBody(Bytes("abcd")) == ResultStatus::invalidParameter);
	VHAL_CHECK(socket.written == written);
	VHAL_CHECK(exchange.WriteBody(Bytes("ab")) == ResultStatus::ok);
	VHAL_CHECK(exchange.FinishBody() == ResultStatus::invalidData);
	VHAL_CHECK(exchange.WriteBody(Bytes("c")) == ResultStatus::ok);
	VHAL_CHECK(exchange.FinishBody() == ResultStatus::ok);
	VHAL_CHECK(socket.written == "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nabc");
}


void ExchangeBadHeaderNameOrValue() {
	const std::string_view badTexts[] = { "a\rb", "a\nb", std::string_view("a\0b", 3U) };
	for (std::string_view badText : badTexts) {
		FakeSocket socket;
		HttpExchange exchange = MakeGet(socket);
		VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
		std::string written = socket.written;
		VHAL_CHECK(exchange.AddHeader(badText, "v") == ResultStatus::invalidParameter);
		VHAL_CHECK(exchange.AddHeader("X-Bad", badText) == ResultStatus::invalidParameter);
		VHAL_CHECK(exchange.AddHeader("", "v") == ResultStatus::invalidParameter);
		VHAL_CHECK(socket.written == written);
		VHAL_CHECK(exchange.AddHeader("X-Good", "ok") == ResultStatus::ok);
		VHAL_CHECK(socket.written == written + "X-Good: ok\r\n");
	}
}


void ExchangeUnknownStatusRefused() {
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	VHAL_CHECK(exchange.Begin(0U) == ResultStatus::invalidParameter);
	VHAL_CHECK(exchange.Begin(99U) == ResultStatus::invalidParameter);
	VHAL_CHECK(exchange.Begin(299U) == ResultStatus::invalidParameter);
	VHAL_CHECK(exchange.Begin(600U) == ResultStatus::invalidParameter);
	VHAL_CHECK(socket.written.empty());
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(socket.written == "HTTP/1.1 200 OK\r\n");
}


void ExchangeReasonPhrases() {
	struct StatusCase {
		uint16 status;
		const char *line;
	};

	const StatusCase cases[] = {
		{ 101U, "HTTP/1.1 101 Switching Protocols\r\n" },
		{ 200U, "HTTP/1.1 200 OK\r\n" },
		{ 201U, "HTTP/1.1 201 Created\r\n" },
		{ 204U, "HTTP/1.1 204 No Content\r\n" },
		{ 304U, "HTTP/1.1 304 Not Modified\r\n" },
		{ 400U, "HTTP/1.1 400 Bad Request\r\n" },
		{ 404U, "HTTP/1.1 404 Not Found\r\n" },
		{ 405U, "HTTP/1.1 405 Method Not Allowed\r\n" },
		{ 408U, "HTTP/1.1 408 Request Timeout\r\n" },
		{ 414U, "HTTP/1.1 414 URI Too Long\r\n" },
		{ 431U, "HTTP/1.1 431 Request Header Fields Too Large\r\n" },
		{ 500U, "HTTP/1.1 500 Internal Server Error\r\n" },
		{ 501U, "HTTP/1.1 501 Not Implemented\r\n" },
		{ 505U, "HTTP/1.1 505 HTTP Version Not Supported\r\n" },
	};

	for (const StatusCase &statusCase : cases) {
		FakeSocket socket;
		HttpExchange exchange = MakeGet(socket);
		VHAL_CHECK(exchange.Begin(statusCase.status) == ResultStatus::ok);
		VHAL_CHECK(socket.written == statusCase.line);
	}

	FakeSocket socket10;
	HttpRequestHead head10 = MakeHead(HttpRequestMethod::Get, HttpVersion::Http10, "/items/42", true);
	HttpExchange exchange10 = MakeExchange(head10, "/items/42", socket10, false);
	VHAL_CHECK(exchange10.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(socket10.written == "HTTP/1.0 200 OK\r\n");
}


void ExchangeParametersAndIntegers() {
	FakeSocket socket;
	HttpRequestHead head = MakeHead(HttpRequestMethod::Get, HttpVersion::Http11, "/items/42?limit=7&bad=x9&big=300", true);
	HttpExchange exchange = MakeExchange(head, "/items/42", socket, false);
	std::string_view text;
	VHAL_CHECK(exchange.Parameter("id", text));
	VHAL_CHECK(text == "42");
	VHAL_CHECK(!exchange.Parameter("missing", text));

	uint32 identifier = 0U;
	VHAL_CHECK(exchange.ReadParameter<uint32>("id", identifier));
	VHAL_CHECK(identifier == 42U);
	VHAL_CHECK(!exchange.BadRequest());

	VHAL_CHECK(!exchange.ReadParameter<uint32>("missing", identifier));
	VHAL_CHECK(exchange.BadRequest());
	exchange.ClearBadRequest();
	VHAL_CHECK(!exchange.BadRequest());

	VHAL_CHECK(!exchange.ReadParameter<uint32>("id", identifier, IntegerOptions<uint32>{}.WithRange(0U, 10U)));
	VHAL_CHECK(exchange.BadRequest());
	exchange.ClearBadRequest();

	uint8 limit = 0U;
	VHAL_CHECK(exchange.ReadQuery<uint8>("limit", limit));
	VHAL_CHECK(limit == 7U);
	VHAL_CHECK(!exchange.ReadQuery<uint8>("bad", limit));
	VHAL_CHECK(exchange.BadRequest());
	exchange.ClearBadRequest();
	VHAL_CHECK(!exchange.ReadQuery<uint8>("big", limit));
	VHAL_CHECK(exchange.BadRequest());
	exchange.ClearBadRequest();
	VHAL_CHECK(!exchange.ReadQuery<uint8>("none", limit));
	VHAL_CHECK(exchange.BadRequest());
}


void ExchangeParameterNotParsing() {
	FakeSocket socket;
	HttpRequestHead head = MakeHead(HttpRequestMethod::Get, HttpVersion::Http11, "/items/4x", true);
	HttpExchange exchange = MakeExchange(head, "/items/4x", socket, false);
	uint32 identifier = 0U;
	VHAL_CHECK(!exchange.ReadParameter<uint32>("id", identifier));
	VHAL_CHECK(exchange.BadRequest());
}


void ExchangeQueryValueCases() {
	FakeSocket socket;
	HttpRequestHead head = MakeHead(HttpRequestMethod::Get, HttpVersion::Http11, "/search?a=1&b=2&a=3&flag&empty=&x=y=z", true);
	HttpExchange exchange = MakeExchange(head, "/search", socket, false);
	std::string_view value;
	VHAL_CHECK(exchange.QueryValue("a", value));
	VHAL_CHECK(value == "1");
	VHAL_CHECK(exchange.QueryValue("b", value));
	VHAL_CHECK(value == "2");
	VHAL_CHECK(exchange.QueryValue("flag", value));
	VHAL_CHECK(value.empty());
	VHAL_CHECK(exchange.QueryValue("empty", value));
	VHAL_CHECK(value.empty());
	VHAL_CHECK(exchange.QueryValue("x", value));
	VHAL_CHECK(value == "y=z");
	VHAL_CHECK(!exchange.QueryValue("A", value));
	VHAL_CHECK(!exchange.QueryValue("fla", value));
	VHAL_CHECK(!exchange.QueryValue("c", value));

	FakeSocket noQuerySocket;
	HttpRequestHead noQueryHead = MakeHead(HttpRequestMethod::Get, HttpVersion::Http11, "/search", true);
	HttpExchange noQuery = MakeExchange(noQueryHead, "/search", noQuerySocket, false);
	VHAL_CHECK(!noQuery.QueryValue("a", value));
	VHAL_CHECK(noQuery.Query().empty());
}


void ExchangeKeptHeaderLookup() {
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	std::string_view value;
	VHAL_CHECK(exchange.Header("x-token", value));
	VHAL_CHECK(value == "abc");
	VHAL_CHECK(exchange.Header("X-EMPTY", value));
	VHAL_CHECK(value.empty());
	VHAL_CHECK(!exchange.Header("X-Other", value));
	VHAL_CHECK(!exchange.Header("Content-Type", value));
}


void ExchangeRequestAccessors() {
	FakeSocket socket;
	HttpRequestHead head = MakeHead(HttpRequestMethod::Post, HttpVersion::Http10, "/items/42?x=1", false);
	head.hasContentLength = true;
	head.contentLength = 5U;
	HttpExchange exchange = MakeExchange(head, "/items/42", socket, false);
	VHAL_CHECK(exchange.Method() == HttpRequestMethod::Post);
	VHAL_CHECK(exchange.Version() == HttpVersion::Http10);
	VHAL_CHECK(exchange.Target() == "/items/42?x=1");
	VHAL_CHECK(exchange.Path() == "/items/42");
	VHAL_CHECK(exchange.Query() == "x=1");
	VHAL_CHECK(exchange.Pattern() == "/items/{id}");
	VHAL_CHECK(exchange.HasBody());
	VHAL_CHECK(exchange.ContentLength() == 5U);
	VHAL_CHECK(&exchange.Socket() == &socket);

	HttpRequestHead emptyHead = MakeHead(HttpRequestMethod::Get, HttpVersion::Http11, "/items/42", true);
	HttpExchange emptyExchange = MakeExchange(emptyHead, "/items/42", socket, false);
	VHAL_CHECK(!emptyExchange.HasBody());
	VHAL_CHECK(emptyExchange.ContentLength() == 0U);
}


void ExchangeReceiveBodyPieces() {
	ReceivedBody.clear();
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	Callback::Function<void(std::span<const uint8>)> receiver = [](std::span<const uint8> piece) {
		for (uint8 byte : piece) {
			ReceivedBody.push_back(static_cast<char>(byte));
		}
	};
	exchange.ReceiveBody(receiver);
	exchange.DeliverBody(Bytes("ab"));
	exchange.DeliverBody(Bytes("cd"));
	VHAL_CHECK(ReceivedBody == "abcd");
}


void ExchangeReceiveBodyDroppedWithoutReceiver() {
	ReceivedBody.clear();
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	exchange.DeliverBody(Bytes("zz"));
	VHAL_CHECK(ReceivedBody.empty());
	VHAL_CHECK(socket.written.empty());
}

}


void ExchangeResponseStartedTracksBegin() {
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	VHAL_CHECK(!exchange.ResponseStarted());
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(exchange.ResponseStarted());
}


void ExchangeResponseCompleteIdleAndHeaders() {
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	VHAL_CHECK(!exchange.ResponseComplete());
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(!exchange.ResponseComplete());
}


// A 200 with the header block ended and no framing is not complete: its body length is unknown.
void ExchangeResponseCompleteEndHeadersWithoutFraming() {
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(exchange.EndHeaders() == ResultStatus::ok);
	VHAL_CHECK(!exchange.ResponseComplete());
}


void ExchangeResponseCompleteFixedBody() {
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(exchange.StartBody(3U) == ResultStatus::ok);
	VHAL_CHECK(!exchange.ResponseComplete());
	VHAL_CHECK(exchange.WriteBody(Bytes("ab")) == ResultStatus::ok);
	VHAL_CHECK(!exchange.ResponseComplete());
	VHAL_CHECK(exchange.WriteBody(Bytes("c")) == ResultStatus::ok);
	VHAL_CHECK(exchange.ResponseComplete());
}


void ExchangeResponseCompleteChunkedBody() {
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(exchange.StartChunked() == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes("ab")) == ResultStatus::ok);
	VHAL_CHECK(!exchange.ResponseComplete());
	VHAL_CHECK(exchange.FinishBody() == ResultStatus::ok);
	VHAL_CHECK(exchange.ResponseComplete());
}


// An HTTP/1.0 streamed body ends with the connection, so it is complete once FinishBody has written nothing more.
void ExchangeResponseCompleteHttp10Stream() {
	FakeSocket socket;
	HttpRequestHead head = MakeHead(HttpRequestMethod::Get, HttpVersion::Http10, "/items/42", true);
	HttpExchange exchange = MakeExchange(head, "/items/42", socket, false);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(exchange.StartChunked() == ResultStatus::ok);
	VHAL_CHECK(!exchange.ResponseComplete());
	VHAL_CHECK(exchange.FinishBody() == ResultStatus::ok);
	VHAL_CHECK(exchange.ResponseComplete());
}


// The statuses without a body are complete once the header block ends: 1xx other than 101, 204 and 304. 101 needs a takeover.
void ExchangeResponseCompleteNoBodyStatuses() {
	struct StatusCase {
		uint16 status;
		bool complete;
	};

	const StatusCase cases[] = {
		{ 100U, true },
		{ 200U, false },
		{ 201U, false },
		{ 204U, true },
		{ 304U, true },
		{ 404U, false },
	};

	for (const StatusCase &statusCase : cases) {
		FakeSocket socket;
		HttpExchange exchange = MakeGet(socket);
		VHAL_CHECK(exchange.Begin(statusCase.status) == ResultStatus::ok);
		VHAL_CHECK(exchange.EndHeaders() == ResultStatus::ok);
		VHAL_CHECK(exchange.ResponseComplete() == statusCase.complete);
	}
}


void ExchangeResponseCompleteSwitchingProtocols() {
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	VHAL_CHECK(exchange.Begin(101U) == ResultStatus::ok);
	VHAL_CHECK(exchange.EndHeaders() == ResultStatus::ok);
	VHAL_CHECK(!exchange.ResponseComplete());
	VHAL_CHECK(exchange.TakeOver() == ResultStatus::ok);
	VHAL_CHECK(exchange.ResponseComplete());
}


// A 101 whose takeover is refused is written but not complete: the server must close the connection.
void ExchangeResponseCompleteRefusedTakeOver() {
	FakeSocket socket;
	HttpRequestHead head = MakeHead(HttpRequestMethod::Get, HttpVersion::Http11, "/items/42", true);
	HttpExchange exchange = MakeExchange(head, "/items/42", socket, true);
	VHAL_CHECK(exchange.Begin(101U) == ResultStatus::ok);
	VHAL_CHECK(exchange.EndHeaders() == ResultStatus::ok);
	VHAL_CHECK(exchange.TakeOver() == ResultStatus::invalidData);
	VHAL_CHECK(!exchange.ResponseComplete());
}


// A HEAD response has no body, so it is complete once its header block ends, whatever length the headers announce.
void ExchangeResponseCompleteHeadHasNoBody() {
	HttpRequestHead head = MakeHead(HttpRequestMethod::Head, HttpVersion::Http11, "/items/42", true);

	FakeSocket fixedSocket;
	HttpExchange fixedExchange = MakeExchange(head, "/items/42", fixedSocket, false);
	VHAL_CHECK(fixedExchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(!fixedExchange.ResponseComplete());
	VHAL_CHECK(fixedExchange.StartBody(10U) == ResultStatus::ok);
	VHAL_CHECK(fixedExchange.ResponseComplete());

	FakeSocket chunkedSocket;
	HttpExchange chunkedExchange = MakeExchange(head, "/items/42", chunkedSocket, false);
	VHAL_CHECK(chunkedExchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(chunkedExchange.StartChunked() == ResultStatus::ok);
	VHAL_CHECK(chunkedExchange.ResponseComplete());

	FakeSocket noBodySocket;
	HttpExchange noBodyExchange = MakeExchange(head, "/items/42", noBodySocket, false);
	VHAL_CHECK(noBodyExchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(noBodyExchange.EndHeaders() == ResultStatus::ok);
	VHAL_CHECK(noBodyExchange.ResponseComplete());
}


void ExchangeResponseCompleteRespond() {
	FakeSocket socket;
	HttpExchange exchange = MakeGet(socket);
	VHAL_CHECK(exchange.Respond(200U, "ok") == ResultStatus::ok);
	VHAL_CHECK(exchange.ResponseComplete());
}


void NoopLaterStep(HttpExchange& exchange) {
	(void)exchange;
}


// RespondLater is refused after Begin, after a header block, after TakeOver, when it is called twice, and for an empty step. A refused
// call writes nothing and leaves the exchange without a deferred answer. Once it is accepted, a write of the handler is refused too.
void ExchangeLaterRefusals() {
	FakeSocket afterBegin;
	HttpExchange beginExchange = MakeGet(afterBegin);
	VHAL_CHECK(beginExchange.Begin(200U) == ResultStatus::ok);
	std::string writtenBegin = afterBegin.written;
	VHAL_CHECK(beginExchange.RespondLater(&NoopLaterStep) == ResultStatus::invalidParameter);
	VHAL_CHECK(afterBegin.written == writtenBegin);
	VHAL_CHECK(!beginExchange.LaterRequested());

	FakeSocket afterHeaders;
	HttpExchange headersExchange = MakeGet(afterHeaders);
	VHAL_CHECK(headersExchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(headersExchange.EndHeaders() == ResultStatus::ok);
	VHAL_CHECK(headersExchange.RespondLater(&NoopLaterStep) == ResultStatus::invalidParameter);
	VHAL_CHECK(!headersExchange.LaterRequested());

	FakeSocket afterTakeOver;
	HttpRequestHead upgradeHead = MakeHead(HttpRequestMethod::Get, HttpVersion::Http11, "/items/42", true);
	HttpExchange takeOverExchange = MakeExchange(upgradeHead, "/items/42", afterTakeOver, false);
	VHAL_CHECK(takeOverExchange.Begin(101U) == ResultStatus::ok);
	VHAL_CHECK(takeOverExchange.EndHeaders() == ResultStatus::ok);
	VHAL_CHECK(takeOverExchange.TakeOver() == ResultStatus::ok);
	VHAL_CHECK(takeOverExchange.RespondLater(&NoopLaterStep) == ResultStatus::invalidParameter);
	VHAL_CHECK(!takeOverExchange.LaterRequested());

	FakeSocket emptyStep;
	HttpExchange emptyExchange = MakeGet(emptyStep);
	VHAL_CHECK(emptyExchange.RespondLater(Callback::Function<void(HttpExchange&)>()) == ResultStatus::invalidParameter);
	VHAL_CHECK(!emptyExchange.LaterRequested());

	FakeSocket twice;
	HttpExchange twiceExchange = MakeGet(twice);
	VHAL_CHECK(twiceExchange.RespondLater(&NoopLaterStep) == ResultStatus::ok);
	VHAL_CHECK(twiceExchange.LaterRequested());
	VHAL_CHECK(twiceExchange.RespondLater(&NoopLaterStep) == ResultStatus::invalidParameter);
	VHAL_CHECK(twice.written.empty());

	// The handler may not write once it has asked for a later answer: Begin is refused and nothing is written.
	VHAL_CHECK(twiceExchange.Begin(200U) == ResultStatus::invalidParameter);
	VHAL_CHECK(twiceExchange.ResponseStarted() == false);
	VHAL_CHECK(twice.written.empty());
}


// A small answer with two headers and a body is one socket write, and its bytes are those of the unbuffered writer.
void GatherSmallAnswerIsOneWrite() {
	FakeSocket socket;
	std::array<uint8, 256> buffer{};
	HttpExchange exchange = MakeGathering(socket, buffer);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(exchange.AddHeader("Content-Type", "text/plain") == ResultStatus::ok);
	VHAL_CHECK(exchange.AddHeader("X-Unit", "one") == ResultStatus::ok);
	VHAL_CHECK(exchange.StartBody(2U) == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes("ok")) == ResultStatus::ok);
	VHAL_CHECK(exchange.FinishBody() == ResultStatus::ok);
	VHAL_CHECK_EQ(socket.writeSizes.size(), 1U);
	VHAL_CHECK_EQ(socket.written, "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nX-Unit: one\r\nContent-Length: 2\r\n\r\nok");
}


// The head of a HEAD answer is one write, and the body is not written.
void GatherHeadAnswerIsOneWrite() {
	FakeSocket socket;
	std::array<uint8, 256> buffer{};
	HttpRequestHead head = MakeHead(HttpRequestMethod::Head, HttpVersion::Http11, "/items/42", true);
	HttpExchange exchange = MakeExchange(head, "/items/42", socket, false, buffer);
	VHAL_CHECK(exchange.Respond(200U, "ok") == ResultStatus::ok);
	VHAL_CHECK_EQ(socket.writeSizes.size(), 1U);
	VHAL_CHECK_EQ(socket.written, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n");
}


// An answer with no body ends its header block in one write.
void GatherEndHeadersIsOneWrite() {
	FakeSocket socket;
	std::array<uint8, 256> buffer{};
	HttpExchange exchange = MakeGathering(socket, buffer);
	VHAL_CHECK(exchange.Begin(204U) == ResultStatus::ok);
	VHAL_CHECK(exchange.EndHeaders() == ResultStatus::ok);
	VHAL_CHECK_EQ(socket.writeSizes.size(), 1U);
	VHAL_CHECK_EQ(socket.written, "HTTP/1.1 204 No Content\r\n\r\n");
}


// Small chunk parts are gathered; a piece of the buffer's size or more is written on its own, from the caller's pointer; an empty piece
// writes nothing. The head with the first chunk is one write, the big piece is the second, and the rest is the third.
void GatherChunkedWithLargePiece() {
	FakeSocket socket;
	std::array<uint8, 256> buffer{};
	HttpExchange exchange = MakeGathering(socket, buffer);
	const std::string big(300U, 'x');
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(exchange.StartChunked() == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes("hello")) == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes("")) == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes(big)) == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes("end")) == ResultStatus::ok);
	VHAL_CHECK(exchange.FinishBody() == ResultStatus::ok);
	VHAL_CHECK_EQ(socket.writeSizes.size(), 3U);
	if (socket.writeSizes.size() == 3U) {
		VHAL_CHECK_EQ(socket.writeSizes[1], 300U);
		VHAL_CHECK(socket.writePointers[1] == reinterpret_cast<const uint8 *>(big.data()));
	}

	VHAL_CHECK_EQ(
		socket.written,
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n12c\r\n" + big + "\r\n3\r\nend\r\n0\r\n\r\n");
}


// With a 128-byte buffer and a 40-byte head, a body of 100 bytes in two pieces. The piece that ends exactly at the end of the buffer is
// copied and not written; the piece one byte short of it is copied as well; the piece one byte past it fills the buffer, which is written, and its
// last byte is gathered. The writes are the same each time: a whole buffer, then the rest.
void GatherPiecesAroundTheBufferEnd() {
	struct Split {
		std::size_t first;
		std::size_t writesAfterFirstPiece;
	};
	const Split splits[] = {
		{ 88U, 0U },
		{ 87U, 0U },
		{ 89U, 1U },
	};
	const std::string body(100U, 'b');
	const std::string_view bodyView(body);
	for (const Split& split : splits) {
		FakeSocket socket;
		std::array<uint8, 128> buffer{};
		HttpExchange exchange = MakeGathering(socket, buffer);
		VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
		VHAL_CHECK(exchange.StartBody(100U) == ResultStatus::ok);
		VHAL_CHECK(exchange.WriteBody(Bytes(bodyView.substr(0U, split.first))) == ResultStatus::ok);
		VHAL_CHECK_EQ(socket.writeSizes.size(), split.writesAfterFirstPiece);
		VHAL_CHECK(exchange.WriteBody(Bytes(bodyView.substr(split.first))) == ResultStatus::ok);
		VHAL_CHECK(exchange.FinishBody() == ResultStatus::ok);
		CheckWriteSizes(socket, { 128U, 12U });
		VHAL_CHECK_EQ(socket.written, "HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n" + body);
	}
}


// A body of 1000 bytes in pieces of 50, which do not divide the buffer of 128: every write but the last is the whole buffer, and the bytes keep
// their order.
void GatherSmallPiecesFillTheBuffer() {
	FakeSocket socket;
	std::array<uint8, 128> buffer{};
	HttpExchange exchange = MakeGathering(socket, buffer);
	std::string body;
	for (std::size_t index = 0U; index < 1000U; index++) {
		body.push_back(static_cast<char>('a' + index % 23U));
	}

	const std::string_view bodyView(body);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(exchange.StartBody(1000U) == ResultStatus::ok);
	for (std::size_t offset = 0U; offset < 1000U; offset += 50U) {
		VHAL_CHECK(exchange.WriteBody(Bytes(bodyView.substr(offset, 50U))) == ResultStatus::ok);
	}

	VHAL_CHECK(exchange.FinishBody() == ResultStatus::ok);
	const std::string expected = "HTTP/1.1 200 OK\r\nContent-Length: 1000\r\n\r\n" + body;
	VHAL_CHECK_EQ(socket.written, expected);
	VHAL_CHECK_EQ(socket.writeSizes.size(), expected.size() / 128U + 1U);
	for (std::size_t index = 0U; index + 1U < socket.writeSizes.size(); index++) {
		VHAL_CHECK_EQ(socket.writeSizes[index], 128U);
	}
}


// A one-byte buffer: every piece is at least as large as the buffer, so each is written on its own. The bytes are still the same.
void GatherOneByteBufferKeepsTheBytes() {
	FakeSocket socket;
	std::array<uint8, 1> buffer{};
	HttpExchange exchange = MakeGathering(socket, buffer);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(exchange.StartChunked() == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes("ab")) == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes("")) == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes("c")) == ResultStatus::ok);
	VHAL_CHECK(exchange.FinishBody() == ResultStatus::ok);
	VHAL_CHECK(exchange.ResponseComplete());
	VHAL_CHECK_EQ(socket.written, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nab\r\n1\r\nc\r\n0\r\n\r\n");
}


// Flush writes the gathered bytes at once. With nothing gathered it writes nothing and returns ok. A handler that streams in one call
// uses it between its pieces.
void GatherFlushWritesNow() {
	FakeSocket socket;
	std::array<uint8, 256> buffer{};
	HttpExchange exchange = MakeGathering(socket, buffer);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(exchange.StartChunked() == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes("hello")) == ResultStatus::ok);
	VHAL_CHECK_EQ(socket.writeSizes.size(), 0U);
	VHAL_CHECK(exchange.Flush() == ResultStatus::ok);
	VHAL_CHECK_EQ(socket.writeSizes.size(), 1U);
	VHAL_CHECK_EQ(socket.written, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n");

	VHAL_CHECK(exchange.Flush() == ResultStatus::ok);
	VHAL_CHECK_EQ(socket.writeSizes.size(), 1U);
	VHAL_CHECK(exchange.WriteBody(Bytes("world")) == ResultStatus::ok);
	VHAL_CHECK(exchange.FinishBody() == ResultStatus::ok);
	VHAL_CHECK_EQ(socket.writeSizes.size(), 2U);
	VHAL_CHECK_EQ(
		socket.written,
		"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n5\r\nworld\r\n0\r\n\r\n");
}


// The socket accepts writesAllowed writes and fails the next one. The call that meets the failure returns writeError, every later call
// returns it too, and no write reaches the socket after the failure.
void GatherFailureAtEachWrite() {
	const std::size_t allowedWrites[] = { 0U, 1U, 2U };
	const ResultStatus pieceStatus[] = { ResultStatus::writeError, ResultStatus::writeError, ResultStatus::ok };
	const std::string big(300U, 'x');
	for (std::size_t index = 0U; index < 3U; index++) {
		FakeSocket socket;
		socket.writesAllowed = allowedWrites[index];
		std::array<uint8, 256> buffer{};
		HttpExchange exchange = MakeGathering(socket, buffer);
		VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
		VHAL_CHECK(exchange.StartChunked() == ResultStatus::ok);
		VHAL_CHECK(exchange.WriteBody(Bytes("hello")) == ResultStatus::ok);
		VHAL_CHECK(exchange.WriteBody(Bytes(big)) == pieceStatus[index]);
		VHAL_CHECK(exchange.FinishBody() == ResultStatus::writeError);
		VHAL_CHECK(exchange.ResponseFailed());
		VHAL_CHECK_EQ(socket.writeSizes.size(), allowedWrites[index]);
		VHAL_CHECK(exchange.Flush() == ResultStatus::writeError);
		VHAL_CHECK_EQ(socket.writeSizes.size(), allowedWrites[index]);
	}
}


// The take-over flushes the 101 head before the socket changes its owner. A flush that fails is the take-over's error: it does not look
// like a success, and the exchange stays open.
void GatherTakeOverFlushesTheHead() {
	FakeSocket socket;
	std::array<uint8, 256> buffer{};
	HttpExchange exchange = MakeGathering(socket, buffer);
	VHAL_CHECK(exchange.Begin(101U) == ResultStatus::ok);
	VHAL_CHECK(exchange.AddHeader("Upgrade", "websocket") == ResultStatus::ok);
	VHAL_CHECK(exchange.AddHeader("Connection", "Upgrade") == ResultStatus::ok);
	VHAL_CHECK(exchange.EndHeaders() == ResultStatus::ok);
	VHAL_CHECK_EQ(socket.writeSizes.size(), 1U);
	VHAL_CHECK(exchange.TakeOver() == ResultStatus::ok);
	VHAL_CHECK(exchange.TakenOver());
	VHAL_CHECK(exchange.Flush() == ResultStatus::invalidData);
	VHAL_CHECK_EQ(socket.written, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n\r\n");
}


void GatherTakeOverReportsFailedHead() {
	FakeSocket socket;
	socket.writesAllowed = 0U;
	std::array<uint8, 256> buffer{};
	HttpExchange exchange = MakeGathering(socket, buffer);
	VHAL_CHECK(exchange.Begin(101U) == ResultStatus::ok);
	VHAL_CHECK(exchange.AddHeader("Upgrade", "websocket") == ResultStatus::ok);
	VHAL_CHECK(exchange.EndHeaders() == ResultStatus::writeError);
	VHAL_CHECK(exchange.TakeOver() == ResultStatus::writeError);
	VHAL_CHECK(!exchange.TakenOver());
	VHAL_CHECK(exchange.ResponseFailed());
	VHAL_CHECK(socket.writeSizes.empty());
}


// The deadline is taken at each flush. Bytes gathered at 1000 ms are written at 1060 ms with 40 ms left, and a flush at the deadline or
// after it fails with timeout and writes nothing.
void GatherDeadlineIsTakenAtTheFlush() {
	VhalSim::SetMs(1000U);
	FakeSocket socket;
	std::array<uint8, 256> buffer{};
	HttpExchange exchange = MakeGathering(socket, buffer);
	exchange.SetDeadline(1100U);
	VHAL_CHECK(exchange.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(exchange.StartChunked() == ResultStatus::ok);
	VHAL_CHECK(exchange.WriteBody(Bytes("ab")) == ResultStatus::ok);
	VHAL_CHECK_EQ(socket.writeSizes.size(), 0U);

	VhalSim::AdvanceMs(60U);
	VHAL_CHECK(exchange.Flush() == ResultStatus::ok);
	VHAL_CHECK_EQ(socket.writeSizes.size(), 1U);
	VHAL_CHECK_EQ(socket.writeTimeouts.back(), 40U);

	VhalSim::AdvanceMs(40U);
	std::array<uint8, 300> big{};
	VHAL_CHECK(exchange.WriteBody(std::span<const uint8>(big)) == ResultStatus::timeout);
	VHAL_CHECK(exchange.ResponseFailed());
	VHAL_CHECK_EQ(socket.writeSizes.size(), 1U);
}


// An answer that is left incomplete keeps its gathered bytes in the exchange, so the next exchange on the same buffer sends only its own.
void GatherIncompleteAnswerBytesAreNotSentByNextExchange() {
	FakeSocket socket;
	std::array<uint8, 256> buffer{};
	HttpExchange first = MakeGathering(socket, buffer);
	VHAL_CHECK(first.Begin(200U) == ResultStatus::ok);
	VHAL_CHECK(first.StartBody(10U) == ResultStatus::ok);
	VHAL_CHECK(first.WriteBody(Bytes("abcd")) == ResultStatus::ok);
	VHAL_CHECK(!first.ResponseComplete());
	VHAL_CHECK_EQ(socket.writeSizes.size(), 0U);

	HttpExchange second = MakeGathering(socket, buffer);
	VHAL_CHECK(second.Respond(200U, "ok") == ResultStatus::ok);
	VHAL_CHECK_EQ(socket.written, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
}


int main() {
	const struct TestCase {
		const char *name;
		void (*run)();
	} cases[] = {
		{ "http-exchange-keep-alive-bytes-11", ExchangeKeepAliveBytes11 },
		{ "http-exchange-keep-alive-header-10", ExchangeKeepAliveHeaderHttp10 },
		{ "http-exchange-respond-without-body", ExchangeRespondWithoutBody },
		{ "http-exchange-close-header", ExchangeCloseHeaderWhenNotKeepAlive },
		{ "http-exchange-chunked-bytes", ExchangeChunkedBytes },
		{ "http-exchange-chunked-connection-header", ExchangeChunkedConnectionHeader },
		{ "http-exchange-http10-stream-raw-body", ExchangeHttp10StreamWritesRawBody },
		{ "http-exchange-head-suppresses-body", ExchangeHeadSuppressesBody },
		{ "http-exchange-head-suppresses-chunked", ExchangeHeadSuppressesChunkedBody },
		{ "http-exchange-respond-span-and-text", ExchangeRespondSpanAndText },
		{ "http-exchange-deadline-remaining-per-write", ExchangeDeadlineSetsRemainingTimeForEachWrite },
		{ "http-exchange-deadline-passed-fails-write", ExchangeDeadlinePassedFailsWriteWithoutWriting },
		{ "http-exchange-deadline-across-tick-wrap", ExchangeDeadlineAcrossTickWrap },
		{ "http-exchange-deadline-behind-tick-passed", ExchangeDeadlineBehindTickIsPassed },
		{ "http-exchange-switching-protocols-take-over", ExchangeSwitchingProtocolsTakeOver },
		{ "http-exchange-end-headers-no-connection", ExchangeEndHeadersAddsNoConnectionHeader },
		{ "http-exchange-take-over-refused-pipelined", ExchangeTakeOverRefusedWithPipelinedBytes },
		{ "http-exchange-writes-refused-after-take-over", ExchangeWritesRefusedAfterTakeOver },
		{ "http-exchange-take-over-needs-end-headers", ExchangeTakeOverNeedsEndHeaders },
		{ "http-exchange-wrong-call-order", ExchangeWrongCallOrderWritesNothing },
		{ "http-exchange-wrong-length-refused", ExchangeWrongLengthRefused },
		{ "http-exchange-bad-header-name-or-value", ExchangeBadHeaderNameOrValue },
		{ "http-exchange-unknown-status-refused", ExchangeUnknownStatusRefused },
		{ "http-exchange-reason-phrases", ExchangeReasonPhrases },
		{ "http-exchange-parameters-and-integers", ExchangeParametersAndIntegers },
		{ "http-exchange-parameter-not-parsing", ExchangeParameterNotParsing },
		{ "http-exchange-query-values", ExchangeQueryValueCases },
		{ "http-exchange-kept-header-lookup", ExchangeKeptHeaderLookup },
		{ "http-exchange-request-accessors", ExchangeRequestAccessors },
		{ "http-exchange-receive-body-pieces", ExchangeReceiveBodyPieces },
		{ "http-exchange-receive-body-without-receiver", ExchangeReceiveBodyDroppedWithoutReceiver },
		{ "http-exchange-response-started", ExchangeResponseStartedTracksBegin },
		{ "http-exchange-response-complete-idle-and-headers", ExchangeResponseCompleteIdleAndHeaders },
		{ "http-exchange-response-complete-end-headers-no-framing", ExchangeResponseCompleteEndHeadersWithoutFraming },
		{ "http-exchange-response-complete-fixed-body", ExchangeResponseCompleteFixedBody },
		{ "http-exchange-response-complete-chunked-body", ExchangeResponseCompleteChunkedBody },
		{ "http-exchange-response-complete-http10-stream", ExchangeResponseCompleteHttp10Stream },
		{ "http-exchange-response-complete-no-body-statuses", ExchangeResponseCompleteNoBodyStatuses },
		{ "http-exchange-response-complete-switching-protocols", ExchangeResponseCompleteSwitchingProtocols },
		{ "http-exchange-response-complete-refused-take-over", ExchangeResponseCompleteRefusedTakeOver },
		{ "http-exchange-response-complete-head-has-no-body", ExchangeResponseCompleteHeadHasNoBody },
		{ "http-exchange-response-complete-respond", ExchangeResponseCompleteRespond },
		{ "http-exchange-later-refusals", ExchangeLaterRefusals },
		{ "http-exchange-gather-small-answer-one-write", GatherSmallAnswerIsOneWrite },
		{ "http-exchange-gather-head-answer-one-write", GatherHeadAnswerIsOneWrite },
		{ "http-exchange-gather-end-headers-one-write", GatherEndHeadersIsOneWrite },
		{ "http-exchange-gather-chunked-large-piece", GatherChunkedWithLargePiece },
		{ "http-exchange-gather-pieces-around-buffer-end", GatherPiecesAroundTheBufferEnd },
		{ "http-exchange-gather-small-pieces-fill-the-buffer", GatherSmallPiecesFillTheBuffer },
		{ "http-exchange-gather-one-byte-buffer", GatherOneByteBufferKeepsTheBytes },
		{ "http-exchange-gather-flush", GatherFlushWritesNow },
		{ "http-exchange-gather-failure-at-each-write", GatherFailureAtEachWrite },
		{ "http-exchange-gather-take-over-flushes-head", GatherTakeOverFlushesTheHead },
		{ "http-exchange-gather-take-over-failed-head", GatherTakeOverReportsFailedHead },
		{ "http-exchange-gather-deadline-at-flush", GatherDeadlineIsTakenAtTheFlush },
		{ "http-exchange-gather-incomplete-not-sent-next", GatherIncompleteAnswerBytesAreNotSentByNextExchange },
	};

	for (const TestCase &testCase : cases) {
		int before = VhalCheck::failCount;
		testCase.run();
		if (VhalCheck::failCount != before) {
			std::fprintf(stderr, "case failed: %s\n", testCase.name);
		}
	}

	return VhalCheck::Finish("TestHttpExchange");
}
