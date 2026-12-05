#include <VHAL.h>
#include <Utilities/Buffer/RingBuffer.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>


// One writer thread and one reader thread share a singleWriterOverwrite ring. The writer pushes the values 1, 2, 3, ... in order, and
// the reader checks the window while it is written. The contract of the mode:
//   - an element is always a whole pushed value, never a mix of two;
//   - a value is never older than its place in the window when the read began;
//   - after the writer stops, the window is exact.
// A read that makes no progress for 30 seconds fails the test, so a broken ring stops it instead of hanging it.


namespace {


int failureCount = 0;

constexpr uint32 pushCount = 400000;
constexpr std::chrono::seconds waitLimit(30);


void Fail(int line, const char *what, double value, double bound) {
	failureCount++;
	std::fprintf(stderr, "TestRingOverwriteThreads.cpp:%d: %s %.9g, bound %.9g\n", line, what, value, bound);
}


template <uint16 Size>
void CheckWindowUnderWrites() {
	RingBuffer<uint32, Size, Memory::Inside, RingAccess::singleWriterOverwrite> ring;
	std::atomic<bool> done{false};
	std::atomic<uint32> started{0};

	std::thread writer([&]() {
		for (uint32 value = 1; value <= pushCount; value++) {
			ring.Push(value);
			started.store(value, std::memory_order_release);
		}
		done.store(true, std::memory_order_release);
	});

	uint32 windowsRead = 0;
	uint32 valuesChecked = 0;
	std::chrono::steady_clock::time_point lastProgress = std::chrono::steady_clock::now();
	while (!done.load(std::memory_order_acquire)) {
		// Wait until the window is full, so every place holds a pushed value.
		if (started.load(std::memory_order_acquire) < Size) {
			if (std::chrono::steady_clock::now() - lastProgress > waitLimit) {
				failureCount++;
				std::fprintf(stderr, "TestRingOverwriteThreads.cpp:%d: the writer made no progress\n", __LINE__);
				break;
			}
			std::this_thread::yield();
			continue;
		}

		uint32 before = started.load(std::memory_order_acquire);
		for (uint16 index = 0; index < Size; index++) {
			// index is the place in the window, 0 is the oldest of the newest Size values.
			uint32 value = ring.Newest(static_cast<uint16>(Size - 1 - index));
			// The place of index in the window when the read began is before - Size + index + 1 (values count from 1).
			double oldest = static_cast<double>(before) - static_cast<double>(Size) + static_cast<double>(index) + 1.0;
			if (static_cast<double>(value) < oldest) {
				Fail(__LINE__, "sample older than its window place", static_cast<double>(value), oldest);
			}
			if (value > pushCount) {
				Fail(__LINE__, "sample is not a pushed value", static_cast<double>(value), static_cast<double>(pushCount));
			}
			valuesChecked++;
		}
		windowsRead++;
		lastProgress = std::chrono::steady_clock::now();
	}
	writer.join();

	// After the writer is done, the window is exact.
	for (uint16 index = 0; index < Size; index++) {
		double expected = static_cast<double>(pushCount) - static_cast<double>(Size) + static_cast<double>(index) + 1.0;
		uint32 value = ring.Newest(static_cast<uint16>(Size - 1 - index));
		if (static_cast<double>(value) != expected) {
			Fail(__LINE__, "final window", static_cast<double>(value), expected);
		}
	}

	std::printf("singleWriterOverwrite %u under writes: %u windows, %u samples checked, final window exact\n",
		static_cast<unsigned>(Size),
		static_cast<unsigned>(windowsRead),
		static_cast<unsigned>(valuesChecked)
	);
}


}


int main() {
	CheckWindowUnderWrites<256>();
	CheckWindowUnderWrites<16>();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRingOverwriteThreads: %d failure(s)\n", failureCount);
		return 1;
	}

	std::printf("TestRingOverwriteThreads: all checks passed\n");
	return 0;
}
