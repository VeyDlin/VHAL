// expect: too many kept headers for one builder
#include <Protocols/Network/Http/HttpRoutes.h>

void Handle(HttpExchange&) {}

using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder()
		.Keep("X-A")
		.Keep("X-B")
		.Keep("X-C")
		.Keep("X-D")
		.Keep("X-E")
		.Keep("X-F")
		.Keep("X-G")
		.Keep("X-H")
		.Keep("X-I")
		.Get("/a", &Handle);
}>;

static_assert(Routes::RouteCount == 1);
