// Host tests of the threads, the sleeps, the thread signals and the critical section of the OS layer on the C++ standard library. The
// threads run at the same time, so the thread sanitizer checks the synchronisation of the port. The program ends with std::_Exit, because
// its threads are detached and never end.

#include <Utilities/DataTypes.h>
#include <OS/Mutex.h>
#include <OS/CriticalSection.h>
#include <OS/Rtos.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>

#include <HostTestSupport.h>
#include <VhalCheck.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>


using namespace std::chrono_literals;
using HostTest::HostClock;


namespace {


// A depth is in words on this port, so the conversion keeps the number.
static_assert(OS::StackWords(512U) == 512U);


class FlagThread: public OS::ThreadStatic<512> {
public:
	std::atomic<bool> ran { false };

	void Execute() override {
		ran.store(true);
	}
};


// Waits for the thread signals once: after a start delay, with a mask and a time-out. It records what the wait returned, how long it
// took, and what a second wait with no time-out returned.
class SignalWaiter: public OS::ThreadStatic<512> {
public:
	OS::tTaskEventMask mask = 0xFFU;
	std::chrono::milliseconds timeOut = 0ms;
	std::chrono::milliseconds startDelay = 0ms;
	std::atomic<OS::tTaskEventMask> received { 0U };
	std::atomic<OS::tTaskEventMask> second { 0U };
	std::atomic<std::int64_t> waitedMs { -1 };
	std::atomic<bool> finished { false };
	HostClock::time_point finishedAt;

	void Execute() override {
		OS::Rtos::Sleep(startDelay);

		HostClock::time_point start = HostClock::now();
		OS::tTaskEventMask bits = WaitForSignal(timeOut, mask);
		waitedMs.store(HostTest::MillisecondsSince(start));
		received.store(bits);

		second.store(WaitForSignal(0ms, 0xFFU));
		finishedAt = HostClock::now();
		finished.store(true);
	}
};


// Sleeps five periods of 10 ms from the time it starts, then records that it finished.
class PeriodicThread: public OS::ThreadStatic<512> {
public:
	std::atomic<bool> finished { false };

	void Execute() override {
		for (int period = 0; period < 5; period++) {
			SleepUntil(10ms);
		}
		finished.store(true);
	}
};


// Enters a critical section once it starts. The test holds the section on the main thread and checks that this thread does not enter.
class SectionEnterer: public OS::ThreadStatic<512> {
public:
	std::atomic<bool> entered { false };

	void Execute() override {
		OS::CriticalSection section;
		entered.store(true);
	}
};


// Waits for a signal that never comes, with no time-out, and ends.
class ShortThread: public OS::ThreadStatic<128> {
public:
	std::atomic<bool> ended { false };

	void Execute() override {
		static_cast<void>(WaitForSignal(0ms, 0xFFU));
		ended.store(true);
	}
};


std::array<ShortThread, 300> shortThreads;
FlagThread flagThread;
FlagThread unstartedThread;
SignalWaiter signalBefore;
SignalWaiter signalDuring;
SignalWaiter zeroWait;
SignalWaiter oneMsWait;
SignalWaiter foreverWait;
SignalWaiter maskedWait;
SectionEnterer sectionEnterer;
PeriodicThread periodic;


void TestThreadRuns() {
	OS::Rtos::CreateThread(flagThread, OS::ThreadPriority::normal, "flag");

	VHAL_CHECK(HostTest::WaitForFlag(flagThread.ran, 2000ms));
}


void TestSleepDuration() {
	HostClock::time_point start = HostClock::now();
	OS::Rtos::Sleep(20ms);
	std::int64_t elapsed = HostTest::MillisecondsSince(start);

	HOST_CHECK_TIME(elapsed, 20, HostTest::UpperBoundMs(20));
}


void TestSleepOneMs() {
	HostClock::time_point start = HostClock::now();
	OS::Rtos::Sleep(1ms);
	std::int64_t elapsed = HostTest::MillisecondsSince(start);

	HOST_CHECK_TIME(elapsed, 1, HostTest::UpperBoundMs(1));
}


// A signal sent before the thread waits is kept until the wait: the wait returns at once with the bits.
void TestSignalBeforeWait() {
	signalBefore.mask = 0b10U;
	signalBefore.timeOut = 1000ms;
	signalBefore.startDelay = 30ms;
	OS::Rtos::CreateThread(signalBefore, OS::ThreadPriority::normal, "before");
	signalBefore.Signal(0b11U);

	VHAL_CHECK(HostTest::WaitForFlag(signalBefore.finished, 2000ms));
	VHAL_CHECK_EQ(signalBefore.received.load(), 0b10U);
	VHAL_CHECK_EQ(signalBefore.second.load(), 0U);
	HOST_CHECK_TIME(signalBefore.waitedMs.load(), 0, HostTest::UpperBoundMs(1));
}


// A signal sent during the wait ends it at once, not at its time-out, and the wait returns the bits. The second wait gets nothing,
// because the first one consumed the bits.
void TestSignalDuringWait() {
	signalDuring.mask = 0b10U;
	signalDuring.timeOut = 1000ms;
	signalDuring.startDelay = 0ms;
	OS::Rtos::CreateThread(signalDuring, OS::ThreadPriority::normal, "during");
	OS::Rtos::Sleep(10ms);

	HostClock::time_point signalAt = HostClock::now();
	signalDuring.Signal(0b10U);
	VHAL_CHECK(HostTest::WaitForFlag(signalDuring.finished, 2000ms));

	VHAL_CHECK_EQ(signalDuring.received.load(), 0b10U);
	VHAL_CHECK_EQ(signalDuring.second.load(), 0U);
	VHAL_CHECK(signalDuring.finishedAt >= signalAt);
	std::int64_t afterSignal = std::chrono::duration_cast<std::chrono::milliseconds>(signalDuring.finishedAt - signalAt).count();
	HOST_CHECK_TIME(afterSignal, 0, HostTest::UpperBoundMs(10));
}


// A wait with no time-out returns at once when nothing is signalled.
void TestZeroTimeOut() {
	zeroWait.mask = 0xFFU;
	zeroWait.timeOut = 0ms;
	OS::Rtos::CreateThread(zeroWait, OS::ThreadPriority::normal, "zero");

	VHAL_CHECK(HostTest::WaitForFlag(zeroWait.finished, 2000ms));
	VHAL_CHECK_EQ(zeroWait.received.load(), 0U);
	HOST_CHECK_TIME(zeroWait.waitedMs.load(), 0, HostTest::UpperBoundMs(1));
}


void TestOneMsTimeOut() {
	oneMsWait.mask = 0xFFU;
	oneMsWait.timeOut = 1ms;
	OS::Rtos::CreateThread(oneMsWait, OS::ThreadPriority::normal, "one");

	VHAL_CHECK(HostTest::WaitForFlag(oneMsWait.finished, 2000ms));
	VHAL_CHECK_EQ(oneMsWait.received.load(), 0U);
	HOST_CHECK_TIME(oneMsWait.waitedMs.load(), 1, HostTest::UpperBoundMs(1));
}


// A wait with no time-out ends by the signal, however long it takes.
void TestForeverWait() {
	foreverWait.mask = 0xFFU;
	foreverWait.timeOut = OS::Mutex::waitForEver;
	OS::Rtos::CreateThread(foreverWait, OS::ThreadPriority::normal, "forever");
	OS::Rtos::Sleep(30ms);

	HostClock::time_point signalAt = HostClock::now();
	foreverWait.Signal(0b1000U);
	VHAL_CHECK(HostTest::WaitForFlag(foreverWait.finished, 2000ms));

	VHAL_CHECK_EQ(foreverWait.received.load(), 0b1000U);
	VHAL_CHECK(foreverWait.finishedAt >= signalAt);
}


// A signal that is outside the mask wakes the wait, which returns 0, and it is consumed: the second wait finds nothing.
void TestSignalOutsideMask() {
	maskedWait.mask = 0b001U;
	maskedWait.timeOut = 1000ms;
	OS::Rtos::CreateThread(maskedWait, OS::ThreadPriority::normal, "masked");
	OS::Rtos::Sleep(10ms);

	maskedWait.Signal(0b100U);
	VHAL_CHECK(HostTest::WaitForFlag(maskedWait.finished, 2000ms));

	VHAL_CHECK_EQ(maskedWait.received.load(), 0U);
	VHAL_CHECK_EQ(maskedWait.second.load(), 0U);
	HOST_CHECK_TIME(maskedWait.waitedMs.load(), 0, HostTest::UpperBoundMs(10));
}


// A periodic thread wakes at its period, not after it: five periods of 10 ms take 50 ms. The wake times are whole milliseconds, so the
// first period may begin up to 1 ms before the thread was created, and the lower bound allows for that.
void TestSleepUntilPeriods() {
	periodic.finished.store(false);
	HostClock::time_point start = HostClock::now();
	OS::Rtos::CreateThread(periodic, OS::ThreadPriority::normal, "period");

	VHAL_CHECK(HostTest::WaitForFlag(periodic.finished, 2000ms));
	std::int64_t elapsed = HostTest::MillisecondsSince(start);
	HOST_CHECK_TIME(elapsed, 49, HostTest::UpperBoundMs(50));
}


// Threads that end at once, one after another. The end of a thread frees what the thread library keeps for it, and a mistake there spoils the
// heap or the records of the threads that run: on Windows the program then crashes or hangs, here or in a later check.
void TestManyShortThreads() {
	for (ShortThread &thread : shortThreads) {
		OS::Rtos::CreateThread(thread, OS::ThreadPriority::normal, "short");
	}

	uint32 ended = 0U;
	for (const ShortThread &thread : shortThreads) {
		ended += HostTest::WaitForFlag(thread.ended, 5000ms) ? 1U : 0U;
	}

	VHAL_CHECK_EQ(ended, static_cast<uint32>(shortThreads.size()));
}


// The host threads run on the host's own stacks, which the port does not measure. The count is notSupported for a thread that has run, and
// for one that was never created.
void TestUnusedStackNotSupported() {
	Result<uint32> started = flagThread.GetUnusedStackBytes();
	VHAL_CHECK(started.IsErr());
	VHAL_CHECK(started.Error() == ResultStatus::notSupported);

	Result<uint32> unstarted = unstartedThread.GetUnusedStackBytes();
	VHAL_CHECK(unstarted.IsErr());
	VHAL_CHECK(unstarted.Error() == ResultStatus::notSupported);
}


// A critical section keeps another thread out until the section ends.
void TestCriticalSectionExcludes() {
	{
		OS::CriticalSection section;
		OS::Rtos::CreateThread(sectionEnterer, OS::ThreadPriority::normal, "section");
		OS::Rtos::Sleep(20ms);
		VHAL_CHECK(!sectionEnterer.entered.load());
	}

	VHAL_CHECK(HostTest::WaitForFlag(sectionEnterer.entered, 2000ms));
}


}


int main() {
	TestManyShortThreads();
	TestThreadRuns();
	TestSleepDuration();
	TestSleepOneMs();
	TestSignalBeforeWait();
	TestSignalDuringWait();
	TestZeroTimeOut();
	TestOneMsTimeOut();
	TestForeverWait();
	TestSignalOutsideMask();
	TestSleepUntilPeriods();
	TestUnusedStackNotSupported();
	TestCriticalSectionExcludes();

	VhalCheck::ExitNow("TestHostThreads");
}
