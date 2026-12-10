// The server's answer to an opening handshake (RFC 6455 4.2): the 101 response with its accept key, the 400 and 426 refusals, the
// subprotocol choice, and the write failure. The request is a plain struct of strings, as the HTTP server would hand it over.
#include "ScriptedSocket.h"
#include <VhalCheck.h>
#include <Protocols/Network/WebSocket/WebSocketHandshake.h>
#include <array>
#include <string>
#include <string_view>


static const std::string kSwitching =
	"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n\r\n";

static const std::string kBadRequest = "HTTP/1.1 400 Bad Request\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";

static const std::string kUpgradeRequired =
	"HTTP/1.1 426 Upgrade Required\r\nSec-WebSocket-Version: 13\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";


// The request of RFC 6455 1.2 and 4.1, which the RFC's own accept value answers.
static WebSocketHandshake::Request ValidRequest() {
	WebSocketHandshake::Request request;
	request.method = "GET";
	request.httpVersion = "HTTP/1.1";
	request.upgrade = "websocket";
	request.connection = "Upgrade";
	request.version = "13";
	request.key = "dGhlIHNhbXBsZSBub25jZQ==";
	return request;
}


static std::string Written(const ScriptedSocket& socket) {
	return std::string(socket.written.begin(), socket.written.end());
}


// Runs Answer with no subprotocols and checks the status and the bytes written.
static void ExpectAnswer(const WebSocketHandshake::Request& request, ResultStatus expectedStatus, const std::string& expectedBytes) {
	ScriptedSocket socket;
	std::string_view selected = "unset";
	ResultStatus status = WebSocketHandshake::Answer(socket, request, std::span<const std::string_view>(), selected);
	VHAL_CHECK_EQ(status, expectedStatus);
	VHAL_CHECK(Written(socket) == expectedBytes);
	VHAL_CHECK(selected.empty());
}


// RFC 6455 4.2.2: the accept key of the RFC's example key.
static void AnswersTheRfcExampleWith101AndItsAcceptKey() {
	ExpectAnswer(ValidRequest(), ResultStatus::ok, kSwitching);
}


static void AcceptsTheHeaderValuesCaseInsensitivelyAndAListOfTokens() {
	WebSocketHandshake::Request request = ValidRequest();
	request.upgrade = "WebSocket";
	request.connection = "keep-alive, Upgrade";
	ExpectAnswer(request, ResultStatus::ok, kSwitching);
}


// Subprotocols: the first name the client offers that the server supports is answered; no match is answered without a header.
static void ChoosesTheFirstOfferedSubprotocolTheServerSupports() {
	const std::array<std::string_view, 2> supported = { "superchat", "chat" };
	WebSocketHandshake::Request request = ValidRequest();
	request.protocol = "v2.chat, chat, superchat";

	ScriptedSocket socket;
	std::string_view selected;
	ResultStatus status = WebSocketHandshake::Answer(socket, request, supported, selected);
	VHAL_CHECK_EQ(status, ResultStatus::ok);
	VHAL_CHECK(selected == "chat");
	std::string expected = kSwitching;
	expected.insert(expected.size() - 2, "Sec-WebSocket-Protocol: chat\r\n");
	VHAL_CHECK(Written(socket) == expected);
}


static void AnswersWithoutAProtocolWhenNoneIsSupported() {
	const std::array<std::string_view, 1> supported = { "superchat" };
	WebSocketHandshake::Request request = ValidRequest();
	request.protocol = "chat";

	ScriptedSocket socket;
	std::string_view selected = "unset";
	ResultStatus status = WebSocketHandshake::Answer(socket, request, supported, selected);
	VHAL_CHECK_EQ(status, ResultStatus::ok);
	VHAL_CHECK(selected.empty());
	VHAL_CHECK(Written(socket) == kSwitching);
}


// Malformed requests get 400 and nothing else (RFC 6455 4.2.1 and 4.4).
static void RefusesMalformedRequestsWith400() {
	WebSocketHandshake::Request method = ValidRequest();
	method.method = "POST";
	ExpectAnswer(method, ResultStatus::invalidData, kBadRequest);

	WebSocketHandshake::Request oldVersion = ValidRequest();
	oldVersion.httpVersion = "HTTP/1.0";
	ExpectAnswer(oldVersion, ResultStatus::invalidData, kBadRequest);

	WebSocketHandshake::Request noUpgrade = ValidRequest();
	noUpgrade.upgrade = "h2c";
	ExpectAnswer(noUpgrade, ResultStatus::invalidData, kBadRequest);

	WebSocketHandshake::Request noConnection = ValidRequest();
	noConnection.connection = "keep-alive";
	ExpectAnswer(noConnection, ResultStatus::invalidData, kBadRequest);

	WebSocketHandshake::Request noKey = ValidRequest();
	noKey.key = std::string_view();
	ExpectAnswer(noKey, ResultStatus::invalidData, kBadRequest);

	WebSocketHandshake::Request noVersion = ValidRequest();
	noVersion.version = std::string_view();
	ExpectAnswer(noVersion, ResultStatus::invalidData, kBadRequest);
}


// A key must be the Base64 of 16 bytes: 24 characters that decode to 16 bytes. "AQIDBA==" decodes to 4 bytes.
static void RefusesAKeyThatIsNotSixteenBytes() {
	WebSocketHandshake::Request shortKey = ValidRequest();
	shortKey.key = "AQIDBA==";
	ExpectAnswer(shortKey, ResultStatus::invalidData, kBadRequest);

	WebSocketHandshake::Request notBase64 = ValidRequest();
	notBase64.key = "dGhlIHNhbXBsZSBub25jZQ=!";
	ExpectAnswer(notBase64, ResultStatus::invalidData, kBadRequest);
}


// RFC 6455 4.4: a version other than 13 is answered with 426 and the versions this server speaks.
static void RefusesAnotherVersionWith426() {
	WebSocketHandshake::Request version8 = ValidRequest();
	version8.version = "8";
	ExpectAnswer(version8, ResultStatus::notSupported, kUpgradeRequired);
}


static void ValidateReportsTheSameVerdictWithoutWriting() {
	ScriptedSocket socket;
	VHAL_CHECK_EQ(WebSocketHandshake::Validate(ValidRequest()), ResultStatus::ok);

	WebSocketHandshake::Request version8 = ValidRequest();
	version8.version = "8";
	VHAL_CHECK_EQ(WebSocketHandshake::Validate(version8), ResultStatus::notSupported);

	WebSocketHandshake::Request method = ValidRequest();
	method.method = "PUT";
	VHAL_CHECK_EQ(WebSocketHandshake::Validate(method), ResultStatus::invalidData);
	VHAL_CHECK(socket.written.empty());
}


// A failed write is reported as the socket's error, and the answer is not written twice.
static void ReportsAWriteFailure() {
	ScriptedSocket socket;
	socket.failWriteCall = 1;
	std::string_view selected;
	ResultStatus status = WebSocketHandshake::Answer(socket, ValidRequest(), std::span<const std::string_view>(), selected);
	VHAL_CHECK_EQ(status, ResultStatus::writeError);
	VHAL_CHECK_EQ(socket.writeCalls, 1);
}


int main() {
	AnswersTheRfcExampleWith101AndItsAcceptKey();
	AcceptsTheHeaderValuesCaseInsensitivelyAndAListOfTokens();
	ChoosesTheFirstOfferedSubprotocolTheServerSupports();
	AnswersWithoutAProtocolWhenNoneIsSupported();
	RefusesMalformedRequestsWith400();
	RefusesAKeyThatIsNotSixteenBytes();
	RefusesAnotherVersionWith426();
	ValidateReportsTheSameVerdictWithoutWriting();
	ReportsAWriteFailure();
	return VhalCheck::Finish("TestHandshake");
}
