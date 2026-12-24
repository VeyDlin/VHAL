// Host test of OS::Timer on the host port. The timer's thread suspends itself until Start resumes it, and Stop leaves it suspended. The
// generic ITimer keeps its state in a plain field that Start and Stop write from another thread, so the thread sanitizer reports that
// field (Timer.h), not the port. The program ends with std::_Exit, because its thread is detached.

#include <Utilities/DataTypes.h>
#include <OS/Rtos.h>
#include <OS/Timer.h>

#include <HostTestSupport.h>
#include <VhalCheck.h>

#include <atomic>
#include <chrono>


using namespace std::chrono_literals;


namespace {


std::atomic<int> timerExpiries { 0 };
OS::TimerHandleStatic<512> ticker;


// The timer runs its callback every 10 ms until it is stopped. In 55 ms it runs at most five times; a sleep on Windows can last longer
// than its time, so the lower bound is two. After Stop the count does not change: the thread is suspended, and it runs no callback.
void TestTimerAutoReload() {
	ticker.interval = 10ms;
	ticker.autoReload = true;
	ticker.onTick = []() {
		timerExpiries.fetch_add(1);
	};
	OS::Rtos::CreateThread(ticker, OS::ThreadPriority::normal, "ticker");
	ticker.Start();
	OS::Rtos::Sleep(55ms);
	ticker.Stop();

	// A callback that was running at the stop ends within the sleep, and the thread then stays suspended.
	OS::Rtos::Sleep(30ms);
	int ticks = timerExpiries.load();
	VHAL_CHECK(ticks >= 2);
	VHAL_CHECK(ticks <= 6);

	OS::Rtos::Sleep(30ms);
	VHAL_CHECK_EQ(timerExpiries.load(), ticks);
}


}


int main() {
	TestTimerAutoReload();

	VhalCheck::ExitNow("TestHostTimer");
}
