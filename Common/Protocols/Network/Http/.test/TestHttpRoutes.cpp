// Unit tests for HttpRoutes: the builder, the compile-time route trie, the matching rules and HttpRouteParameter. The refusals of
// the builder are compile-fail snippets in BuilderErrors, one for each message.
#include <VhalCheck.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <cstdio>
#include <span>
#include <string_view>


namespace {

// Each handler stores its own mark. The marks make the handlers different functions with different addresses.
int handlerMark = 0;


template <int Mark>
void HandlerOf(HttpExchange&) {
	handlerMark = Mark;
}


// Route sets, each one a captureless lambda with its routes. The handler numbers are the marks above.
using MethodRoutes = HttpRouteSet<+[]() {
	return HttpRouteBuilder()
		.Get("/status", &HandlerOf<1>)
		.Post("/status", &HandlerOf<2>)
		.Put("/status", &HandlerOf<3>)
		.Delete("/status", &HandlerOf<4>)
		.Options("/status", &HandlerOf<5>);
}>;

using ParameterRoutes = HttpRouteSet<+[]() {
	return HttpRouteBuilder().Get("/devices/{id}", &HandlerOf<10>);
}>;

using StaticBeatsRoutes = HttpRouteSet<+[]() {
	return HttpRouteBuilder()
		.Get("/a/new", &HandlerOf<20>)
		.Get("/a/{name}", &HandlerOf<21>);
}>;

using MiddleRoutes = HttpRouteSet<+[]() {
	return HttpRouteBuilder().Get("/a/{id}/x", &HandlerOf<12>);
}>;

using BacktrackRoutes = HttpRouteSet<+[]() {
	return HttpRouteBuilder()
		.Get("/a/{name}/x", &HandlerOf<22>)
		.Get("/a/new/y", &HandlerOf<23>);
}>;

using HeadRoutes = HttpRouteSet<+[]() {
	return HttpRouteBuilder()
		.Get("/a", &HandlerOf<30>)
		.Get("/b", &HandlerOf<31>)
		.Head("/b", &HandlerOf<32>);
}>;

using AllowRoutes = HttpRouteSet<+[]() {
	return HttpRouteBuilder()
		.Get("/a/new", &HandlerOf<40>)
		.Post("/a/{name}", &HandlerOf<41>)
		.Post("/only", &HandlerOf<42>);
}>;

using TrailingRoutes = HttpRouteSet<+[]() {
	return HttpRouteBuilder()
		.Get("/docs", &HandlerOf<50>)
		.Get("/docs/", &HandlerOf<51>);
}>;

using NoSlashRoutes = HttpRouteSet<+[]() {
	return HttpRouteBuilder().Get("/docs", &HandlerOf<52>);
}>;

using KeepRoutes = HttpRouteSet<+[]() {
	return HttpRouteBuilder()
		.Keep("X-Token")
		.Get("/a", &HandlerOf<60>)
		.Keep("X-Empty")
		.Keep("x-token");
}>;

using EmptyRoutes = HttpRouteSet<+[]() {
	return HttpRouteBuilder();
}>;


// The same sets as constant objects, for the compile-time checks.
constexpr MethodRoutes methodRoutes{};
constexpr ParameterRoutes parameterRoutes{};
constexpr StaticBeatsRoutes staticBeatsRoutes{};
constexpr BacktrackRoutes backtrackRoutes{};
constexpr HeadRoutes headRoutes{};
constexpr AllowRoutes allowRoutes{};


// The match of a route set for a method and a path is found, with this pattern and this handler.
template <typename Routes>
void CheckFound(HttpRequestMethod method, std::string_view path, std::string_view pattern, HttpHandler handler) {
	HttpRouteMatch match = Routes::Match(method, path);
	VHAL_CHECK_EQ(match.status, HttpMatchStatus::found);
	VHAL_CHECK_EQ(match.pattern, pattern);
	VHAL_CHECK(match.handler == handler);
}


// The match of a route set for a method and a path has this status.
template <typename Routes>
void CheckStatus(HttpRequestMethod method, std::string_view path, HttpMatchStatus status) {
	HttpRouteMatch match = Routes::Match(method, path);
	VHAL_CHECK_EQ(match.status, status);
}


// (a) A literal path is found for each method, and the route found is the one of that method.
void StaticRoutePerMethod() {
	CheckFound<MethodRoutes>(HttpRequestMethod::Get, "/status", "/status", &HandlerOf<1>);
	CheckFound<MethodRoutes>(HttpRequestMethod::Post, "/status", "/status", &HandlerOf<2>);
	CheckFound<MethodRoutes>(HttpRequestMethod::Put, "/status", "/status", &HandlerOf<3>);
	CheckFound<MethodRoutes>(HttpRequestMethod::Delete, "/status", "/status", &HandlerOf<4>);
	CheckFound<MethodRoutes>(HttpRequestMethod::Options, "/status", "/status", &HandlerOf<5>);
	CheckStatus<MethodRoutes>(HttpRequestMethod::Get, "/statu", HttpMatchStatus::notFound);
}


// (b) A parameter is one non-empty segment.
void ParameterIsOneNonEmptySegment() {
	CheckFound<ParameterRoutes>(HttpRequestMethod::Get, "/devices/42", "/devices/{id}", &HandlerOf<10>);
	CheckStatus<ParameterRoutes>(HttpRequestMethod::Get, "/devices/", HttpMatchStatus::notFound);
	CheckStatus<ParameterRoutes>(HttpRequestMethod::Get, "/devices/42/x", HttpMatchStatus::notFound);
	CheckStatus<ParameterRoutes>(HttpRequestMethod::Get, "/devices", HttpMatchStatus::notFound);

	// An empty segment in the middle of a pattern is not a parameter either.
	CheckFound<MiddleRoutes>(HttpRequestMethod::Get, "/a/1/x", "/a/{id}/x", &HandlerOf<12>);
	CheckStatus<MiddleRoutes>(HttpRequestMethod::Get, "/a//x", HttpMatchStatus::notFound);
	CheckStatus<MiddleRoutes>(HttpRequestMethod::Get, "/a/x", HttpMatchStatus::notFound);
}


// (c) A static child is preferred to the parameter, and a failed static walk falls back to the parameter.
void StaticBeatsParameterWithBacktracking() {
	CheckFound<StaticBeatsRoutes>(HttpRequestMethod::Get, "/a/new", "/a/new", &HandlerOf<20>);
	CheckFound<StaticBeatsRoutes>(HttpRequestMethod::Get, "/a/newt", "/a/{name}", &HandlerOf<21>);
	CheckFound<StaticBeatsRoutes>(HttpRequestMethod::Get, "/a/n", "/a/{name}", &HandlerOf<21>);
	CheckStatus<StaticBeatsRoutes>(HttpRequestMethod::Get, "/a/", HttpMatchStatus::notFound);

	// The static walk "/a/new/" fails at 'x', and the parameter route is found after going back to the segment start.
	CheckFound<BacktrackRoutes>(HttpRequestMethod::Get, "/a/new/x", "/a/{name}/x", &HandlerOf<22>);
	CheckFound<BacktrackRoutes>(HttpRequestMethod::Get, "/a/new/y", "/a/new/y", &HandlerOf<23>);
	CheckStatus<BacktrackRoutes>(HttpRequestMethod::Get, "/a/newz/y", HttpMatchStatus::notFound);
}


// (d) A HEAD request takes the HEAD route of its path, or else the GET route of the same path.
void HeadFallsBackToGet() {
	CheckFound<HeadRoutes>(HttpRequestMethod::Head, "/a", "/a", &HandlerOf<30>);
	CheckFound<HeadRoutes>(HttpRequestMethod::Head, "/b", "/b", &HandlerOf<32>);
	CheckFound<HeadRoutes>(HttpRequestMethod::Get, "/b", "/b", &HandlerOf<31>);
	CheckStatus<HeadRoutes>(HttpRequestMethod::Head, "/c", HttpMatchStatus::notFound);
}


// (e) A path that matches with another method is 405, and Allow lists the methods of every matching pattern.
void MethodNotAllowedCarriesAllow() {
	const uint8 getHeadPost = static_cast<uint8>(HttpMethodBit(HttpRequestMethod::Get) | HttpMethodBit(HttpRequestMethod::Head) |
		HttpMethodBit(HttpRequestMethod::Post));
	HttpRouteMatch match = AllowRoutes::Match(HttpRequestMethod::Delete, "/a/new");
	VHAL_CHECK_EQ(match.status, HttpMatchStatus::methodNotAllowed);
	VHAL_CHECK_EQ(match.allowMask, getHeadPost);

	const uint8 postOnly = HttpMethodBit(HttpRequestMethod::Post);
	match = AllowRoutes::Match(HttpRequestMethod::Get, "/only");
	VHAL_CHECK_EQ(match.status, HttpMatchStatus::methodNotAllowed);
	VHAL_CHECK_EQ(match.allowMask, postOnly);
	CheckStatus<AllowRoutes>(HttpRequestMethod::Head, "/only", HttpMatchStatus::methodNotAllowed);
}


// (f) A path that no pattern matches is 404, whatever the method.
void NoMatchingPatternIsNotFound() {
	CheckStatus<AllowRoutes>(HttpRequestMethod::Get, "/nothing", HttpMatchStatus::notFound);
	CheckStatus<AllowRoutes>(HttpRequestMethod::Delete, "/nothing", HttpMatchStatus::notFound);
	CheckStatus<AllowRoutes>(HttpRequestMethod::Get, "", HttpMatchStatus::notFound);
	CheckStatus<AllowRoutes>(HttpRequestMethod::Get, "/only/x", HttpMatchStatus::notFound);
}


// (g) A trailing slash is part of the path: "/docs" and "/docs/" are different patterns.
void TrailingSlashIsSignificant() {
	CheckFound<TrailingRoutes>(HttpRequestMethod::Get, "/docs", "/docs", &HandlerOf<50>);
	CheckFound<TrailingRoutes>(HttpRequestMethod::Get, "/docs/", "/docs/", &HandlerOf<51>);
	CheckStatus<TrailingRoutes>(HttpRequestMethod::Get, "/docs//", HttpMatchStatus::notFound);
	CheckStatus<NoSlashRoutes>(HttpRequestMethod::Get, "/docs/", HttpMatchStatus::notFound);
}


// (h) HttpRouteParameter returns the value of a named parameter as a view into the path.
void ParameterValueViewsThePath() {
	constexpr std::string_view pattern = "/users/{user}/files/{file}";
	const std::string_view path = "/users/ann/files/notes.txt";
	std::string_view value;

	VHAL_CHECK(HttpRouteParameter(pattern, path, "user", value));
	VHAL_CHECK_EQ(value, "ann");
	VHAL_CHECK(value.data() == path.data() + 7U);

	VHAL_CHECK(HttpRouteParameter(pattern, path, "file", value));
	VHAL_CHECK_EQ(value, "notes.txt");
	VHAL_CHECK(value.data() == path.data() + 17U);

	VHAL_CHECK(!HttpRouteParameter(pattern, path, "other", value));
	VHAL_CHECK(!HttpRouteParameter("/users/{user}", "/users/", "user", value));
	VHAL_CHECK(!HttpRouteParameter(pattern, "/users/ann/docs/notes.txt", "file", value));
}


// (i) KeptHeaders reports the names given to Keep, once each and in order. Keep adds no route.
void KeptHeadersAreTheKeptNames() {
	std::span<const std::string_view> kept = KeepRoutes::KeptHeaders();
	VHAL_CHECK_EQ(kept.size(), 2U);
	VHAL_CHECK_EQ(kept[0], "X-Token");
	VHAL_CHECK_EQ(kept[1], "X-Empty");
	VHAL_CHECK_EQ(KeepRoutes::RouteCount, 1U);
	CheckFound<KeepRoutes>(HttpRequestMethod::Get, "/a", "/a", &HandlerOf<60>);

	VHAL_CHECK_EQ(EmptyRoutes::KeptHeaders().size(), 0U);
	VHAL_CHECK_EQ(EmptyRoutes::RouteCount, 0U);
	CheckStatus<EmptyRoutes>(HttpRequestMethod::Get, "/", HttpMatchStatus::notFound);
}


// The compile-time checks: the trie is built in constant expressions, and Match gives the same results as at run time.
static_assert(MethodRoutes::RouteCount == 5U);
static_assert(methodRoutes.Match(HttpRequestMethod::Put, "/status").status == HttpMatchStatus::found);
static_assert(methodRoutes.Match(HttpRequestMethod::Put, "/status").handler == &HandlerOf<3>);
static_assert(methodRoutes.Match(HttpRequestMethod::Get, "/nothing").status == HttpMatchStatus::notFound);
static_assert(parameterRoutes.Match(HttpRequestMethod::Get, "/devices/42").pattern == "/devices/{id}");
static_assert(parameterRoutes.Match(HttpRequestMethod::Get, "/devices/").status == HttpMatchStatus::notFound);
static_assert(staticBeatsRoutes.Match(HttpRequestMethod::Get, "/a/new").pattern == "/a/new");
static_assert(staticBeatsRoutes.Match(HttpRequestMethod::Get, "/a/newt").pattern == "/a/{name}");
static_assert(backtrackRoutes.Match(HttpRequestMethod::Get, "/a/new/x").handler == &HandlerOf<22>);
static_assert(headRoutes.Match(HttpRequestMethod::Head, "/b").handler == &HandlerOf<32>);
static_assert(headRoutes.Match(HttpRequestMethod::Head, "/a").handler == &HandlerOf<30>);
static_assert(allowRoutes.Match(HttpRequestMethod::Delete, "/a/new").allowMask == static_cast<uint8>(
	HttpMethodBit(HttpRequestMethod::Get) | HttpMethodBit(HttpRequestMethod::Head) | HttpMethodBit(HttpRequestMethod::Post)));


// The compile-time checks of the builder's own logic: a builder value is a constant, and its copies are immutable.
constexpr HttpRouteBuilder baseBuilder = HttpRouteBuilder().Get("/a", &HandlerOf<70>);
constexpr HttpRouteBuilder extendedBuilder = baseBuilder.Post("/a", &HandlerOf<71>);
static_assert(baseBuilder.RouteCount() == 1U);
static_assert(extendedBuilder.RouteCount() == 2U);
static_assert(extendedBuilder.MaximumNodeCount() == 1U + 2U + 2U);

}


int main() {
	const struct TestCase {
		const char *name;
		void (*run)();
	} cases[] = {
		{ "http-routes-static-per-method", StaticRoutePerMethod },
		{ "http-routes-parameter-segment", ParameterIsOneNonEmptySegment },
		{ "http-routes-static-beats-parameter", StaticBeatsParameterWithBacktracking },
		{ "http-routes-head-falls-back-to-get", HeadFallsBackToGet },
		{ "http-routes-method-not-allowed", MethodNotAllowedCarriesAllow },
		{ "http-routes-not-found", NoMatchingPatternIsNotFound },
		{ "http-routes-trailing-slash", TrailingSlashIsSignificant },
		{ "http-routes-parameter-value", ParameterValueViewsThePath },
		{ "http-routes-kept-headers", KeptHeadersAreTheKeptNames },
	};

	for (const TestCase &testCase : cases) {
		int before = VhalCheck::failCount;
		testCase.run();
		if (VhalCheck::failCount != before) {
			std::fprintf(stderr, "case failed: %s\n", testCase.name);
		}
	}

	return VhalCheck::Finish("TestHttpRoutes");
}
