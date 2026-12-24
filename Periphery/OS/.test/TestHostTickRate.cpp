// Host tests of the port at 100 ticks per second (VHAL_RTOS_HOST_TICK_HZ=100, set by the CMake file of this folder). A time-out is cut to
// whole ticks, as the generic classes cut it, so a wait shorter than a tick is no wait at all and a longer one ends at the tick it reaches.
// The program ends with std::_Exit, because its threads are detached.

#include <Utilities/DataTypes.h>
#include <OS/Event.h>
#include <OS/Mutex.h>
#include <OS/Rtos.h>

#include <HostTestSupport.h>
#include <VhalCheck.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <ratio>
#include <type_traits>

#if defined(_WIN32)
	#define WIN32_LEAN_AND_MEAN
	#include <windows.h>
	#include <timeapi.h>
#endif


using namespace std::chrono_literals;
using HostTest::HostClock;


static_assert(std::is_same_v<OS::TicksPerSecond::period, std::ratio<1, 100>>, "the tick rate of this test is 100 per second");


namespace {


// The FreeRTOS port at 100 Hz has ticks of duration<TickType_t, ratio<portTICK_PERIOD_MS, 1000>> with portTICK_PERIOD_MS 10, and its
// waitForEver is portMAX_DELAY in those ticks (Periphery/OS/Port/FreeRTOS/Wrapper.h:55 and :59). The same types, written here, must go
// through milliseconds and back to the same count, because Mutex::waitForEver is a millisecond constant.
using FreeRtosTicks = std::chrono::duration<std::uint32_t, std::ratio<10, 1000>>;
static_assert(std::is_convertible_v<FreeRtosTicks, std::chrono::milliseconds>);
static_assert(std::chrono::milliseconds(FreeRtosTicks(0xFFFFFFFFU)).count() == 42949672950LL);
static_assert(std::chrono::duration_cast<FreeRtosTicks>(std::chrono::milliseconds(42949672950LL)).count() == 0xFFFFFFFFU);

// The host port at this rate: the same round trip, from its own waitForEver.
static_assert(std::chrono::milliseconds(OS::RtosWrapper::waitForEver).count() == 42949672950LL);
static_assert(std::chrono::duration_cast<OS::TicksPerSecond>(std::chrono::milliseconds(42949672950LL)).count() == 0xFFFFFFFFU);


// A holder of a mutex that keeps it for a while, for the lock of waitForEver.
class LongHolder: public OS::ThreadStatic<512> {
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


OS::Mutex longMutex;
LongHolder longHolder;


// At 100 ticks per second, a lock of waitForEver waits for the release of a mutex held for 150 ms: 15 ticks, and the wait does not end at a
// time that was cut.
void TestForeverLockAt100Hz() {
	longHolder.target = &longMutex;
	longHolder.holdTime = 150ms;
	OS::Rtos::CreateThread(longHolder, OS::ThreadPriority::normal, "long-holder");
	VHAL_CHECK(HostTest::WaitForFlag(longHolder.held, 2000ms));

	HostClock::time_point start = HostClock::now();
	VHAL_CHECK(longMutex.Lock(OS::Mutex::waitForEver));
	std::int64_t waited = HostTest::MillisecondsSince(start);
	VHAL_CHECK(HostClock::now() >= longHolder.releasedAt);
	HOST_CHECK_TIME(waited, 100, HostTest::UpperBoundMs(150));
	longMutex.UnLock();
}


// The cut is the generic conversion: a millisecond count is divided by the tick length, and the remainder is dropped.
void TestTimeOutsAreCutToTicks() {
	VHAL_CHECK_EQ(std::chrono::duration_cast<OS::TicksPerSecond>(0ms).count(), 0U);
	VHAL_CHECK_EQ(std::chrono::duration_cast<OS::TicksPerSecond>(9ms).count(), 0U);
	VHAL_CHECK_EQ(std::chrono::duration_cast<OS::TicksPerSecond>(15ms).count(), 1U);
	VHAL_CHECK_EQ(std::chrono::duration_cast<OS::TicksPerSecond>(25ms).count(), 2U);
	VHAL_CHECK_EQ(std::chrono::duration_cast<OS::TicksPerSecond>(OS::Mutex::waitForEver).count(), 0xFFFFFFFFU);
}


// A wait of 9 ms is no wait: it is cut to 0 ticks, so the call returns at once, with no bits.
void TestShortWaitIsNoWait() {
	OS::Event event(100ms, 0b1U);

	HostClock::time_point start = HostClock::now();
	VHAL_CHECK_EQ(event.WaitFor(9ms, 0b1U), 0U);
	HOST_CHECK_TIME(HostTest::MillisecondsSince(start), 0, HostTest::UpperBoundMs(10));
}


// A wait of 15 ms is one tick, which is 10 ms: the wait ends at the tick, not before it.
void TestWaitEndsAtTheTick() {
	OS::Event event(100ms, 0b1U);

	HostClock::time_point start = HostClock::now();
	VHAL_CHECK_EQ(event.WaitFor(15ms, 0b1U), 0U);
	std::int64_t elapsed = HostTest::MillisecondsSince(start);
	HOST_CHECK_TIME(elapsed, 10, HostTest::UpperBoundMs(10));
}


void TestSleepIsCutToTicks() {
	HostClock::time_point start = HostClock::now();
	OS::Rtos::Sleep(25ms);
	HOST_CHECK_TIME(HostTest::MillisecondsSince(start), 20, HostTest::UpperBoundMs(20));
}


}


// Windows wakes a wait at its timer tick, which is 15.6 ms by default. A 1 ms timer resolution is asked for here, so that a wait of one
// tick (10 ms) and a wait of one millisecond can be told apart. The timer resolution ends with the program.
int main() {
#if defined(_WIN32)
	timeBeginPeriod(1);
#endif

	TestTimeOutsAreCutToTicks();
	TestForeverLockAt100Hz();
	TestShortWaitIsNoWait();
	TestWaitEndsAtTheTick();
	TestSleepIsCutToTicks();

	VhalCheck::ExitNow("TestHostTickRate");
}
