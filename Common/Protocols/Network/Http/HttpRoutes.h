#pragma once
#include <Protocols/Network/Http/HttpRequestParser.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>


// The routes of the HTTP server. A route is a method, a path pattern and a handler. A pattern is an absolute path in which a segment
// {name} is a parameter. HttpRouteSet<Build> takes the routes from a captureless lambda that returns an HttpRouteBuilder, builds the
// route trie at compile time, and matches requests against it without heap or exceptions.
//
// Pattern rules: the pattern starts with a slash. Its segments are split by slashes; a segment {name} is a parameter that matches one
// non-empty segment of the path, and every other character is literal and case-sensitive. A parameter is a whole segment, and its
// name is unique within the pattern. The trailing slash is part of the pattern: "/docs" and "/docs/" are different patterns.


class HttpExchange;
using HttpHandler = void (*)(HttpExchange& exchange);


// The number of methods a route can accept. It equals the number of values of HttpRequestMethod.
constexpr std::size_t HttpRouteMethodCount = 6U;

// The index that means no route in a node.
constexpr uint16 HttpNoRoute = 0xFFFFU;

// The index that means no node in the trie.
constexpr uint16 HttpNoNode = 0xFFFFU;


struct HttpRoute {
	HttpRequestMethod method = HttpRequestMethod::Get;
	std::string_view pattern;
	HttpHandler handler = nullptr;
};


// The outcome of a match. Only methodNotAllowed carries an allow mask.
enum class HttpMatchStatus : uint8 {
	found,
	notFound,
	methodNotAllowed
};


// The outcome of HttpRouteSet::Match. handler and pattern are set for found. allowMask is set for methodNotAllowed: it is the set of
// the methods that the matching patterns accept, and bit n of it stands for the method whose HttpRequestMethod value is n (Get is bit
// 0, Head bit 1, Options bit 5). A GET route also accepts HEAD, so the Head bit is set with the Get bit.
struct HttpRouteMatch {
	HttpMatchStatus status = HttpMatchStatus::notFound;
	HttpHandler handler = nullptr;
	std::string_view pattern;
	uint8 allowMask = 0;
};


// The index of a method in the route tables: its value in HttpRequestMethod.
constexpr std::size_t HttpMethodIndex(HttpRequestMethod method) {
	return static_cast<std::size_t>(static_cast<uint8>(method));
}


// The bit of a method in an allow mask. See HttpRouteMatch.
constexpr uint8 HttpMethodBit(HttpRequestMethod method) {
	return static_cast<uint8>(1U << HttpMethodIndex(method));
}


static_assert(HttpMethodIndex(HttpRequestMethod::Options) + 1U == HttpRouteMethodCount);


// Reads the segment that starts at start, which is the character after a slash. start moves past the segment and its slash.
// Returns false when start is past the end of text, which is after the last segment.
constexpr bool HttpNextSegment(std::string_view text, std::size_t& start, std::string_view& segment) {
	if (start > text.size()) {
		return false;
	}

	std::size_t end = text.find('/', start);
	if (end == std::string_view::npos) {
		end = text.size();
	}

	segment = HttpSlice(text, start, end - start);
	start = end + 1U;
	return true;
}


// A parameter segment is {name}, with two or more characters.
constexpr bool HttpIsParameterSegment(std::string_view segment) {
	return segment.size() >= 2U && segment.front() == '{' && segment.back() == '}';
}


constexpr bool HttpHasBrace(std::string_view text) {
	return text.find_first_of("{}") != std::string_view::npos;
}


// The number of parameter segments of pattern that have the name.
constexpr std::size_t HttpCountParameter(std::string_view pattern, std::string_view name) {
	std::size_t count = 0;
	std::size_t start = 1U;
	std::string_view segment;
	while (HttpNextSegment(pattern, start, segment)) {
		if (HttpIsParameterSegment(segment) && HttpSlice(segment, 1U, segment.size() - 2U) == name) {
			count++;
		}
	}

	return count;
}


// A segment with braces is a parameter. It is refused when it is not a whole {name}, when its name is empty, or when the pattern has
// the name in another parameter.
constexpr void HttpRequireParameter(std::string_view pattern, std::string_view segment) {
	Require<"HttpRoutes: a parameter must be a whole segment">(HttpIsParameterSegment(segment));
	if (!HttpIsParameterSegment(segment)) {
		return;
	}

	std::string_view name = HttpSlice(segment, 1U, segment.size() - 2U);
	Require<"HttpRoutes: a parameter name is empty">(!name.empty());
	Require<"HttpRoutes: a parameter must be a whole segment">(!HttpHasBrace(name));
	Require<"HttpRoutes: a parameter name is used twice in one pattern">(HttpCountParameter(pattern, name) == 1U);
}


// A pattern is not empty, starts with a slash, and has well-formed parameter segments.
constexpr void HttpRequireRoutePattern(std::string_view pattern) {
	Require<"HttpRoutes: a pattern is empty">(!pattern.empty());
	if (pattern.empty()) {
		return;
	}

	Require<"HttpRoutes: a pattern does not start with a slash">(pattern.front() == '/');
	std::size_t start = 1U;
	std::string_view segment;
	while (HttpNextSegment(pattern, start, segment)) {
		if (HttpHasBrace(segment)) {
			HttpRequireParameter(pattern, segment);
		}
	}
}


// Header names compare ASCII case-insensitively.
constexpr char HttpLowerCase(char character) {
	if (character >= 'A' && character <= 'Z') {
		return static_cast<char>(character - 'A' + 'a');
	}

	return character;
}


constexpr bool HttpSameHeaderName(std::string_view left, std::string_view right) {
	if (left.size() != right.size()) {
		return false;
	}

	for (std::size_t index = 0; index < left.size(); index++) {
		if (HttpLowerCase(left[index]) != HttpLowerCase(right[index])) {
			return false;
		}
	}

	return true;
}


// Collects the routes and the kept headers of a route set. Each call returns a changed copy, so the builder is a value that a constant
// expression can hold. The builder holds at most the capacities below; it is used at compile time only.
class HttpRouteBuilder {
public:
	static constexpr std::size_t RouteCapacity = 32U;
	static constexpr std::size_t KeptHeaderCapacity = 8U;


private:
	std::array<HttpRoute, RouteCapacity> routes{};
	std::size_t routeCount = 0;
	std::array<std::string_view, KeptHeaderCapacity> keptHeaders{};
	std::size_t keptHeaderCount = 0;


public:
	constexpr HttpRouteBuilder Get(std::string_view pattern, HttpHandler handler) const {
		return Add(HttpRequestMethod::Get, pattern, handler);
	}


	constexpr HttpRouteBuilder Head(std::string_view pattern, HttpHandler handler) const {
		return Add(HttpRequestMethod::Head, pattern, handler);
	}


	constexpr HttpRouteBuilder Post(std::string_view pattern, HttpHandler handler) const {
		return Add(HttpRequestMethod::Post, pattern, handler);
	}


	constexpr HttpRouteBuilder Put(std::string_view pattern, HttpHandler handler) const {
		return Add(HttpRequestMethod::Put, pattern, handler);
	}


	constexpr HttpRouteBuilder Delete(std::string_view pattern, HttpHandler handler) const {
		return Add(HttpRequestMethod::Delete, pattern, handler);
	}


	constexpr HttpRouteBuilder Options(std::string_view pattern, HttpHandler handler) const {
		return Add(HttpRequestMethod::Options, pattern, handler);
	}


	// A header that the server captures for every route. A name that is already kept, in any case, is not kept twice.
	constexpr HttpRouteBuilder Keep(std::string_view headerName) const {
		Require<"HttpRoutes: a kept header name is empty">(!headerName.empty());
		HttpRouteBuilder copy = *this;
		for (std::size_t index = 0; index < copy.keptHeaderCount; index++) {
			if (HttpSameHeaderName(copy.keptHeaders[index], headerName)) {
				return copy;
			}
		}

		Require<"HttpRoutes: too many kept headers for one builder">(copy.keptHeaderCount < KeptHeaderCapacity);
		copy.keptHeaders[copy.keptHeaderCount] = headerName;
		copy.keptHeaderCount++;
		return copy;
	}


	constexpr std::size_t RouteCount() const {
		return routeCount;
	}


	constexpr const HttpRoute& Route(std::size_t index) const {
		return routes[index];
	}


	constexpr std::size_t KeptHeaderCount() const {
		return keptHeaderCount;
	}


	// The most nodes that the routes can need: the root, and at most one node for each character of each pattern.
	constexpr std::size_t MaximumNodeCount() const {
		std::size_t total = 1U;
		for (std::size_t index = 0; index < routeCount; index++) {
			total += routes[index].pattern.size();
		}

		return total;
	}


	// The routes in an array of exactly Count elements, where Count is RouteCount().
	template <std::size_t Count>
	constexpr std::array<HttpRoute, Count> ExactRoutes() const {
		std::array<HttpRoute, Count> exact{};
		for (std::size_t index = 0; index < Count; index++) {
			exact[index] = routes[index];
		}

		return exact;
	}


	// The kept headers in an array of exactly Count elements, where Count is KeptHeaderCount().
	template <std::size_t Count>
	constexpr std::array<std::string_view, Count> ExactKeptHeaders() const {
		std::array<std::string_view, Count> exact{};
		for (std::size_t index = 0; index < Count; index++) {
			exact[index] = keptHeaders[index];
		}

		return exact;
	}


private:
	constexpr HttpRouteBuilder Add(HttpRequestMethod method, std::string_view pattern, HttpHandler handler) const {
		HttpRequireRoutePattern(pattern);
		HttpRouteBuilder copy = *this;
		Require<"HttpRoutes: too many routes for one builder">(copy.routeCount < RouteCapacity);
		for (std::size_t index = 0; index < copy.routeCount; index++) {
			Require<"HttpRoutes: the same method and pattern are routed twice">(
				copy.routes[index].method != method || copy.routes[index].pattern != pattern);
		}

		copy.routes[copy.routeCount] = HttpRoute{ method, pattern, handler };
		copy.routeCount++;
		return copy;
	}
};


// A node of the route trie. The root is node 0. The literal children of a node form a list through firstChild and sibling, and each
// one has the character of its edge. parameterChild is the node of a {name} segment that follows this node. routes holds the route of
// each method that ends at this node, by route index, or HttpNoRoute.
struct HttpRouteNode {
	char character = 0;
	uint16 firstChild = HttpNoNode;
	uint16 sibling = HttpNoNode;
	uint16 parameterChild = HttpNoNode;
	std::array<uint16, HttpRouteMethodCount> routes{};
};


// The trie of a route set, in an array of Capacity nodes of which count are used.
template <std::size_t Capacity>
struct HttpRouteTrie {
	std::array<HttpRouteNode, Capacity> nodes{};
	std::size_t count = 0;
};


// The literal child of node that has the character, or HttpNoNode.
constexpr uint16 HttpFindLiteral(std::span<const HttpRouteNode> nodes, uint16 node, char character) {
	for (uint16 child = nodes[node].firstChild; child != HttpNoNode; child = nodes[child].sibling) {
		if (nodes[child].character == character) {
			return child;
		}
	}

	return HttpNoNode;
}


template <std::size_t Capacity>
constexpr uint16 HttpAddNode(HttpRouteTrie<Capacity>& trie, char character) {
	HttpRouteNode node;
	node.character = character;
	node.routes.fill(HttpNoRoute);
	trie.nodes[trie.count] = node;
	trie.count++;
	return static_cast<uint16>(trie.count - 1U);
}


// The literal child of parent for the character. The child is added at the end of the list when it is missing.
template <std::size_t Capacity>
constexpr uint16 HttpLiteralChild(HttpRouteTrie<Capacity>& trie, uint16 parent, char character) {
	uint16 child = HttpFindLiteral(std::span<const HttpRouteNode>(trie.nodes.data(), trie.count), parent, character);
	if (child != HttpNoNode) {
		return child;
	}

	child = HttpAddNode(trie, character);
	if (trie.nodes[parent].firstChild == HttpNoNode) {
		trie.nodes[parent].firstChild = child;
		return child;
	}

	uint16 last = trie.nodes[parent].firstChild;
	while (trie.nodes[last].sibling != HttpNoNode) {
		last = trie.nodes[last].sibling;
	}

	trie.nodes[last].sibling = child;
	return child;
}


// The parameter child of parent. One parameter child serves every parameter segment that follows parent, since the names of a
// pattern do not change the matching.
template <std::size_t Capacity>
constexpr uint16 HttpParameterChild(HttpRouteTrie<Capacity>& trie, uint16 parent) {
	if (trie.nodes[parent].parameterChild == HttpNoNode) {
		trie.nodes[parent].parameterChild = HttpAddNode(trie, 0);
	}

	return trie.nodes[parent].parameterChild;
}


// Walks pattern from the root, adds the nodes that it lacks, and returns the node where it ends.
template <std::size_t Capacity>
constexpr uint16 HttpInsertPattern(HttpRouteTrie<Capacity>& trie, std::string_view pattern) {
	uint16 node = 0;
	std::size_t position = 0;
	while (position < pattern.size()) {
		if (pattern[position] == '{') {
			node = HttpParameterChild(trie, node);
			position = pattern.find('}', position) + 1U;
		} else {
			node = HttpLiteralChild(trie, node, pattern[position]);
			position++;
		}
	}

	return node;
}


// Builds the trie of the builder's routes. Each route is stored at the node where its pattern ends, under its method.
template <std::size_t Capacity>
constexpr HttpRouteTrie<Capacity> HttpBuildTrie(const HttpRouteBuilder& builder) {
	HttpRouteTrie<Capacity> trie;
	HttpAddNode(trie, 0);
	for (std::size_t routeIndex = 0; routeIndex < builder.RouteCount(); routeIndex++) {
		const HttpRoute& route = builder.Route(routeIndex);
		uint16 node = HttpInsertPattern(trie, route.pattern);
		std::size_t methodIndex = HttpMethodIndex(route.method);
		Require<"HttpRoutes: two routes with one method match the same paths">(trie.nodes[node].routes[methodIndex] == HttpNoRoute);
		trie.nodes[node].routes[methodIndex] = static_cast<uint16>(routeIndex);
	}

	return trie;
}


// The number of nodes that the routes of the builder need. Capacity is at least that number.
template <std::size_t Capacity>
constexpr std::size_t HttpTrieNodeCount(const HttpRouteBuilder& builder) {
	return HttpBuildTrie<Capacity>(builder).count;
}


// The nodes of the trie in an array of exactly Count elements, where Count is HttpTrieNodeCount.
template <std::size_t Capacity, std::size_t Count>
constexpr std::array<HttpRouteNode, Count> HttpTrieNodes(const HttpRouteBuilder& builder) {
	HttpRouteTrie<Capacity> trie = HttpBuildTrie<Capacity>(builder);
	std::array<HttpRouteNode, Count> nodes{};
	for (std::size_t index = 0; index < Count; index++) {
		nodes[index] = trie.nodes[index];
	}

	return nodes;
}


// What a search of the trie found: the first route of each method in the search order, and the methods of every route that matches.
struct HttpRouteSearch {
	std::array<uint16, HttpRouteMethodCount> firstRoutes{};
	uint8 allowMask = 0;
};


// Visits the trie from node, which has matched the path up to position. A literal child is tried before the parameter child, so the
// first route of a method is the one that the order prefers. The search goes on after a match, because a method's route may be found
// later by another path through the trie.
constexpr void HttpSearchNodes(std::span<const HttpRouteNode> nodes, uint16 node, std::string_view path, std::size_t position,
	HttpRouteSearch& search) {
	if (position == path.size()) {
		for (std::size_t methodIndex = 0; methodIndex < HttpRouteMethodCount; methodIndex++) {
			uint16 route = nodes[node].routes[methodIndex];
			if (route == HttpNoRoute) {
				continue;
			}

			search.allowMask = static_cast<uint8>(search.allowMask | (1U << methodIndex));
			if (search.firstRoutes[methodIndex] == HttpNoRoute) {
				search.firstRoutes[methodIndex] = route;
			}
		}

		return;
	}

	uint16 literal = HttpFindLiteral(nodes, node, path[position]);
	if (literal != HttpNoNode) {
		HttpSearchNodes(nodes, literal, path, position + 1U, search);
	}

	uint16 parameter = nodes[node].parameterChild;
	if (parameter != HttpNoNode && path[position] != '/') {
		std::size_t end = path.find('/', position);
		if (end == std::string_view::npos) {
			end = path.size();
		}

		HttpSearchNodes(nodes, parameter, path, end, search);
	}
}


// A set of routes, built at compile time from the lambda Build. The lambda is captureless and returns the HttpRouteBuilder of the set.
// The set holds exactly the routes, kept headers and trie nodes that its builder declares, and it has no state of its own.
template <auto Build>
class HttpRouteSet {
public:
	// The number of routes, in the order that the builder declares them.
	static constexpr std::size_t RouteCount = Build().RouteCount();


	// The header names that the server captures for every route, in the order that the builder declares them.
	static constexpr std::span<const std::string_view> KeptHeaders() {
		return std::span<const std::string_view>(keptHeaders);
	}


	// Finds the route for a method and a path. The path is the target without its query. A HEAD request takes the HEAD route of the path,
	// or else the GET route of the same path. When the path matches with other methods only, the status is methodNotAllowed.
	static constexpr HttpRouteMatch Match(HttpRequestMethod method, std::string_view path) {
		HttpRouteSearch search;
		search.firstRoutes.fill(HttpNoRoute);
		HttpSearchNodes(std::span<const HttpRouteNode>(nodes), 0, path, 0, search);

		uint16 requested = search.firstRoutes[HttpMethodIndex(method)];
		if (requested == HttpNoRoute && method == HttpRequestMethod::Head) {
			requested = search.firstRoutes[HttpMethodIndex(HttpRequestMethod::Get)];
		}

		HttpRouteMatch match;
		if (requested != HttpNoRoute) {
			match.status = HttpMatchStatus::found;
			match.handler = routes[requested].handler;
			match.pattern = routes[requested].pattern;
			return match;
		}

		if (search.allowMask == 0U) {
			match.status = HttpMatchStatus::notFound;
			return match;
		}

		uint8 allowMask = search.allowMask;
		if ((allowMask & HttpMethodBit(HttpRequestMethod::Get)) != 0U) {
			allowMask = static_cast<uint8>(allowMask | HttpMethodBit(HttpRequestMethod::Head));
		}

		match.status = HttpMatchStatus::methodNotAllowed;
		match.allowMask = allowMask;
		return match;
	}


private:
	static constexpr HttpRouteBuilder builder = Build();
	static constexpr std::size_t nodeBound = builder.MaximumNodeCount();
	static constexpr std::size_t nodeCount = HttpTrieNodeCount<nodeBound>(builder);
	static constexpr std::array<HttpRouteNode, nodeCount> nodes = HttpTrieNodes<nodeBound, nodeCount>(builder);
	static constexpr std::array<HttpRoute, RouteCount> routes = builder.ExactRoutes<RouteCount>();
	static constexpr std::size_t keptHeaderCount = builder.KeptHeaderCount();
	static constexpr std::array<std::string_view, keptHeaderCount> keptHeaders = builder.ExactKeptHeaders<keptHeaderCount>();
};


// Reads the value of the parameter named name from path, where path matches pattern. The value is a view into path. Returns false when
// the path does not match the pattern, or when the pattern has no parameter with that name. The value is unspecified when false is
// returned.
constexpr bool HttpRouteParameter(std::string_view pattern, std::string_view path, std::string_view name, std::string_view& value) {
	if (pattern.empty() || path.empty() || pattern.front() != '/' || path.front() != '/') {
		return false;
	}

	std::size_t patternStart = 1U;
	std::size_t pathStart = 1U;
	bool found = false;
	while (true) {
		std::string_view patternSegment;
		std::string_view pathSegment;
		bool patternHasSegment = HttpNextSegment(pattern, patternStart, patternSegment);
		bool pathHasSegment = HttpNextSegment(path, pathStart, pathSegment);
		if (!patternHasSegment || !pathHasSegment) {
			return patternHasSegment == pathHasSegment && found;
		}

		if (HttpIsParameterSegment(patternSegment)) {
			if (pathSegment.empty()) {
				return false;
			}

			if (HttpSlice(patternSegment, 1U, patternSegment.size() - 2U) == name) {
				value = pathSegment;
				found = true;
			}
		} else if (patternSegment != pathSegment) {
			return false;
		}
	}
}
