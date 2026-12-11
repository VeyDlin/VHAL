// expect: too many routes for one builder
#include <Protocols/Network/Http/HttpRoutes.h>
#include <string_view>

void Handle(HttpExchange&) {}

using Routes = HttpRouteSet<+[]() {
	constexpr std::string_view patterns[] = {
		"/r00", "/r01", "/r02", "/r03", "/r04", "/r05", "/r06", "/r07", "/r08", "/r09", "/r10",
		"/r11", "/r12", "/r13", "/r14", "/r15", "/r16", "/r17", "/r18", "/r19", "/r20", "/r21",
		"/r22", "/r23", "/r24", "/r25", "/r26", "/r27", "/r28", "/r29", "/r30", "/r31", "/r32",
	};
	HttpRouteBuilder builder;
	for (std::string_view pattern : patterns) {
		builder = builder.Get(pattern, &Handle);
	}

	return builder;
}>;

static_assert(Routes::RouteCount == 33);
