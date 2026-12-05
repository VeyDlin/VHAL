#include <VHAL.h>
#include <Utilities/Time/WaitFor.h>
#include <cstdio>

// Host tests of WaitFor. The clock is simClockMs, which each case sets and moves. The RTOS hook advances the clock by the delay it is
// given, so each yield is one millisecond of the test clock. A case checks the result, the predicate calls and the DelayMs calls.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestWaitFor.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define WF_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


// Sets the clock, clears the counters, and installs the hook that advances the clock by each delay.
void ResetClock(uint64 start) {
	simClockMs = start;
	simDelayCalls = 0;
	simLastDelay = 0;
	System::rtosDelayMsHandle = [](uint32 delay) -> bool {
		simClockMs = simClockMs + delay;
		return true;
	};
}


void TestAlreadyTrueReturnsAtOnce() {
	ResetClock(100);
	int calls = 0;

	bool held = WaitFor([&]() -> bool {
		calls++;
		return true;
	}, 50);

	WF_EQ(held, 1);
	WF_EQ(calls, 1);
	WF_EQ(simDelayCalls, 0);
	WF_EQ(simClockMs, 100);
}


void TestZeroMsPollsOnce() {
	ResetClock(100);
	int calls = 0;

	bool held = WaitFor([&]() -> bool {
		calls++;
		return false;
	}, 0);

	WF_EQ(held, 0);
	WF_EQ(calls, 1);
	WF_EQ(simDelayCalls, 0);
	WF_EQ(simClockMs, 100);
}


// The predicate is never true. The clock starts at 1000 and the limit is 10 ms: the wait polls at 1000, 1001, ..., 1010, so 11 calls,
// with one yield of 1 ms between two polls, so 10 yields, and it gives up at 1010.
void TestTimeoutInMilliseconds() {
	ResetClock(1000);
	int calls = 0;

	bool held = WaitForYield([&]() -> bool {
		calls++;
		return false;
	}, 10);

	WF_EQ(held, 0);
	WF_EQ(calls, 11);
	WF_EQ(simDelayCalls, 10);
	WF_EQ(simLastDelay, 1);
	WF_EQ(simClockMs, 1010);
}


// The predicate turns true when the clock reaches 1005. Polls at 1000..1005 are six calls, with five yields before the true one.
void TestPredicateTrueBeforeLimit() {
	ResetClock(1000);
	int calls = 0;

	bool held = WaitForYield([&]() -> bool {
		calls++;
		return simClockMs >= 1005;
	}, 10);

	WF_EQ(held, 1);
	WF_EQ(calls, 6);
	WF_EQ(simDelayCalls, 5);
	WF_EQ(simClockMs, 1005);
}


// The clock starts 5 ms short of 2^32 and the limit is 10 ms, so the end lies past the 32-bit wrap. The wait polls at 11 points and gives
// up at start + 10, as it does before the wrap.
void TestNoWrapAcrossThirtyTwoBits() {
	const uint64 start = (static_cast<uint64>(1) << 32) - 5;
	ResetClock(start);
	int calls = 0;

	bool held = WaitForYield([&]() -> bool {
		calls++;
		return false;
	}, 10);

	WF_EQ(held, 0);
	WF_EQ(calls, 11);
	WF_EQ(simDelayCalls, 10);
	WF_EQ(simClockMs, start + 10);
}


// The predicate is true only after the clock has passed 2^32, and the limit is large enough to reach it. The wait must see it.
void TestPredicateTrueAfterThirtyTwoBits() {
	const uint64 start = (static_cast<uint64>(1) << 32) - 3;
	ResetClock(start);

	bool held = WaitForYield([&]() -> bool {
		return simClockMs >= (static_cast<uint64>(1) << 32) + 2;
	}, 10);

	WF_EQ(held, 1);
	WF_EQ(simClockMs, (static_cast<uint64>(1) << 32) + 2);
}


// With an RTOS hook set, every yield goes through DelayMs: the hook sees a delay of one millisecond each time, and the count of DelayMs
// calls matches the count of yields. The clock is 0, the limit 3: polls at 0..3 are four calls, with three yields between them.
void TestHookYieldsThroughDelayMs() {
	ResetClock(0);

	bool held = WaitForYield([&]() -> bool {
		return false;
	}, 3);

	WF_EQ(held, 0);
	WF_EQ(simDelayCalls, 3);
	WF_EQ(simLastDelay, 1);
	WF_EQ(simClockMs, 3);
}


// WaitFor never yields: with a hook set, it polls back to back and never calls DelayMs or the hook. The predicate moves the clock by
// 1 ms on each call, as the time that passes while the port polls. From 0 with a limit of 3, there are three calls and no yield.
void TestWaitForNeverYields() {
	ResetClock(0);
	int calls = 0;

	bool held = WaitFor([&]() -> bool {
		calls++;
		simClockMs = simClockMs + 1;
		return false;
	}, 3);

	WF_EQ(held, 0);
	WF_EQ(calls, 3);
	WF_EQ(simDelayCalls, 0);
	WF_EQ(simClockMs, 3);
}


// WaitForYield with no hook set does not call DelayMs: it polls back to back, as WaitFor does. The same clock as the case above.
void TestYieldWithoutHookPollsWithoutDelay() {
	ResetClock(0);
	System::rtosDelayMsHandle = nullptr;
	int calls = 0;

	bool held = WaitForYield([&]() -> bool {
		calls++;
		simClockMs = simClockMs + 1;
		return false;
	}, 3);

	WF_EQ(held, 0);
	WF_EQ(calls, 3);
	WF_EQ(simDelayCalls, 0);
	WF_EQ(simClockMs, 3);
}


// With no hook, the wait does not call DelayMs at all: it polls back to back, as on bare metal. The predicate stands for the time that
// passes while the port polls, so it moves the clock by 1 ms on each call. From 0 with a limit of 3: the calls at clock 0, 1 and 2 are
// three calls, and the check after the third finds the limit passed at 3, so the clock stops at 3.
void TestNoHookPollsWithoutDelay() {
	ResetClock(0);
	System::rtosDelayMsHandle = nullptr;
	int calls = 0;

	bool held = WaitFor([&]() -> bool {
		calls++;
		simClockMs = simClockMs + 1;
		return false;
	}, 3);

	WF_EQ(held, 0);
	WF_EQ(calls, 3);
	WF_EQ(simDelayCalls, 0);
	WF_EQ(simClockMs, 3);
}


}


int main() {
	TestAlreadyTrueReturnsAtOnce();
	TestZeroMsPollsOnce();
	TestTimeoutInMilliseconds();
	TestPredicateTrueBeforeLimit();
	TestNoWrapAcrossThirtyTwoBits();
	TestPredicateTrueAfterThirtyTwoBits();
	TestHookYieldsThroughDelayMs();
	TestWaitForNeverYields();
	TestYieldWithoutHookPollsWithoutDelay();
	TestNoHookPollsWithoutDelay();

	if (failureCount == 0) {
		std::printf("TestWaitFor: all checks passed\n");
		return 0;
	}
	std::printf("TestWaitFor: %d check(s) failed\n", failureCount);
	return 1;
}
