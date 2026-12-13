#include <Resume.h>
#include "TestSupport.h"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>


// The resume of a CSV download (Resume.h): the resume point is the last complete row, a torn last row (no newline) is dropped and its
// position is downloaded again, a missing or header-only file starts at the oldest position, and the two texts a user reads are exact. The
// file is cut at keepBytes the way the tool cuts it, and the rows that follow are then complete lines.


namespace {


using namespace RingStoreTest;
using namespace RingStoreTool;


const std::string header = std::string(CsvHeaderLine) + "\n";
const std::string rowAt10 = "10,1765584000100,557500000,376000000,1,2,3,4,5,6,70,120\n";
const std::string rowAt11 = "11,1765584000110,557500000,376000000,1,2,3,4,5,6,70,120\n";


// The resume point of content, with the bytes that remain after the cut.
ResumePoint PointOf(const std::string& content, std::string& kept) {
	ResumePoint point;
	std::string error;
	RING_STORE_TRUE(ReadResumePoint(content, point, error));
	kept = content.substr(0, point.keepBytes);
	return point;
}


// A missing file and an empty file both start at the oldest position, with nothing to keep.
void TestEmptyAndMissingStartAtOldest() {
	std::string kept;
	ResumePoint point = PointOf(std::string(), kept);
	RING_STORE_TRUE(point.fromOldest);
	RING_STORE_EQ(point.keepBytes, 0);
	RING_STORE_TRUE(kept.empty());
}


// A header only: the file is kept, and the download starts at the oldest position with no record before it.
void TestHeaderOnlyStartsAtOldest() {
	std::string kept;
	ResumePoint point = PointOf(header, kept);
	RING_STORE_TRUE(point.fromOldest);
	RING_STORE_EQ(point.keepBytes, header.size());
	RING_STORE_TRUE(kept == header);
}


// Complete rows: the resume point is the position of the last one, and the whole file is kept.
void TestCompleteRowsResumeAfterLast() {
	const std::string content = header + rowAt10 + rowAt11;
	std::string kept;
	ResumePoint point = PointOf(content, kept);
	RING_STORE_TRUE(!point.fromOldest);
	RING_STORE_EQ(point.lastPosition, 11);
	RING_STORE_EQ(point.keepBytes, content.size());
	RING_STORE_TRUE(kept == content);
}


// A torn last row (a crash mid-write, the newline not written): it is dropped, and the resume point is the row before it.
void TestTornLastRowIsDropped() {
	const std::string torn = "11,1765584000110,5575";
	const std::string content = header + rowAt10 + torn;
	std::string kept;
	ResumePoint point = PointOf(content, kept);
	RING_STORE_TRUE(!point.fromOldest);
	RING_STORE_EQ(point.lastPosition, 10);
	RING_STORE_TRUE(kept == header + rowAt10);
	RING_STORE_EQ(point.keepBytes, (header + rowAt10).size());
}


// A torn first row, with the header complete: the file has no record, and it starts at the oldest position.
void TestTornFirstRowStartsAtOldest() {
	const std::string content = header + "10,17655";
	std::string kept;
	ResumePoint point = PointOf(content, kept);
	RING_STORE_TRUE(point.fromOldest);
	RING_STORE_TRUE(kept == header);
}


// A torn header: no complete line, so the file is rewritten from its start with the header.
void TestTornHeaderRewritesTheFile() {
	const std::string content = std::string(CsvHeaderLine).substr(0, 20);
	std::string kept;
	ResumePoint point = PointOf(content, kept);
	RING_STORE_TRUE(point.fromOldest);
	RING_STORE_EQ(point.keepBytes, 0);
	RING_STORE_TRUE(kept.empty());
}


// A last complete line that is not a record is refused: a file that was not written by ringstore must not be resumed by guessing.
void TestForeignLastLineIsRefused() {
	ResumePoint point;
	std::string error;
	RING_STORE_TRUE(!ReadResumePoint(header + "abc,1,2\n", point, error));
	RING_STORE_TRUE(error == "the last complete line of the CSV does not start with a position number");
	RING_STORE_TRUE(!ReadResumePoint(header + "no column here\n", point, error));
	RING_STORE_TRUE(error == "the last complete line of the CSV is not a record: it has no position column");
	RING_STORE_TRUE(!ReadResumePoint(header + ",1,2\n", point, error));
	RING_STORE_TRUE(!ReadResumePoint(header + "99999999999999999999999,1\n", point, error));
}


// A position of more than 64 bits of digits is refused; the largest one is read.
void TestLargestPositionIsRead() {
	ResumePoint point;
	std::string error;
	RING_STORE_TRUE(ReadResumePoint(header + "18446744073709551615,1\n", point, error));
	RING_STORE_TRUE(point.lastPosition == 18446744073709551615ULL);
}


// The texts of a download's start: the positions that were overwritten, and the nothing-new line.
void TestMessagesAreExact() {
	RING_STORE_TRUE(OverwrittenText(0U, 1819U) == "positions 0 to 1818 were overwritten before this download");
	RING_STORE_TRUE(OverwrittenText(500U, 501U) == "positions 500 to 500 were overwritten before this download");
	RING_STORE_TRUE(NothingNewText(1819U) == "nothing new: the store's next position is 1819");
}


// The header line of the CSV starts with the position column, as every CSV mode of ringstore writes it.
void TestHeaderLineHasThePositionColumn() {
	RING_STORE_TRUE(std::string(CsvHeaderLine).rfind("position,unixMs,", 0) == 0);
	std::size_t commas = 0;
	for (char character : std::string(CsvHeaderLine)) {
		if (character == ',') {
			commas++;
		}
	}

	RING_STORE_EQ(commas, 11);
}


}


int main() {
	TestEmptyAndMissingStartAtOldest();
	TestHeaderOnlyStartsAtOldest();
	TestCompleteRowsResumeAfterLast();
	TestTornLastRowIsDropped();
	TestTornFirstRowStartsAtOldest();
	TestTornHeaderRewritesTheFile();
	TestForeignLastLineIsRefused();
	TestLargestPositionIsRead();
	TestMessagesAreExact();
	TestHeaderLineHasThePositionColumn();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRingStoreDownloadResume: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRingStoreDownloadResume: all checks passed\n");
	return 0;
}
