#pragma once
// The clock and the timing checks of the host tests of the OS layer. The threads of these tests really run at the same time, so the
// flags they share are atomics, and the time checks have an exact lower bound and an upper bound of 20 times the expected time: the PC
// may be busy, and an upper bound that is tight would fail on a loaded machine.
#include <VhalCheck.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <thread>


namespace HostTest {


using HostClock = std::chrono::steady_clock;


// The whole milliseconds since start.
inline std::int64_t MillisecondsSince(HostClock::time_point start) {
	return std::chrono::duration_cast<std::chrono::milliseconds>(HostClock::now() - start).count();
}


// The upper bound of a wait that is expected to take expectedMs: 20 times the expected time, and at least 50 ms. Windows wakes a wait
// at its timer tick of about 15.6 ms, and a loaded PC adds to that, so a bound of 20 ms for a wait of 1 ms fails there.
inline std::int64_t UpperBoundMs(std::int64_t expectedMs) {
	std::int64_t scaled = 20 * expectedMs;
	return scaled > 50 ? scaled : 50;
}


// Counts a check that the elapsed time lies between the lower and the upper bound. A failure prints the values.
inline void ExpectTime(const char* file, int line, const char* text, std::int64_t elapsedMs, std::int64_t lowerMs, std::int64_t upperMs) {
	VhalCheck::checkCount++;
	if (elapsedMs >= lowerMs && elapsedMs <= upperMs) {
		return;
	}

	VhalCheck::failCount++;
	std::fprintf(stderr, "%s:%d: time check failed: %s = %lld ms, expected %lld to %lld ms\n", file, line, text,
		static_cast<long long>(elapsedMs), static_cast<long long>(lowerMs), static_cast<long long>(upperMs));
}


// Waits until the flag is set or the limit ends. The poll is one millisecond, so the result is near the moment the flag was set.
inline bool WaitForFlag(const std::atomic<bool>& flag, std::chrono::milliseconds limit) {
	HostClock::time_point start = HostClock::now();
	while (!flag.load()) {
		if (HostClock::now() - start >= limit) {
			return false;
		}

		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}

	return true;
}


}


#define HOST_CHECK_TIME(elapsedMs, lowerMs, upperMs) ::HostTest::ExpectTime(__FILE__, __LINE__, #elapsedMs, (elapsedMs), (lowerMs), (upperMs))
