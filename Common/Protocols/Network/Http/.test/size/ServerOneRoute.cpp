#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Protocols/Network/Http/HttpServer.h>
#include <string_view>


// The listener is declared and not defined, so the object holds only the code the server reaches. SizeMain.cpp defines it for the images.
extern SocketListenerAdapter& probeListener;


// The one route of the probe: GET / answers with a short body.
void ProbeStatus(HttpExchange& exchange) {
	exchange.Respond(200U, std::string_view("OK"));
}


using Routes = HttpRouteSet<+[] {
	return HttpRouteBuilder().Get("/", ProbeStatus);
}>;


using Server = HttpServer<Routes, 2U, 128U, 128U>;


Server probeServer(probeListener);


void ProbeRun() {
	probeServer.Process();
}
