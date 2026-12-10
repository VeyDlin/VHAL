#include <VHAL.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <array>
#include <cstddef>
#include <cstdio>
#include <vector>

// CopyBytes against a byte-by-byte reference, for every length from 0 to 80 and every offset of the source and the destination from 0
// to 7, so that the same-alignment path and every mismatched-alignment shift run at every head and tail length. A few long lengths
// follow, then a random run of lengths and offsets with a fixed seed. The guard bytes around the destination must stay as they were.
// The source is a heap block that ends exactly at the last byte the copy may read, so a read past the range is a heap overflow that
// a sanitizer reports.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestCopyBytes.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define CB_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


// Long enough for the longest length with the offsets and both guards, so every check fits in the destination array.
constexpr std::size_t bufferSize = 1100;
constexpr std::size_t guardSize = 8;
constexpr uint8 guardValue = 0xA5U;


// The source value at index for a seed. The values differ at every index, so a copy from a wrong offset cannot match by chance.
uint8 PatternAt(std::size_t index, std::size_t seed) {
	return static_cast<uint8>((index * 37U + seed * 11U + 5U) & 0xFFU);
}


// Copies the same bytes with a loop, so the reference does not depend on the function under test.
void ReferenceCopy(uint8* to, const uint8* from, std::size_t count) {
	for (std::size_t index = 0; index < count; index++) {
		to[index] = from[index];
	}
}


void CheckCopy(std::size_t toOffset, std::size_t fromOffset, std::size_t count, std::size_t seed) {
	std::vector<uint8> sourceBlock(fromOffset + count);
	for (std::size_t index = 0; index < sourceBlock.size(); index++) {
		sourceBlock[index] = PatternAt(index, seed);
	}
	const uint8* from = sourceBlock.data() + fromOffset;

	alignas(4) std::array<uint8, bufferSize> destination{};
	alignas(4) std::array<uint8, bufferSize> expected{};
	destination.fill(guardValue);
	expected.fill(guardValue);

	const std::size_t destinationStart = guardSize + toOffset;

	CopyBytes(destination.data() + destinationStart, from, count);
	ReferenceCopy(expected.data() + destinationStart, from, count);

	for (std::size_t index = 0; index < destination.size(); index++) {
		if (destination[index] != expected[index]) {
			CB_EQ(destination[index], expected[index]);
			return;
		}
	}
}


void TestEveryLengthAndOffset() {
	for (std::size_t length = 0; length <= 80; length++) {
		for (std::size_t toOffset = 0; toOffset < 8; toOffset++) {
			for (std::size_t fromOffset = 0; fromOffset < 8; fromOffset++) {
				CheckCopy(toOffset, fromOffset, length, length + toOffset + fromOffset);
			}
		}
	}
}


void TestLongLengths() {
	const std::array<std::size_t, 4> lengths{255, 256, 257, 1000};
	for (std::size_t length : lengths) {
		for (std::size_t toOffset = 0; toOffset < 8; toOffset++) {
			for (std::size_t fromOffset = 0; fromOffset < 8; fromOffset++) {
				CheckCopy(toOffset, fromOffset, length, toOffset * 8U + fromOffset);
			}
		}
	}
}


void TestZeroCountCopiesNothing() {
	alignas(4) std::array<uint8, bufferSize> destination{};
	destination.fill(guardValue);

	CopyBytes(nullptr, nullptr, 0);
	CopyBytes(destination.data() + 1, nullptr, 0);

	for (std::size_t index = 0; index < destination.size(); index++) {
		CB_EQ(destination[index], guardValue);
	}
}


void TestRandomLengthsAndOffsets() {
	uint32 state = 0x2545F491U;
	for (std::size_t round = 0; round < 2000; round++) {
		state = state * 1103515245U + 12345U;
		const std::size_t length = (state >> 8) % 100U;
		state = state * 1103515245U + 12345U;
		const std::size_t toOffset = (state >> 8) % 8U;
		state = state * 1103515245U + 12345U;
		const std::size_t fromOffset = (state >> 8) % 8U;
		CheckCopy(toOffset, fromOffset, length, round);
	}
}


}


int main() {
	TestEveryLengthAndOffset();
	TestLongLengths();
	TestZeroCountCopiesNothing();
	TestRandomLengthsAndOffsets();

	if (failureCount == 0) {
		std::printf("TestCopyBytes: all checks passed\n");
		return 0;
	}

	std::printf("TestCopyBytes: %d check(s) failed\n", failureCount);
	return 1;
}
