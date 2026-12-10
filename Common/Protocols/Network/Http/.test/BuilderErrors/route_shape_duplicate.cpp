// expect: two routes with one method match the same paths
#include <Protocols/Network/Http/HttpRoutes.h>

void Handle(HttpExchange&) {}

using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder()
		.Get("/a/{x}", &Handle)
		.Get("/a/{y}", &Handle);
}>;

static_assert(Routes::RouteCount == 2);
