#include <Progress.h>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>


// The progress line of ringstore, checked against the text written out for known numbers: the bar, the sizes in MB, the percentage, the
// rate in Mbit/s and the ETA, at the 0 and 100 percent edges, and with a zero rate, which prints the ETA as "--".


namespace {


using RingStoreTool::BytesPerMb;


int failureCount = 0;


void ExpectText(const std::string& actual, const std::string& expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "line %d: %s is \"%s\", expected \"%s\"\n", line, expression, actual.c_str(), expected.c_str());
	}
}


void ExpectNumber(std::uint64_t actual, std::uint64_t expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(
			stderr,
			"line %d: %s is %llu, expected %llu\n",
			line,
			expression,
			static_cast<unsigned long long>(actual),
			static_cast<unsigned long long>(expected));
	}
}


#define PL_TEXT(actual, expected) ExpectText((actual), (expected), #actual, __LINE__)
#define PL_NUMBER(actual, expected) ExpectNumber(static_cast<std::uint64_t>(actual), static_cast<std::uint64_t>(expected), #actual, __LINE__)


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "line %d: %s is false\n", line, expression);
	}
}


#define PL_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


// 7,760,000 bytes of 15 MB, after 13.8 s: 49%, 4.5 Mbit/s, and 14 s left at that average rate.
void TestMidwayLine() {
	const std::uint64_t totalBytes = 15U * BytesPerMb;
	const std::uint64_t doneBytes = 7760000U;
	const std::uint64_t elapsedUs = 13800000U;
	PL_TEXT(
		RingStoreTool::FormatDownloadLine(doneBytes, totalBytes, elapsedUs),
		"[##########----------] 7.4 / 15.0 MB  49%  4.5 Mbit/s  ETA 14 s");
}


// Nothing done yet: an empty bar, 0%, a zero rate, and the ETA "--".
void TestZeroPercentLine() {
	const std::uint64_t totalBytes = 15U * BytesPerMb;
	PL_TEXT(
		RingStoreTool::FormatDownloadLine(0, totalBytes, 5000000U),
		"[--------------------] 0.0 / 15.0 MB  0%  0.0 Mbit/s  ETA --");
	PL_TEXT(
		RingStoreTool::FormatDownloadLine(0, totalBytes, 0),
		"[--------------------] 0.0 / 15.0 MB  0%  0.0 Mbit/s  ETA --");
}


// Everything done: a full bar, 100%, and no time left.
void TestHundredPercentLine() {
	const std::uint64_t totalBytes = 15U * BytesPerMb;
	PL_TEXT(
		RingStoreTool::FormatDownloadLine(totalBytes, totalBytes, 20000000U),
		"[####################] 15.0 / 15.0 MB  100%  6.3 Mbit/s  ETA 0 s");
}


// A rate is zero when no time has passed or no byte has come, and the ETA then says "--" for the same reason.
void TestEtaWithZeroRate() {
	PL_TEXT(RingStoreTool::FormatEta(1000U, 0U, 1000000U), "--");
	PL_TEXT(RingStoreTool::FormatEta(1000U, 500U, 0U), "--");
	PL_TEXT(RingStoreTool::FormatEta(1000U, 500U, 1000000U), "2 s");
}


// Bytes over microseconds are megabits per second: 1,000,000 bytes in 2 s is 4.0, and 562,500 bytes in 1 s is 4.5.
void TestMbitRate() {
	PL_TEXT(RingStoreTool::FormatMbitPerSecond(1000000U, 2000000U), "4.0");
	PL_TEXT(RingStoreTool::FormatMbitPerSecond(562500U, 1000000U), "4.5");
	PL_TEXT(RingStoreTool::FormatMbitPerSecond(1000000U, 0U), "0.0");
}


void TestMegabyteText() {
	PL_TEXT(RingStoreTool::FormatMegabytes(BytesPerMb), "1.0");
	PL_TEXT(RingStoreTool::FormatMegabytes(7760000U), "7.4");
	PL_TEXT(RingStoreTool::FormatMegabytes(15U * BytesPerMb), "15.0");
}


void TestPercentEdges() {
	PL_NUMBER(RingStoreTool::ProgressPercent(0U, 100U), 0U);
	PL_NUMBER(RingStoreTool::ProgressPercent(100U, 100U), 100U);
	PL_NUMBER(RingStoreTool::ProgressPercent(49U, 100U), 49U);
	PL_NUMBER(RingStoreTool::ProgressPercent(0U, 0U), 100U);
}


// The fill line at the erase phase (no record yet: empty bar, 0%, ETA "--"), halfway (217,370 of the 434,741 records of the default region
// after 10 s of writing: 49%, a bar of 10, and 10 s left at that rate) and done (full bar, 100%, no time left).
void TestFillLine() {
	PL_TEXT(
		RingStoreTool::FormatFillLine(0U, 434741U, 0U),
		"[--------------------] 0 / 434741 records  0%  ETA --");
	PL_TEXT(
		RingStoreTool::FormatFillLine(217370U, 434741U, 10000000U),
		"[##########----------] 217370 / 434741 records  49%  ETA 10 s");
	PL_TEXT(
		RingStoreTool::FormatFillLine(434741U, 434741U, 20000000U),
		"[####################] 434741 / 434741 records  100%  ETA 0 s");
}


// The erase line of a format: 120 of 240 blocks with 12 s left (a bar of 10), nothing erased yet (empty bar, ETA "--"), and everything
// erased (full bar, ETA 0 s).
void TestEraseLine() {
	PL_TEXT(
		RingStoreTool::FormatEraseLine(120U, 240U, std::optional<std::uint64_t>(12U)),
		"erasing [##########----------] 120 / 240 blocks ETA 12 s");
	PL_TEXT(
		RingStoreTool::FormatEraseLine(0U, 240U, std::nullopt),
		"erasing [--------------------] 0 / 240 blocks ETA --");
	PL_TEXT(
		RingStoreTool::FormatEraseLine(240U, 240U, std::optional<std::uint64_t>(0U)),
		"erasing [####################] 240 / 240 blocks ETA 0 s");
}


// The erase ETA: 120 units left at 120 units in 12 s is 12 s; no unit erased, or no elapsed time, has no ETA; everything erased leaves 0 s.
void TestEraseEta() {
	PL_TRUE(RingStoreTool::EraseEtaSeconds(120U, 240U, 12000000U) == std::optional<std::uint64_t>(12U));
	PL_TRUE(!RingStoreTool::EraseEtaSeconds(0U, 240U, 12000000U).has_value());
	PL_TRUE(!RingStoreTool::EraseEtaSeconds(120U, 240U, 0U).has_value());
	PL_TRUE(RingStoreTool::EraseEtaSeconds(240U, 240U, 12000000U) == std::optional<std::uint64_t>(0U));
}


}


int main() {
	TestMidwayLine();
	TestZeroPercentLine();
	TestHundredPercentLine();
	TestEtaWithZeroRate();
	TestMbitRate();
	TestMegabyteText();
	TestPercentEdges();
	TestFillLine();
	TestEraseLine();
	TestEraseEta();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRingStoreDownloadProgress: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRingStoreDownloadProgress: all checks passed\n");
	return 0;
}
