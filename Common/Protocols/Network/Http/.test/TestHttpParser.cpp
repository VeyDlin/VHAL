// Unit tests for HttpRequestParser. Every request is fed whole, split in two at each byte, and one byte per Feed. The events,
// the head fields, the body bytes, the captured values and the failure must be the same in every case.
#include <VhalCheck.h>
#include <Protocols/Network/Http/HttpRequestParser.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <cstdio>
#include <iterator>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>


namespace {

// Small bounds, so that the line and capture limits are cheap to reach.
constexpr std::size_t TestLineBytes = 32;
constexpr std::size_t TestCaptureBytes = 16;

using Parser = HttpRequestParser<TestLineBytes, TestCaptureBytes>;
using Event = Parser::Event;

// A longer line bound, for the header line that carries a 20-digit Content-Length (36 bytes with its name).
constexpr std::size_t LongLineBytes = 64;
using LongLineParser = HttpRequestParser<LongLineBytes, TestCaptureBytes>;

constexpr std::string_view CapturedNameTable[] = { "X-Token", "X-Empty" };
constexpr std::size_t CapturedNameCount = std::size(CapturedNameTable);
const std::span<const std::string_view> CapturedNames(CapturedNameTable);


struct Sample {
	const char *name;
	const char *wire;
	const char *events;
	const char *body;
};


struct MethodCase {
	const char *token;
	HttpRequestMethod method;
};


// What one run of the parser produced. One letter per event: H headComplete, B bodyPiece (consecutive pieces are one B, since
// the pieces follow the input), C requestComplete, F failed. A run ends at its first failure.
struct Trace {
	std::string events;
	std::string body;
	std::string heads;
	uint16 failureStatus = 0;
};


const Sample Samples[] = {
	{ "get-without-body", "GET /index.html?x=1 HTTP/1.1\r\nHost: example.test\r\nX-Token: abc\r\n\r\n", "HC", "" },
	{ "post-with-padded-value", "POST /v1/items HTTP/1.1\r\nHost: h\r\nContent-Length: 11\r\nx-token:  padded \t\r\nX-Other: skipped\r\n\r\nhello world", "HBC", "hello world" },
	{ "head-http10-bare-lf", "HEAD /a HTTP/1.0\nConnection: Keep-Alive\n\n", "HC", "" },
	{ "delete-with-blank-lines-first", "\r\n\r\nDELETE /x HTTP/1.1\r\nHost: h\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", "HC", "" },
	{ "put-with-empty-captured-value", "PUT /p HTTP/1.1\r\nHost: h\r\nX-Empty:\r\nContent-Length: 4\r\n\r\nbody", "HBC", "body" },
	{ "pipelined-get-then-post", "GET /a HTTP/1.1\r\nHost: h\r\n\r\nPOST /b HTTP/1.1\r\nHost: h\r\nContent-Length: 2\r\n\r\nok", "HCHBC", "ok" },
	{ "duplicate-equal-length", "POST /d HTTP/1.1\r\nHost: h\r\nContent-Length: 5\r\nContent-Length: 5\r\n\r\nhello", "HBC", "hello" },
};


std::span<const uint8> Bytes(const std::string& text) {
	return std::span<const uint8>(reinterpret_cast<const uint8 *>(text.data()), text.size());
}


std::string DescribeHead(const Parser& parser) {
	const HttpRequestHead& head = parser.Head();
	std::string text = "method=" + std::to_string(static_cast<int>(head.method));
	text += " version=" + std::to_string(static_cast<int>(head.version));
	text += " target=" + std::string(head.target);
	text += " length=" + (head.hasContentLength ? std::to_string(head.contentLength) : std::string("none"));
	text += head.keepAlive ? " keepAlive" : " close";
	for (std::size_t index = 0; index < CapturedNameCount; index++) {
		std::string_view value;
		text += " [" + std::to_string(index) + "]";
		if (parser.Captured(index, value)) {
			text += std::string(value);
		} else {
			text += "-";
		}
	}

	return text;
}


// Feeds the pieces in order. After each piece the parser is fed until it asks for more, as a server reads a connection.
Trace Run(const std::vector<std::string>& pieces) {
	Trace trace;
	Parser parser(CapturedNames);
	for (const std::string& piece : pieces) {
		std::span<const uint8> input = Bytes(piece);
		std::size_t offset = 0;
		while (true) {
			std::size_t consumed = 0;
			Event event = parser.Feed(input.subspan(offset), consumed);
			offset += consumed;
			if (event == Event::needMore) {
				break;
			}

			if (event == Event::bodyPiece) {
				std::span<const uint8> body = parser.BodyPiece();
				trace.body.append(reinterpret_cast<const char *>(body.data()), body.size());
				if (trace.events.empty() || trace.events.back() != 'B') {
					trace.events += 'B';
				}
			} else if (event == Event::headComplete) {
				trace.events += 'H';
				trace.heads += DescribeHead(parser) + "\n";
			} else if (event == Event::requestComplete) {
				trace.events += 'C';
			} else {
				trace.events += 'F';
				trace.failureStatus = parser.FailureStatus();
				return trace;
			}
		}
	}

	return trace;
}


Trace RunWhole(const std::string& wire) {
	return Run({ wire });
}


std::vector<std::string> TwoPieces(const std::string& wire, std::size_t at) {
	return { wire.substr(0, at), wire.substr(at) };
}


std::vector<std::string> OneBytePieces(const std::string& wire) {
	std::vector<std::string> pieces;
	for (char character : wire) {
		pieces.push_back(std::string(1, character));
	}

	return pieces;
}


void CheckSameTrace(const Trace& actual, const Trace& expected) {
	VHAL_CHECK_EQ(actual.events, expected.events);
	VHAL_CHECK_EQ(actual.body, expected.body);
	VHAL_CHECK_EQ(actual.heads, expected.heads);
	VHAL_CHECK_EQ(actual.failureStatus, expected.failureStatus);
}


// The wire must fail with status when fed whole, and also when fed one byte at a time.
void CheckRefusal(const std::string& wire, uint16 status) {
	Trace whole = RunWhole(wire);
	VHAL_CHECK_EQ(whole.events, "F");
	VHAL_CHECK_EQ(whole.failureStatus, status);
	CheckSameTrace(Run(OneBytePieces(wire)), whole);
}


// A request with a Host header, then the given header lines.
std::string WithHost(const std::string& lines) {
	return "GET / HTTP/1.1\r\nHost: h\r\n" + lines + "\r\n";
}


// A request line whose content (without the line end) is exactly contentBytes long.
std::string RequestLineWithContent(std::size_t contentBytes) {
	const std::string prefix = "GET ";
	const std::string suffix = " HTTP/1.1";
	std::size_t targetBytes = contentBytes - prefix.size() - suffix.size();
	std::string line = prefix + "/" + std::string(targetBytes - 1, 'a') + suffix;
	VHAL_CHECK_EQ(line.size(), contentBytes);
	return line;
}


// A header line whose content (without the line end) is exactly contentBytes long. The name is not captured.
std::string HeaderLineWithContent(std::size_t contentBytes) {
	const std::string prefix = "X-Pad: ";
	std::string line = prefix + std::string(contentBytes - prefix.size(), 'v');
	VHAL_CHECK_EQ(line.size(), contentBytes);
	return line;
}


bool KeepAliveOf(const std::string& wire) {
	Parser parser(CapturedNames);
	std::size_t consumed = 0;
	VHAL_CHECK_EQ(parser.Feed(Bytes(wire), consumed), Event::headComplete);
	return parser.Head().keepAlive;
}


bool ExpectsContinueOf(const std::string& wire) {
	Parser parser(CapturedNames);
	std::size_t consumed = 0;
	VHAL_CHECK_EQ(parser.Feed(Bytes(wire), consumed), Event::headComplete);
	return parser.Head().expectsContinue;
}


void SamplesEverySplit() {
	for (const Sample& sample : Samples) {
		int before = VhalCheck::failCount;
		const std::string wire = sample.wire;
		Trace whole = RunWhole(wire);
		VHAL_CHECK_EQ(whole.events, sample.events);
		VHAL_CHECK_EQ(whole.body, sample.body);
		for (std::size_t at = 1; at < wire.size(); at++) {
			CheckSameTrace(Run(TwoPieces(wire, at)), whole);
		}

		CheckSameTrace(Run(OneBytePieces(wire)), whole);
		if (VhalCheck::failCount != before) {
			std::fprintf(stderr, "sample failed: %s\n", sample.name);
		}
	}
}


void RequestLineRefusals() {
	CheckRefusal("FOO / HTTP/1.1\r\nHost: h\r\n\r\n", 501);
	CheckRefusal("get / HTTP/1.1\r\nHost: h\r\n\r\n", 501);
	CheckRefusal("CONNECT / HTTP/1.1\r\nHost: h\r\n\r\n", 501);
	CheckRefusal("GET index HTTP/1.1\r\nHost: h\r\n\r\n", 400);
	CheckRefusal("GET /a\tb HTTP/1.1\r\nHost: h\r\n\r\n", 400);
	CheckRefusal("GET /a\x7F" "b HTTP/1.1\r\nHost: h\r\n\r\n", 400);
	CheckRefusal("GET /a\rb HTTP/1.1\nHost: h\n\n", 400);
	CheckRefusal("GET /a HTTP/2.0\r\nHost: h\r\n\r\n", 505);
	CheckRefusal("GET /a HTTP/1.2\r\nHost: h\r\n\r\n", 505);
	CheckRefusal("GET/index HTTP/1.1\r\nHost: h\r\n\r\n", 400);
	CheckRefusal("GET /a\r\nHost: h\r\n\r\n", 400);
	CheckRefusal("GET /a HTTP1.1\r\nHost: h\r\n\r\n", 400);
	CheckRefusal("GET /a HTTP/x.1\r\nHost: h\r\n\r\n", 400);
	CheckRefusal("GET /a HTTP/1.1 x\r\nHost: h\r\n\r\n", 400);
	CheckRefusal("GET  / HTTP/1.1\r\nHost: h\r\n\r\n", 400);
	CheckRefusal(" GET / HTTP/1.1\r\nHost: h\r\n\r\n", 400);
}


void RequestLineBound() {
	const std::string atLimit = RequestLineWithContent(TestLineBytes) + "\r\nHost: h\r\n\r\n";
	VHAL_CHECK_EQ(RunWhole(atLimit).events, "HC");

	const std::string atLimitBareLf = RequestLineWithContent(TestLineBytes) + "\nHost: h\n\n";
	VHAL_CHECK_EQ(RunWhole(atLimitBareLf).events, "HC");

	CheckRefusal(RequestLineWithContent(TestLineBytes + 1) + "\r\nHost: h\r\n\r\n", 414);
	CheckRefusal(RequestLineWithContent(TestLineBytes + 1) + "\nHost: h\n\n", 414);

	// Blank lines before the request line are bounded like any other line.
	CheckRefusal(std::string(TestLineBytes + 1, ' ') + "\r\nGET / HTTP/1.1\r\nHost: h\r\n\r\n", 414);
}


void HeaderLineBound() {
	const std::string atLimit = "GET / HTTP/1.1\r\nHost: h\r\n" + HeaderLineWithContent(TestLineBytes) + "\r\n\r\n";
	VHAL_CHECK_EQ(RunWhole(atLimit).events, "HC");

	const std::string atLimitBareLf = "GET / HTTP/1.1\r\nHost: h\r\n" + HeaderLineWithContent(TestLineBytes) + "\n\n";
	VHAL_CHECK_EQ(RunWhole(atLimitBareLf).events, "HC");

	CheckRefusal("GET / HTTP/1.1\r\nHost: h\r\n" + HeaderLineWithContent(TestLineBytes + 1) + "\r\n\r\n", 431);
	CheckRefusal("GET / HTTP/1.1\r\nHost: h\r\n" + HeaderLineWithContent(TestLineBytes + 1) + "\n\n", 431);
}


void HeaderRefusals() {
	CheckRefusal("GET / HTTP/1.1\r\n\r\n", 400);
	CheckRefusal(WithHost("X-A: one\r\n two\r\n"), 400);
	CheckRefusal(WithHost("X-A: one\r\n\ttwo\r\n"), 400);
	CheckRefusal(WithHost("X-Bare\r\n"), 400);
	CheckRefusal(WithHost("X-A : v\r\n"), 400);
	CheckRefusal(WithHost(": v\r\n"), 400);
	CheckRefusal(WithHost("X@A: v\r\n"), 400);
	CheckRefusal(WithHost("X-A: a\rb\r\n"), 400);
	CheckRefusal(WithHost("X-A: a\x01" "b\r\n"), 400);
	CheckRefusal(WithHost("Transfer-Encoding: chunked\r\n"), 501);
	CheckRefusal(WithHost("Transfer-Encoding: gzip, chunked\r\n"), 501);
	CheckRefusal(WithHost("Content-Length: +5\r\n"), 400);
	CheckRefusal(WithHost("Content-Length: 5x\r\n"), 400);
	CheckRefusal(WithHost("Content-Length:\r\n"), 400);
	CheckRefusal(WithHost("Content-Length: 5, 5\r\n"), 400);
	CheckRefusal(WithHost("Content-Length: 5\r\nContent-Length: 6\r\n"), 400);
}


void ContentLengthRange() {
	const std::string overflow = "POST / HTTP/1.1\r\nHost: h\r\nContent-Length: 18446744073709551616\r\n\r\n";
	LongLineParser overflowParser(CapturedNames);
	std::size_t consumed = 0;
	VHAL_CHECK_EQ(overflowParser.Feed(Bytes(overflow), consumed), Event::failed);
	VHAL_CHECK_EQ(overflowParser.FailureStatus(), 400);

	const std::string largest = "POST / HTTP/1.1\r\nHost: h\r\nContent-Length: 18446744073709551615\r\n\r\n";
	LongLineParser largestParser(CapturedNames);
	VHAL_CHECK_EQ(largestParser.Feed(Bytes(largest), consumed), Event::headComplete);
	VHAL_CHECK_EQ(largestParser.Head().contentLength, std::numeric_limits<uint64>::max());
}


void MethodTokensMapToTheirMethod() {
	const MethodCase cases[] = {
		{ "GET", HttpRequestMethod::Get },
		{ "HEAD", HttpRequestMethod::Head },
		{ "POST", HttpRequestMethod::Post },
		{ "PUT", HttpRequestMethod::Put },
		{ "DELETE", HttpRequestMethod::Delete },
		{ "OPTIONS", HttpRequestMethod::Options },
	};
	for (const MethodCase& methodCase : cases) {
		const std::string wire = std::string(methodCase.token) + " / HTTP/1.1\r\nHost: h\r\n\r\n";
		Parser parser(CapturedNames);
		std::size_t consumed = 0;
		VHAL_CHECK_EQ(parser.Feed(Bytes(wire), consumed), Event::headComplete);
		VHAL_CHECK_EQ(parser.Head().method, methodCase.method);
	}
}


void HeadFieldsAsSent() {
	const std::string wire = "OPTIONS /items?sort=1 HTTP/1.0\r\nConnection: keep-alive\r\nContent-Length: 1234\r\n\r\n";
	Parser parser(CapturedNames);
	std::size_t consumed = 0;
	VHAL_CHECK_EQ(parser.Feed(Bytes(wire), consumed), Event::headComplete);
	VHAL_CHECK_EQ(consumed, wire.size());
	const HttpRequestHead& head = parser.Head();
	VHAL_CHECK_EQ(head.method, HttpRequestMethod::Options);
	VHAL_CHECK_EQ(head.version, HttpVersion::Http10);
	VHAL_CHECK_EQ(head.target, "/items?sort=1");
	VHAL_CHECK(head.hasContentLength);
	VHAL_CHECK_EQ(head.contentLength, 1234);
	VHAL_CHECK(head.keepAlive);
}


// Two requests in one buffer. The second is parsed after requestComplete, without Reset().
void PipelinedRequestsNeedNoReset() {
	const std::string wire = "GET /a HTTP/1.1\r\nHost: h\r\n\r\nPOST /b HTTP/1.1\r\nHost: h\r\nContent-Length: 2\r\n\r\nok";
	Parser parser(CapturedNames);
	std::size_t consumed = 0;
	std::span<const uint8> rest = Bytes(wire);
	VHAL_CHECK_EQ(parser.Feed(rest, consumed), Event::headComplete);
	VHAL_CHECK_EQ(parser.Head().target, "/a");
	rest = rest.subspan(consumed);
	VHAL_CHECK_EQ(parser.Feed(rest, consumed), Event::requestComplete);
	VHAL_CHECK_EQ(consumed, 0);
	VHAL_CHECK_EQ(parser.Feed(rest, consumed), Event::headComplete);
	VHAL_CHECK_EQ(parser.Head().target, "/b");
	VHAL_CHECK_EQ(parser.Head().method, HttpRequestMethod::Post);
	rest = rest.subspan(consumed);
	VHAL_CHECK_EQ(parser.Feed(rest, consumed), Event::bodyPiece);
	VHAL_CHECK_EQ(consumed, 2);
	rest = rest.subspan(consumed);
	VHAL_CHECK_EQ(parser.Feed(rest, consumed), Event::requestComplete);
}


void BodyPiecesFollowTheInput() {
	const std::string head = "POST /up HTTP/1.1\r\nHost: h\r\nContent-Length: 10\r\n\r\n";
	const std::string first = "abc";
	const std::string second = "defg";
	const std::string third = "hij";
	const std::string next = "GET /n HTTP/1.1\r\nHost: h\r\n\r\n";
	const std::string joined = third + next;
	Parser parser(CapturedNames);
	std::size_t consumed = 0;
	VHAL_CHECK_EQ(parser.Feed(Bytes(head), consumed), Event::headComplete);
	VHAL_CHECK_EQ(consumed, head.size());
	VHAL_CHECK_EQ(parser.Feed(std::span<const uint8>(), consumed), Event::needMore);

	VHAL_CHECK_EQ(parser.Feed(Bytes(first), consumed), Event::bodyPiece);
	VHAL_CHECK_EQ(consumed, first.size());
	VHAL_CHECK_EQ(parser.BodyPiece().size(), first.size());

	VHAL_CHECK_EQ(parser.Feed(Bytes(second), consumed), Event::bodyPiece);
	VHAL_CHECK_EQ(consumed, second.size());
	VHAL_CHECK_EQ(parser.BodyPiece().size(), second.size());

	// The last piece of the body is followed by the next request in the same buffer.
	VHAL_CHECK_EQ(parser.Feed(Bytes(joined), consumed), Event::bodyPiece);
	VHAL_CHECK_EQ(consumed, third.size());
	VHAL_CHECK_EQ(parser.BodyPiece().size(), third.size());
	std::span<const uint8> rest = Bytes(joined).subspan(consumed);
	VHAL_CHECK_EQ(parser.Feed(rest, consumed), Event::requestComplete);
	VHAL_CHECK_EQ(consumed, 0);
	VHAL_CHECK_EQ(parser.Feed(rest, consumed), Event::headComplete);
	VHAL_CHECK_EQ(parser.Head().target, "/n");
}


void ZeroLengthBodyCompletesWithoutBytes() {
	const std::string head = "GET /z HTTP/1.1\r\nHost: h\r\nContent-Length: 0\r\n\r\n";
	const std::string next = "GET /next HTTP/1.1\r\nHost: h\r\n\r\n";
	const std::string wire = head + next;
	Parser parser(CapturedNames);
	std::size_t consumed = 0;
	VHAL_CHECK_EQ(parser.Feed(Bytes(wire), consumed), Event::headComplete);
	VHAL_CHECK_EQ(consumed, head.size());
	std::span<const uint8> rest = Bytes(wire).subspan(consumed);
	VHAL_CHECK_EQ(parser.Feed(rest, consumed), Event::requestComplete);
	VHAL_CHECK_EQ(consumed, 0);
	VHAL_CHECK_EQ(parser.Feed(rest, consumed), Event::headComplete);
	VHAL_CHECK_EQ(parser.Head().target, "/next");
	VHAL_CHECK_EQ(consumed, next.size());

	// Without a Content-Length, empty input after the head also completes the request.
	const std::string bare = "GET / HTTP/1.1\r\nHost: h\r\n\r\n";
	Parser bareParser(CapturedNames);
	VHAL_CHECK_EQ(bareParser.Feed(Bytes(bare), consumed), Event::headComplete);
	VHAL_CHECK_EQ(bareParser.Feed(std::span<const uint8>(), consumed), Event::requestComplete);
	VHAL_CHECK_EQ(consumed, 0);
}


void CapturedValuesMatchNames() {
	std::size_t consumed = 0;
	std::string_view value;

	// The first header with the name wins, and the name matches without case.
	Parser first(CapturedNames);
	const std::string firstWire = WithHost("x-token: Abc  \r\nX-Token: second\r\n");
	VHAL_CHECK_EQ(first.Feed(Bytes(firstWire), consumed), Event::headComplete);
	VHAL_CHECK(first.Captured(0, value));
	VHAL_CHECK_EQ(value, "Abc");
	VHAL_CHECK(!first.Captured(1, value));
	VHAL_CHECK(!first.Captured(CapturedNameCount, value));

	// A present header with an empty value is captured as an empty view.
	Parser empty(CapturedNames);
	const std::string emptyWire = WithHost("X-Empty:\r\nX-Other: no\r\n");
	VHAL_CHECK_EQ(empty.Feed(Bytes(emptyWire), consumed), Event::headComplete);
	VHAL_CHECK(!empty.Captured(0, value));
	VHAL_CHECK(empty.Captured(1, value));
	VHAL_CHECK_EQ(value, "");

	// Values belong to their request: a second request without the header has none.
	const std::string twice = "GET /1 HTTP/1.1\r\nHost: h\r\nX-Token: one\r\n\r\nGET /2 HTTP/1.1\r\nHost: h\r\n\r\n";
	Parser pipelined(CapturedNames);
	std::span<const uint8> rest = Bytes(twice);
	VHAL_CHECK_EQ(pipelined.Feed(rest, consumed), Event::headComplete);
	VHAL_CHECK(pipelined.Captured(0, value));
	VHAL_CHECK_EQ(value, "one");
	rest = rest.subspan(consumed);
	VHAL_CHECK_EQ(pipelined.Feed(rest, consumed), Event::requestComplete);
	rest = rest.subspan(consumed);
	VHAL_CHECK_EQ(pipelined.Feed(rest, consumed), Event::headComplete);
	VHAL_CHECK(!pipelined.Captured(0, value));
}


// A captured value spends CaptureRecordBytes of the CaptureBytes storage besides its own bytes. The storage is shared by all
// captured values of the request.
void CapturedValuesShareTheStorage() {
	const std::size_t soleFit = TestCaptureBytes - Parser::CaptureRecordBytes;
	VHAL_CHECK_EQ(RunWhole(WithHost("X-Token: " + std::string(soleFit, 'v') + "\r\n")).events, "HC");
	CheckRefusal(WithHost("X-Token: " + std::string(soleFit + 1, 'v') + "\r\n"), 431);

	const std::size_t firstFit = TestCaptureBytes - 2U * Parser::CaptureRecordBytes;
	VHAL_CHECK_EQ(RunWhole(WithHost("X-Token: " + std::string(firstFit, 'v') + "\r\nX-Empty:\r\n")).events, "HC");
	CheckRefusal(WithHost("X-Token: " + std::string(firstFit + 1, 'v') + "\r\nX-Empty:\r\n"), 431);
}


void KeepAliveFollowsVersionAndConnection() {
	VHAL_CHECK(KeepAliveOf("GET / HTTP/1.1\r\nHost: h\r\n\r\n"));
	VHAL_CHECK(!KeepAliveOf("GET / HTTP/1.1\r\nHost: h\r\nConnection: close\r\n\r\n"));
	VHAL_CHECK(!KeepAliveOf("GET / HTTP/1.1\r\nHost: h\r\nConnection: Upgrade, CLOSE\r\n\r\n"));
	VHAL_CHECK(!KeepAliveOf("GET / HTTP/1.1\r\nHost: h\r\nConnection: close\r\nConnection: keep-alive\r\n\r\n"));
	VHAL_CHECK(KeepAliveOf("GET / HTTP/1.1\r\nHost: h\r\nConnection: keep-alive\r\n\r\n"));
	VHAL_CHECK(KeepAliveOf("GET / HTTP/1.1\r\nHost: h\r\nConnection: upgrade\r\n\r\n"));

	VHAL_CHECK(!KeepAliveOf("GET / HTTP/1.0\r\n\r\n"));
	VHAL_CHECK(KeepAliveOf("GET / HTTP/1.0\r\nConnection: Keep-Alive\r\n\r\n"));
	VHAL_CHECK(!KeepAliveOf("GET / HTTP/1.0\r\nConnection: keep-alive, close\r\n\r\n"));
	VHAL_CHECK(!KeepAliveOf("GET / HTTP/1.0\r\nConnection: upgrade\r\n\r\n"));
}


// Expect: 100-continue is read for HTTP/1.1 in any letter case, with spaces around the value. HTTP/1.0 ignores the expectation, and any
// other value is not the expectation.
void ExpectContinueFollowsVersionAndValue() {
	VHAL_CHECK(ExpectsContinueOf("POST / HTTP/1.1\r\nHost: h\r\nExpect: 100-continue\r\nContent-Length: 1\r\n\r\n"));
	VHAL_CHECK(ExpectsContinueOf("POST / HTTP/1.1\r\nHost: h\r\nExpect: 100-Continue\r\n\r\n"));
	VHAL_CHECK(ExpectsContinueOf("POST / HTTP/1.1\r\nHost: h\r\nexpect:   100-CONTINUE  \r\n\r\n"));
	VHAL_CHECK(!ExpectsContinueOf("POST / HTTP/1.0\r\nExpect: 100-continue\r\n\r\n"));
	VHAL_CHECK(!ExpectsContinueOf("POST / HTTP/1.1\r\nHost: h\r\nExpect: 200-ok\r\n\r\n"));
	VHAL_CHECK(!ExpectsContinueOf("POST / HTTP/1.1\r\nHost: h\r\n\r\n"));
}


void FailureStaysUntilReset() {
	Parser parser(CapturedNames);
	std::size_t consumed = 0;
	const std::string bad = "GET / HTTP/2.0\r\n";
	VHAL_CHECK_EQ(parser.Feed(Bytes(bad), consumed), Event::failed);
	VHAL_CHECK_EQ(parser.FailureStatus(), 505);

	const std::string more = "Host: h\r\n\r\n";
	VHAL_CHECK_EQ(parser.Feed(Bytes(more), consumed), Event::failed);
	VHAL_CHECK_EQ(consumed, 0);
	VHAL_CHECK_EQ(parser.FailureStatus(), 505);

	parser.Reset();
	const std::string good = "GET / HTTP/1.1\r\nHost: h\r\n\r\n";
	VHAL_CHECK_EQ(parser.Feed(Bytes(good), consumed), Event::headComplete);
}


// HttpSlice returns the text from start, at most count characters. A start past the end gives an empty view, and a count past the end
// is cut to the characters that remain. It never throws.
void HttpSliceClampsAndNeverThrows() {
	const std::string_view text = "abcdef";
	VHAL_CHECK(HttpSlice(text, 0U, 3U) == "abc");
	VHAL_CHECK(HttpSlice(text, 2U, 2U) == "cd");
	VHAL_CHECK(HttpSlice(text, 4U, 100U) == "ef");
	VHAL_CHECK(HttpSlice(text, 0U, text.size()) == text);
	VHAL_CHECK(HttpSlice(text, 3U, 0U).empty());
	VHAL_CHECK(HttpSlice(text, 6U, 1U).empty());
	VHAL_CHECK(HttpSlice(text, 60U, 1U).empty());
	VHAL_CHECK(HttpSlice(text, 0U, std::string_view::npos) == text);
	VHAL_CHECK(HttpSlice(std::string_view(), 0U, 4U).empty());
}


void ResetDropsPartialLineAndCaptures() {
	Parser parser(CapturedNames);
	std::size_t consumed = 0;
	const std::string partial = "GET /par";
	VHAL_CHECK_EQ(parser.Feed(Bytes(partial), consumed), Event::needMore);

	parser.Reset();
	const std::string full = WithHost("X-Token: a\r\n");
	VHAL_CHECK_EQ(parser.Feed(Bytes(full), consumed), Event::headComplete);
	VHAL_CHECK_EQ(parser.Head().target, "/");
	std::string_view value;
	VHAL_CHECK(parser.Captured(0, value));

	parser.Reset();
	VHAL_CHECK(!parser.Captured(0, value));
}


}


int main() {
	const struct TestCase {
		const char *name;
		void (*run)();
	} cases[] = {
		{ "http-parser-samples-every-split", SamplesEverySplit },
		{ "http-parser-request-line-refusals", RequestLineRefusals },
		{ "http-parser-request-line-bound", RequestLineBound },
		{ "http-parser-header-line-bound", HeaderLineBound },
		{ "http-parser-header-refusals", HeaderRefusals },
		{ "http-parser-content-length-range", ContentLengthRange },
		{ "http-parser-method-tokens", MethodTokensMapToTheirMethod },
		{ "http-parser-head-fields-as-sent", HeadFieldsAsSent },
		{ "http-parser-pipelined-without-reset", PipelinedRequestsNeedNoReset },
		{ "http-parser-body-pieces-follow-input", BodyPiecesFollowTheInput },
		{ "http-parser-zero-length-body", ZeroLengthBodyCompletesWithoutBytes },
		{ "http-parser-captured-values", CapturedValuesMatchNames },
		{ "http-parser-capture-storage-shared", CapturedValuesShareTheStorage },
		{ "http-parser-keepalive-defaults", KeepAliveFollowsVersionAndConnection },
		{ "http-parser-expect-continue", ExpectContinueFollowsVersionAndValue },
		{ "http-parser-failure-sticky-until-reset", FailureStaysUntilReset },
		{ "http-parser-reset-drops-state", ResetDropsPartialLineAndCaptures },
		{ "http-parser-slice-clamps", HttpSliceClampsAndNeverThrows },
	};

	for (const TestCase &testCase : cases) {
		int before = VhalCheck::failCount;
		testCase.run();
		if (VhalCheck::failCount != before) {
			std::fprintf(stderr, "case failed: %s\n", testCase.name);
		}
	}

	return VhalCheck::Finish("TestHttpParser");
}
