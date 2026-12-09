#include <VHAL.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <array>
#include <cstddef>
#include <cstdio>

// CopyBytes against a byte-by-byte reference, for every length from 0 to 70 and every offset of the source and the destination from 0
// to 3, so that both the same-alignment and the different-alignment paths run at every head and tail length. The guard bytes around
// the destination must stay as they were. A random run of lengths and offsets follows, with a fixed seed.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestCopyBytes.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define CB_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


constexpr std::size_t bufferSize = 128;
constexpr std::size_t guardSize = 8;
constexpr uint8 guardValue = 0xA5U;


// Fills a source with a pattern that differs at every index, so a copy from a wrong offset cannot match by chance.
void FillPattern(std::array<uint8, bufferSize>& source, std::size_t seed) {
	for (std::size_t index = 0; index < source.size(); index++) {
		source[index] = static_cast<uint8>((index * 37U + seed * 11U + 5U) & 0xFFU);
	}
}


// Copies the same bytes with a loop, so the reference does not depend on the function under test.
void ReferenceCopy(std::array<uint8, bufferSize>& to, std::size_t toOffset, const std::array<uint8, bufferSize>& from, std::size_t fromOffset, std::size_t count) {
	for (std::size_t index = 0; index < count; index++) {
		to[toOffset + index] = from[fromOffset + index];
	}
}


void CheckCopy(std::size_t toOffset, std::size_t fromOffset, std::size_t count, std::size_t seed) {
	alignas(4) std::array<uint8, bufferSize> source{};
	alignas(4) std::array<uint8, bufferSize> destination{};
	alignas(4) std::array<uint8, bufferSize> expected{};

	FillPattern(source, seed);
	destination.fill(guardValue);
	expected.fill(guardValue);

	const std::size_t destinationStart = guardSize + toOffset;
	const std::size_t sourceStart = guardSize + fromOffset;

	CopyBytes(destination.data() + destinationStart, source.data() + sourceStart, count);
	ReferenceCopy(expected, destinationStart, source, sourceStart, count);

	for (std::size_t index = 0; index < destination.size(); index++) {
		if (destination[index] != expected[index]) {
			CB_EQ(destination[index], expected[index]);
			return;
		}
	}
}


void TestEveryLengthAndOffset() {
	for (std::size_t length = 0; length <= 70; length++) {
		for (std::size_t toOffset = 0; toOffset < 4; toOffset++) {
			for (std::size_t fromOffset = 0; fromOffset < 4; fromOffset++) {
				CheckCopy(toOffset, fromOffset, length, length + toOffset + fromOffset);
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
		const std::size_t toOffset = (state >> 8) % 4U;
		state = state * 1103515245U + 12345U;
		const std::size_t fromOffset = (state >> 8) % 4U;
		CheckCopy(toOffset, fromOffset, length, round);
	}
}


}


int main() {
	TestEveryLengthAndOffset();
	TestZeroCountCopiesNothing();
	TestRandomLengthsAndOffsets();

	if (failureCount == 0) {
		std::printf("TestCopyBytes: all checks passed\n");
		return 0;
	}

	std::printf("TestCopyBytes: %d check(s) failed\n", failureCount);
	return 1;
}
