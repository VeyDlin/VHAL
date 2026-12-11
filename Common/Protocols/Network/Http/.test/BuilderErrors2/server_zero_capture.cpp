// expect: HttpServer needs a capture limit above zero
#include <Protocols/Network/Http/HttpServer.h>

void Handle(HttpExchange&) {}

using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder().Get("/a", &Handle);
}>;

using Server = HttpServer<Routes, 4, 64U, 0U>;

static_assert(sizeof(Server) > 0);
