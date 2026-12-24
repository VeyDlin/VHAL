// Host tests of OS::Mutex on the host port: the lock under contention, the time-outs of a held mutex, and the lock of the owner with a
// time-out. The second lock of the owner with no time-out and the unlock by a thread that does not own the mutex abort the program, and
// the death checks in DeathChecks test that. The program ends with std::_Exit, because its threads are detached.

#include <Utilities/DataTypes.h>
#include <OS/Event.h>
#include <OS/Mutex.h>
#include <OS/Rtos.h>

#include <HostTestSupport.h>
#include <VhalCheck.h>

#include <atomic>
#include <chrono>
#include <cstdint>


using namespace std::chrono_literals;
using HostTest::HostClock;


namespace {


// Adds to a counter that is guarded by the mutex, and checks that no other thread is inside the section at the same time.
class CounterWorker: public OS::ThreadStatic<512> {
public:
	OS::Mutex* target = nullptr;
	OS::Event* done = nullptr;
	OS::tEventBits ownBit = 0U;
	int iterations = 0;

	void Execute() override {
		for (int index = 0; index < iterations; index++) {
			target->Lock(OS::Mutex::waitForEver);
			if (insideCount.fetch_add(1) != 0) {
				overlapCount.fetch_add(1);
			}

			counter = counter + 1;
			insideCount.fetch_sub(1);
			target->UnLock();
		}

		done->Signal(ownBit);
	}

	static inline int counter = 0;
	static inline std::atomic<int> insideCount { 0 };
	static inline std::atomic<int> overlapCount { 0 };
};


// Holds the mutex for a while, then releases it. The time of the release is recorded before the unlock.
class Holder: public OS::ThreadStatic<512> {
public:
	OS::Mutex* target = nullptr;
	std::chrono::milliseconds holdTime = 0ms;
	std::atomic<bool> held { false };
	HostClock::time_point releasedAt;

	void Execute() override {
		target->Lock(OS::Mutex::waitForEver);
		held.store(true);
		OS::Rtos::Sleep(holdTime);
		releasedAt = HostClock::now();
		target->UnLock();
	}
};


// The largest tick count goes through milliseconds and back without a cut, so a lock with no time-out waits for the release.
static_assert(std::chrono::duration_cast<OS::TicksPerSecond>(std::chrono::milliseconds(OS::RtosWrapper::waitForEver)).count() == 0xFFFFFFFFU);


OS::Mutex contendedMutex;
OS::Event workersDone(100ms, 0b1111U);
CounterWorker workerOne;
CounterWorker workerTwo;
CounterWorker workerThree;
CounterWorker workerFour;

OS::Mutex heldMutex;
Holder holder;


void TestContendedCounter() {
	constexpr int iterations = 2000;
	CounterWorker* workers[] = { &workerOne, &workerTwo, &workerThree, &workerFour };
	OS::tEventBits bit = 0b1U;
	for (CounterWorker* pWorker : workers) {
		pWorker->target = &contendedMutex;
		pWorker->done = &workersDone;
		pWorker->ownBit = bit;
		pWorker->iterations = iterations;
		OS::Rtos::CreateThread(*pWorker, OS::ThreadPriority::normal, "worker");
		bit = bit << 1U;
	}

	VHAL_CHECK_EQ(workersDone.WaitFor(5000ms, 0b1111U, OS::EventMode::waitAllBits), 0b1111U);
	VHAL_CHECK_EQ(CounterWorker::counter, 4 * iterations);
	VHAL_CHECK_EQ(CounterWorker::overlapCount.load(), 0);
}


// A timed lock of a held mutex returns false at its time-out. The mutex is taken once the holder releases it.
void TestTimedLockOfHeldMutex() {
	holder.target = &heldMutex;
	holder.holdTime = 80ms;
	OS::Rtos::CreateThread(holder, OS::ThreadPriority::normal, "holder");
	VHAL_CHECK(HostTest::WaitForFlag(holder.held, 2000ms));

	HostClock::time_point start = HostClock::now();
	VHAL_CHECK(!heldMutex.Lock(10ms));
	HOST_CHECK_TIME(HostTest::MillisecondsSince(start), 10, HostTest::UpperBoundMs(10));

	VHAL_CHECK(heldMutex.Lock(OS::Mutex::waitForEver));
	VHAL_CHECK(HostClock::now() >= holder.releasedAt);
	heldMutex.UnLock();
}


// A lock of waitForEver waits for the release of a mutex that is held for 150 ms, and does not return at a cut time before it.
void TestForeverLockWaitsForRelease() {
	static OS::Mutex mutex;
	static Holder foreverHolder;
	foreverHolder.target = &mutex;
	foreverHolder.holdTime = 150ms;
	OS::Rtos::CreateThread(foreverHolder, OS::ThreadPriority::normal, "forever-holder");
	VHAL_CHECK(HostTest::WaitForFlag(foreverHolder.held, 2000ms));

	HostClock::time_point start = HostClock::now();
	VHAL_CHECK(mutex.Lock(OS::Mutex::waitForEver));
	std::int64_t waited = HostTest::MillisecondsSince(start);
	VHAL_CHECK(HostClock::now() >= foreverHolder.releasedAt);
	HOST_CHECK_TIME(waited, 100, HostTest::UpperBoundMs(150));
	mutex.UnLock();
}


// A lock with no time-out on a held mutex returns false at once.
void TestNotWaitOnHeldMutex() {
	static OS::Mutex mutex;
	static Holder notWaitHolder;
	notWaitHolder.target = &mutex;
	notWaitHolder.holdTime = 200ms;
	OS::Rtos::CreateThread(notWaitHolder, OS::ThreadPriority::normal, "not-wait");
	VHAL_CHECK(HostTest::WaitForFlag(notWaitHolder.held, 2000ms));

	HostClock::time_point start = HostClock::now();
	VHAL_CHECK(!mutex.Lock(OS::Mutex::notWait));
	HOST_CHECK_TIME(HostTest::MillisecondsSince(start), 0, HostTest::UpperBoundMs(1));
}


// The owner's lock with a time-out returns false at the time-out. The lock is not taken twice: one unlock releases it.
void TestOwnerLockWithTimeOut() {
	static OS::Mutex mutex;
	VHAL_CHECK(mutex.Lock(OS::Mutex::notWait));

	HostClock::time_point start = HostClock::now();
	VHAL_CHECK(!mutex.Lock(10ms));
	HOST_CHECK_TIME(HostTest::MillisecondsSince(start), 10, HostTest::UpperBoundMs(10));

	mutex.UnLock();
	VHAL_CHECK(mutex.Lock(OS::Mutex::notWait));
	mutex.UnLock();
}


}


int main() {
	TestContendedCounter();
	TestTimedLockOfHeldMutex();
	TestNotWaitOnHeldMutex();
	TestForeverLockWaitsForRelease();
	TestOwnerLockWithTimeOut();

	VhalCheck::ExitNow("TestHostMutex");
}
