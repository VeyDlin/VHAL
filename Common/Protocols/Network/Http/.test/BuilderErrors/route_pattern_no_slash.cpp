// expect: a pattern does not start with a slash
#include <Protocols/Network/Http/HttpRoutes.h>

void Handle(HttpExchange&) {}

using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder().Get("docs", &Handle);
}>;

static_assert(Routes::RouteCount == 1);
