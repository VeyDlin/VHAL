// expect: HttpServer needs at least one connection slot
#include <Protocols/Network/Http/HttpServer.h>

void Handle(HttpExchange&) {}

using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder().Get("/a", &Handle);
}>;

using Server = HttpServer<Routes, 0, 64U, 64U>;

static_assert(sizeof(Server) > 0);
