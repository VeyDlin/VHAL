// expect: HttpServer needs a line limit above zero
#include <Protocols/Network/Http/HttpServer.h>

void Handle(HttpExchange&) {}

using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder().Get("/a", &Handle);
}>;

using Server = HttpServer<Routes, 4, 0U, 64U>;

static_assert(sizeof(Server) > 0);
