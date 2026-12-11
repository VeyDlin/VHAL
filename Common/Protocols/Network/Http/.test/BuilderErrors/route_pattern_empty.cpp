// expect: a pattern is empty
#include <Protocols/Network/Http/HttpRoutes.h>

void Handle(HttpExchange&) {}

using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder().Get("", &Handle);
}>;

static_assert(Routes::RouteCount == 1);
