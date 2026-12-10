// expect: a parameter name is used twice in one pattern
#include <Protocols/Network/Http/HttpRoutes.h>

void Handle(HttpExchange&) {}

using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder().Get("/a/{id}/{id}", &Handle);
}>;

static_assert(Routes::RouteCount == 1);
