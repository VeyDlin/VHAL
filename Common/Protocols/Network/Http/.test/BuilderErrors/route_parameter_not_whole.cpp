// expect: a parameter must be a whole segment
#include <Protocols/Network/Http/HttpRoutes.h>

void Handle(HttpExchange&) {}

using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder().Get("/a/{id}b", &Handle);
}>;

static_assert(Routes::RouteCount == 1);
