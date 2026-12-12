#pragma once
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Protocols/Network/WebSocket/WebSocketHandshake.h>
#include <Protocols/Network/WebSocket/WebSocketServer.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <string_view>


// The request headers that the handshake reads. A route set with a WebSocket route keeps them, by KeepWebSocketHandshakeHeaders().
constexpr std::array<std::string_view, 5> WebSocketHandshakeHeaders = {
	"Upgrade",
	"Connection",
	"Sec-WebSocket-Key",
	"Sec-WebSocket-Version",
	"Sec-WebSocket-Protocol"
};


// The builder with the handshake headers kept. Keeping is per route set, not per route: the other routes of the set capture these headers
// too, so the capture limit of the server must hold them.
constexpr HttpRouteBuilder KeepWebSocketHandshakeHeaders(HttpRouteBuilder builder) {
	for (std::string_view name : WebSocketHandshakeHeaders) {
		builder = builder.Keep(name);
	}

	return builder;
}


// Writes a response with no body and the given status. The reason phrase is the caller's, for the statuses that the exchange's table lacks.
inline void WriteEmptyResponse(HttpExchange& exchange, uint16 status, std::string_view reason) {
	exchange.BeginWithReason(status, reason);
	exchange.StartBody(0U);
	exchange.FinishBody();
}


// The handler of a WebSocket route. Server is the WebSocketServer with static storage that holds the sessions, and the route set must keep the
// handshake headers. The upgrade is answered through the exchange, so the response deadline applies to it:
//   400 when the request is malformed or carries bytes after its head, with no 101;
//   426 with Sec-WebSocket-Version: 13 when the version is not 13;
//   503 when no session slot is free, with no 101;
//   101 otherwise. The socket is then taken over and becomes a session of Server, and its onOpen runs.
template <auto& Server>
void WebSocketUpgrade(HttpExchange& exchange) {
	WebSocketHandshake::Request request;
	request.method = exchange.Method() == HttpRequestMethod::Get ? "GET" : "HEAD";
	request.httpVersion = exchange.Version() == HttpVersion::Http10 ? "HTTP/1.0" : "HTTP/1.1";
	exchange.Header("Upgrade", request.upgrade);
	exchange.Header("Connection", request.connection);
	exchange.Header("Sec-WebSocket-Key", request.key);
	exchange.Header("Sec-WebSocket-Version", request.version);
	exchange.Header("Sec-WebSocket-Protocol", request.protocol);

	ResultStatus verdict = WebSocketHandshake::Validate(request);
	if (verdict == ResultStatus::notSupported) {
		exchange.BeginWithReason(426U, "Upgrade Required");
		exchange.AddHeader("Sec-WebSocket-Version", "13");
		exchange.StartBody(0U);
		exchange.FinishBody();
		return;
	}

	std::array<char, 28 + 1> acceptText{};
	if (verdict != ResultStatus::ok || WebSocketHandshake::AcceptValue(request, acceptText) != ResultStatus::ok
		|| !exchange.CanTakeOver()) {
		exchange.Respond(400U, std::string_view());
		return;
	}

	if (!Server.HasFreeSession()) {
		WriteEmptyResponse(exchange, 503U, "Service Unavailable");
		return;
	}

	std::string_view protocol = WebSocketHandshake::ChooseProtocol(request.protocol, Server.SupportedProtocols());
	exchange.Begin(101U);
	exchange.AddHeader("Upgrade", "websocket");
	exchange.AddHeader("Connection", "Upgrade");
	exchange.AddHeader("Sec-WebSocket-Accept", std::string_view(acceptText.data(), 28U));
	if (!protocol.empty()) {
		exchange.AddHeader("Sec-WebSocket-Protocol", protocol);
	}

	exchange.EndHeaders();
	if (exchange.TakeOver() != ResultStatus::ok) {
		return;
	}

	Result<WebSocketSessionId> adopted = Server.Adopt(exchange.Socket(), protocol);
	if (adopted.IsErr()) {
		exchange.Socket().Close();
	}
}
