#include <VHAL.h>
#include <Utilities/Latch/Latch.h>
#include <atomic>
#include <cstdio>
#include <thread>
#include <type_traits>

// Host tests of Latch. The sequential cases fix the rules of Set and Take. The threaded cases run a second thread in the place of an
// interrupt: the first sets the latch once per round and waits for the take, so every set has exactly one take; the second sets it in
// a burst, and the counts are bounded by the number of sets.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestLatch.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestLatch.cpp:%d: %s is false\n", line, expression);
	}
}


#define LT_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)
#define LT_TRUE(condition) ExpectTrue(static_cast<bool>(condition), #condition, __LINE__)


// A fresh latch takes false. A set is taken once, and a second take finds it clear.
void TestFreshLatchIsClear() {
	Latch latch;

	LT_TRUE(!latch.Take());
}


void TestSetThenTakeOnce() {
	Latch latch;

	latch.Set();

	LT_TRUE(latch.Take());
	LT_TRUE(!latch.Take());
}


// Two sets before a take are one event: the latch holds a bit, so the take returns true once and the next take finds it clear.
void TestTwoSetsBeforeTakeMakeOneEvent() {
	Latch latch;

	latch.Set();
	latch.Set();

	LT_TRUE(latch.Take());
	LT_TRUE(!latch.Take());
}


void TestSetAfterTakeIsSeen() {
	Latch latch;

	latch.Set();
	LT_TRUE(latch.Take());
	LT_TRUE(!latch.Take());

	latch.Set();
	LT_TRUE(latch.Take());
}


void TestLatchIsNotCopyable() {
	static_assert(!std::is_copy_constructible_v<Latch>, "Latch must not be copyable");
	static_assert(!std::is_copy_assignable_v<Latch>, "Latch must not be copy-assignable");
}


// The lock-free form is the one a host builds, since bool atomics are always lock-free here. The other form is the one a Cortex-M0+
// builds: it takes one critical section per Set and one per Take, so the enter count is the number of calls.
void TestCriticalFormTakesOneSectionPerCall() {
	BasicLatch<false> latch;
	simCriticalEnters = 0;

	latch.Set();
	LT_EQ(simCriticalEnters, 1);
	LT_EQ(simCriticalDepth, 0);

	LT_TRUE(latch.Take());
	LT_EQ(simCriticalEnters, 2);
	LT_EQ(simCriticalDepth, 0);

	LT_TRUE(!latch.Take());
	LT_EQ(simCriticalEnters, 3);
	LT_EQ(simCriticalDepth, 0);
}


void TestCriticalFormHasTheSameRules() {
	BasicLatch<false> latch;

	latch.Set();
	latch.Set();
	LT_TRUE(latch.Take());
	LT_TRUE(!latch.Take());
}


// One set and one take per round, with the producer waiting for the take of its round. Each set is taken exactly once, so the take
// count is the round count and no take is extra. The poll guard only stops a hang: it is far beyond the work of the rounds.
void TestEverySetTakenOnceAcrossThreads() {
	constexpr int rounds = 20000;
	constexpr long long pollGuard = 1000000000LL;

	Latch latch;
	std::atomic<int> acks{0};

	std::thread interrupt([&]() {
		for (int round = 0; round < rounds; round++) {
			latch.Set();
			while (acks.load(std::memory_order_acquire) <= round) {
			}
		}
	});

	int takes = 0;
	long long polls = 0;
	while (takes < rounds && polls < pollGuard) {
		if (latch.Take()) {
			takes++;
			acks.store(takes, std::memory_order_release);
		}
		polls++;
	}
	interrupt.join();

	LT_EQ(takes, rounds);
	LT_TRUE(polls < pollGuard);
	LT_TRUE(!latch.Take());
}


// The producer sets the latch burst times without waiting, then raises done. A take that returns true clears at least one set that
// came after the previous true take, so the true takes are at most the sets: takes <= burst. The consumer reads done before its take,
// so once it has seen done, the last set is in the latch or was cleared by an earlier true take: takes >= 1.
void TestBurstCountsAreBounded() {
	constexpr int burst = 200000;

	Latch latch;
	std::atomic<bool> done{false};

	std::thread interrupt([&]() {
		for (int i = 0; i < burst; i++) {
			latch.Set();
		}
		done.store(true, std::memory_order_release);
	});

	int takes = 0;
	while (takes <= burst) {
		bool finished = done.load(std::memory_order_acquire);
		if (latch.Take()) {
			takes++;
		} else if (finished) {
			break;
		}
	}
	interrupt.join();

	LT_TRUE(takes >= 1);
	LT_TRUE(takes <= burst);
}


}


int main() {
	TestFreshLatchIsClear();
	TestSetThenTakeOnce();
	TestTwoSetsBeforeTakeMakeOneEvent();
	TestSetAfterTakeIsSeen();
	TestLatchIsNotCopyable();
	TestCriticalFormTakesOneSectionPerCall();
	TestCriticalFormHasTheSameRules();
	TestEverySetTakenOnceAcrossThreads();
	TestBurstCountsAreBounded();

	if (failureCount == 0) {
		std::printf("TestLatch: all checks passed\n");
		return 0;
	}
	std::printf("TestLatch: %d check(s) failed\n", failureCount);
	return 1;
}
