// expect: the same method and pattern are routed twice
#include <Protocols/Network/Http/HttpRoutes.h>

void Handle(HttpExchange&) {}

using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder()
		.Get("/a", &Handle)
		.Get("/a", &Handle);
}>;

static_assert(Routes::RouteCount == 2);
