#include <DemoWebSocketServer/DemoWebSocketServer.h>
#include <Adapter/Port/ESP32/Common/WiFiAdapterESP.h>
#include <Adapter/Port/ESP32/Common/SocketListenerAdapterESP.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Protocols/Network/Http/HttpServer.h>
#include <Protocols/Network/WebSocket/WebSocketRoute.h>
#include <Protocols/Network/WebSocket/WebSocketServer.h>
#include <array>
#include <cstring>
#include <span>
#include <string_view>
#include "sdkconfig.h"


namespace DemoWebSocketServer {
namespace {


// The socket pool holds the HTTP connections and the WebSocket sessions together: a session keeps its listener slot until its socket closes.
constexpr uint8 httpConnections = 3U;
constexpr uint8 webSocketSessions = 2U;
constexpr std::size_t webSocketMessageBytes = 8192U;
constexpr std::size_t httpLineBytes = 256U;
constexpr std::size_t httpCaptureBytes = 192U;
constexpr uint16 httpPort = 80U;
constexpr uint8 httpListenerBacklog = 2U;
constexpr uint8 accessPointChannel = 1U;
constexpr uint8 accessPointClients = 4U;
constexpr uint16 closeMessageTooLarge = 1009U;
constexpr uint32 haltDelayMs = 1000U;
constexpr uint32 pollDelayMs = 1U;
constexpr std::string_view broadcastPrefix = "broadcast:";
constexpr std::string_view helloBody = "hello";


// The Wi-Fi radio and the socket pool of the listener, which the HTTP server and the WebSocket sessions share.
AWifi wifi;
SocketListenerAdapterESP<httpConnections + webSocketSessions> listener;


// The WebSocket sessions. A send is not fragmented, so each message is collected in full in the buffer of its session, from its first piece
// to its last, before it is answered.
WebSocketServer<webSocketSessions, webSocketMessageBytes> sessions;
std::array<std::array<uint8, webSocketMessageBytes>, webSocketSessions> messages{};
std::array<std::size_t, webSocketSessions> messageLengths{};
std::array<bool, webSocketSessions> messageIsText{};
uint32 openSessions = 0U;


Console& Out() {
	return System::console;
}


void Halt(const char* step, ResultStatus status) {
	Out() << "error " << step << " " << static_cast<uint32>(status) << Console::endl;
	while (true) {
		System::DelayMs(haltDelayMs);
	}
}


// GET /hello answers 200 with the text "hello".
void Hello(HttpExchange& exchange) {
	exchange.Begin(200U);
	exchange.AddHeader("Content-Type", "text/plain");
	exchange.StartBody(helloBody.size());
	exchange.WriteBody(std::span<const uint8>(reinterpret_cast<const uint8*>(helloBody.data()), helloBody.size()));
	exchange.FinishBody();
}


void OnOpen(WebSocketSessionId id, std::string_view protocol) {
	(void)protocol;
	openSessions++;
	Out() << "session " << static_cast<uint32>(id.slot) << " open, sessions " << openSessions << Console::endl;
}


void OnClose(WebSocketSessionId id, uint16 code) {
	openSessions--;
	Out() << "session " << static_cast<uint32>(id.slot) << " close " << static_cast<uint32>(code) << ", sessions " << openSessions << Console::endl;
}


// Collects the pieces of a message in the buffer of its session. The last piece answers it: a text message that starts with "broadcast:" is
// sent without that prefix to every open session, and any other message is echoed to its session with its type.
void OnMessage(WebSocketSessionId id, std::span<const uint8> piece, bool text, bool first, bool last) {
	std::size_t slot = id.slot;
	if (first) {
		messageLengths[slot] = 0U;
		messageIsText[slot] = text;
	}

	std::size_t length = messageLengths[slot];
	if (piece.size() > webSocketMessageBytes - length) {
		sessions.Close(id, closeMessageTooLarge);
		return;
	}

	if (piece.size() > 0U) {
		std::memcpy(&messages[slot][length], piece.data(), piece.size());
	}

	length += piece.size();
	messageLengths[slot] = length;
	if (!last) {
		return;
	}

	std::span<const uint8> message(messages[slot].data(), length);
	if (!messageIsText[slot]) {
		sessions.SendBinary(id, message);
		return;
	}

	std::string_view payload(reinterpret_cast<const char*>(message.data()), message.size());
	if (payload.starts_with(broadcastPrefix)) {
		sessions.Broadcast(payload.substr(broadcastPrefix.size()));
		return;
	}

	sessions.SendText(id, payload);
}


using Routes = HttpRouteSet<+[]() {
	return KeepWebSocketHandshakeHeaders(HttpRouteBuilder()
		.Get("/hello", &Hello)
		.Get("/ws", &WebSocketUpgrade<sessions>));
}>;


HttpServer<Routes, httpConnections, httpLineBytes, httpCaptureBytes> server(listener);


}


void Run() {
	// The console goes to UART0, which the blink task sets up when this demo is off.
	Bsp::consoleSerial.SetParameters({
		.baudRate = 115200
	});
	System::SetWriteHandler([](const char* text, size_t length) {
		Bsp::consoleSerial.WriteArray(reinterpret_cast<const uint8*>(text), static_cast<uint32>(length));
	});
	Out() << "WebSocket server demo" << Console::endl;

	sessions.onOpen = &OnOpen;
	sessions.onMessage = &OnMessage;
	sessions.onClose = &OnClose;

	ResultStatus status = wifi.SetParameters({});
	if (status != ResultStatus::ok) {
		Halt("wifi", status);
	}

	status = wifi.StartAccessPoint({
		.ssid = CONFIG_VHAL_DEMO_WIFI_SSID,
		.password = CONFIG_VHAL_DEMO_WIFI_PASSWORD,
		.channel = accessPointChannel,
		.maxClients = accessPointClients
	});
	if (status != ResultStatus::ok) {
		Halt("access point", status);
	}

	status = listener.SetParameters({
		.port = httpPort,
		.backlog = httpListenerBacklog
	});
	if (status != ResultStatus::ok) {
		Halt("listener", status);
	}

	Out() << "access point " << CONFIG_VHAL_DEMO_WIFI_SSID << " up, listening on port " << static_cast<uint32>(httpPort) << Console::endl;

	while (true) {
		bool served = server.Process();
		if (!sessions.Process() && !served) {
			System::DelayMs(pollDelayMs);
		}
	}
}
}
