#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Protocols/Network/Http/HttpServer.h>
#include <Protocols/Network/WebSocket/WebSocketRoute.h>
#include <Protocols/Network/WebSocket/WebSocketServer.h>
#include <string_view>


// The listener is declared and not defined in the probe, as in ServerOneRoute.cpp. SizeMain.cpp defines it for the images.
extern SocketListenerAdapter& probeListener;


// The HTTP route of the probe: GET / answers with a short body.
void ProbeStatus(HttpExchange& exchange) {
	exchange.Respond(200U, std::string_view("OK"));
}


// The session pool of the probe, with two sessions and a 1 KiB message bound.
WebSocketServer<2U, 1024U> probeSessions;


// The routes of the probe: GET / and the WebSocket upgrade on GET /ws.
using Routes = HttpRouteSet<+[] {
	return KeepWebSocketHandshakeHeaders(HttpRouteBuilder()
		.Get("/", ProbeStatus)
		.Get("/ws", &WebSocketUpgrade<probeSessions>));
}>;


using Server = HttpServer<Routes, 2U, 128U, 128U>;


Server probeServer(probeListener);


void ProbeRun() {
	probeServer.Process();
	probeSessions.Process();
}
