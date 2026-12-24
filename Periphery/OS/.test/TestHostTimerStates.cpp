// Host tests of the states of OS::Timer: the calls Start, Stop and Restart from the test thread, from inside Execute(), and from an
// interrupt, and a stream of starts that must never be lost. Every scenario has its own timer, because its thread lives as long as the
// program. The timer's callback runs on the timer's thread. A scenario that needs a call during Execute() blocks the first run on a gate
// that the test opens after the call. The program ends with std::_Exit, because its threads are detached.

#include <Utilities/DataTypes.h>
#include <OS/Rtos.h>
#include <OS/Timer.h>

#include <HostTestSupport.h>
#include <VhalCheck.h>

#include <atomic>
#include <chrono>
#include <cstdint>


using namespace std::chrono_literals;
using HostTest::HostClock;


namespace {


// Waits until the counter reaches the target, or the limit ends.
bool WaitForCount(const std::atomic<int>& counter, int target, std::chrono::milliseconds limit) {
	HostClock::time_point start = HostClock::now();
	while (counter.load() < target) {
		if (HostClock::now() - start >= limit) {
			return false;
		}

		OS::Rtos::Sleep(1ms);
	}

	return true;
}


// Blocks the caller until the gate opens. The gate is opened by the test thread.
void WaitForGate(const std::atomic<bool>& gate) {
	while (!gate.load()) {
		OS::Rtos::Sleep(1ms);
	}
}


// Scenario: a one-shot timer whose Execute calls Start on its own timer while it runs. Start does nothing while the timer runs, so the
// one-shot timer ends after its one run.
std::atomic<int> startDuringRunCount { 0 };
OS::TimerHandleStatic<512> startDuringRun;


// Scenario: a one-shot timer. The first run is blocked. The test calls Stop, then Start, while the run is blocked. The run ends and the
// timer runs once more, because the Start came after the Stop.
std::atomic<int> stopStartCount { 0 };
std::atomic<bool> stopStartInside { false };
std::atomic<bool> stopStartGate { false };
OS::TimerHandleStatic<512> stopStart;


// Scenario: a one-shot timer. The first run is blocked. The test calls Stop, and the run ends. The timer does not run again.
std::atomic<int> stopDuringCount { 0 };
std::atomic<bool> stopDuringInside { false };
std::atomic<bool> stopDuringGate { false };
OS::TimerHandleStatic<512> stopDuring;


// Scenario: a one-shot timer. The first run is blocked. The test calls Restart, and the run ends. The timer runs again, once.
std::atomic<int> restartDuringCount { 0 };
std::atomic<bool> restartDuringInside { false };
std::atomic<bool> restartDuringGate { false };
OS::TimerHandleStatic<512> restartDuring;


// Scenario: an auto-reload timer. The first run is blocked. The test calls Stop, and the run ends. The timer does not run again.
std::atomic<int> autoStopCount { 0 };
std::atomic<bool> autoStopInside { false };
std::atomic<bool> autoStopGate { false };
OS::TimerHandleStatic<512> autoStop;


// Scenario: an auto-reload timer. The first run is blocked. The test calls Restart, and the run ends. The timer goes on running.
std::atomic<int> autoRestartCount { 0 };
std::atomic<bool> autoRestartInside { false };
std::atomic<bool> autoRestartGate { false };
OS::TimerHandleStatic<512> autoRestart;


// Scenario: an auto-reload timer whose first run calls Start while it runs. The call does nothing, and the timer goes on running.
std::atomic<int> autoStartCount { 0 };
OS::TimerHandleStatic<512> autoStart;


// Scenario: a stopped timer that gets Restart. Nothing runs, and a later Start runs it once.
std::atomic<int> idleRestartCount { 0 };
OS::TimerHandleStatic<512> idleRestart;


// Scenario: a one-shot timer started from an interrupt, and an auto-reload timer stopped from an interrupt.
std::atomic<int> isrStartCount { 0 };
OS::TimerHandleStatic<512> isrStart;
std::atomic<int> isrStopCount { 0 };
OS::TimerHandleStatic<512> isrStop;


// Scenario: a one-shot timer started over and over from the test thread. Every start that finds the timer stopped must run it, so the
// count of runs follows the starts one for one.
std::atomic<int> raceCount { 0 };
OS::TimerHandleStatic<512> raceTimer;


void TestStartDuringRunIsIgnored() {
	startDuringRun.interval = 5ms;
	startDuringRun.autoReload = false;
	startDuringRun.onTick = []() {
		if (startDuringRunCount.fetch_add(1) == 0) {
			startDuringRun.Start();
		}
	};
	OS::Rtos::CreateThread(startDuringRun, OS::ThreadPriority::normal, "start-during");
	startDuringRun.Start();

	VHAL_CHECK(WaitForCount(startDuringRunCount, 1, 2000ms));
	OS::Rtos::Sleep(60ms);
	VHAL_CHECK_EQ(startDuringRunCount.load(), 1);
}


void TestOneShotStopThenStartDuringRun() {
	stopStart.interval = 5ms;
	stopStart.autoReload = false;
	stopStart.onTick = []() {
		if (stopStartCount.fetch_add(1) == 0) {
			stopStartInside.store(true);
			WaitForGate(stopStartGate);
		}
	};
	OS::Rtos::CreateThread(stopStart, OS::ThreadPriority::normal, "stop-start");
	stopStart.Start();
	VHAL_CHECK(HostTest::WaitForFlag(stopStartInside, 2000ms));

	stopStart.Stop();
	stopStart.Start();
	stopStartGate.store(true);

	VHAL_CHECK(WaitForCount(stopStartCount, 2, 2000ms));
	OS::Rtos::Sleep(60ms);
	VHAL_CHECK_EQ(stopStartCount.load(), 2);
}


void TestOneShotStopDuringRun() {
	stopDuring.interval = 5ms;
	stopDuring.autoReload = false;
	stopDuring.onTick = []() {
		if (stopDuringCount.fetch_add(1) == 0) {
			stopDuringInside.store(true);
			WaitForGate(stopDuringGate);
		}
	};
	OS::Rtos::CreateThread(stopDuring, OS::ThreadPriority::normal, "stop-during");
	stopDuring.Start();
	VHAL_CHECK(HostTest::WaitForFlag(stopDuringInside, 2000ms));

	stopDuring.Stop();
	stopDuringGate.store(true);
	OS::Rtos::Sleep(60ms);
	VHAL_CHECK_EQ(stopDuringCount.load(), 1);

	// The end of the run did not overwrite the stop with a state of its own, and a later start runs the timer once more.
	stopDuring.Start();
	VHAL_CHECK(WaitForCount(stopDuringCount, 2, 2000ms));
	OS::Rtos::Sleep(60ms);
	VHAL_CHECK_EQ(stopDuringCount.load(), 2);
}


void TestOneShotRestartDuringRun() {
	restartDuring.interval = 5ms;
	restartDuring.autoReload = false;
	restartDuring.onTick = []() {
		if (restartDuringCount.fetch_add(1) == 0) {
			restartDuringInside.store(true);
			WaitForGate(restartDuringGate);
		}
	};
	OS::Rtos::CreateThread(restartDuring, OS::ThreadPriority::normal, "restart-during");
	restartDuring.Start();
	VHAL_CHECK(HostTest::WaitForFlag(restartDuringInside, 2000ms));

	restartDuring.Restart();
	restartDuringGate.store(true);

	VHAL_CHECK(WaitForCount(restartDuringCount, 2, 2000ms));
	OS::Rtos::Sleep(60ms);
	VHAL_CHECK_EQ(restartDuringCount.load(), 2);
}


void TestAutoStopDuringRun() {
	autoStop.interval = 5ms;
	autoStop.autoReload = true;
	autoStop.onTick = []() {
		if (autoStopCount.fetch_add(1) == 0) {
			autoStopInside.store(true);
			WaitForGate(autoStopGate);
		}
	};
	OS::Rtos::CreateThread(autoStop, OS::ThreadPriority::normal, "auto-stop");
	autoStop.Start();
	VHAL_CHECK(HostTest::WaitForFlag(autoStopInside, 2000ms));

	autoStop.Stop();
	autoStopGate.store(true);
	OS::Rtos::Sleep(60ms);
	VHAL_CHECK_EQ(autoStopCount.load(), 1);
}


void TestAutoRestartDuringRun() {
	autoRestart.interval = 5ms;
	autoRestart.autoReload = true;
	autoRestart.onTick = []() {
		if (autoRestartCount.fetch_add(1) == 0) {
			autoRestartInside.store(true);
			WaitForGate(autoRestartGate);
		}
	};
	OS::Rtos::CreateThread(autoRestart, OS::ThreadPriority::normal, "auto-restart");
	autoRestart.Start();
	VHAL_CHECK(HostTest::WaitForFlag(autoRestartInside, 2000ms));

	autoRestart.Restart();
	autoRestartGate.store(true);

	VHAL_CHECK(WaitForCount(autoRestartCount, 3, 2000ms));
	autoRestart.Stop();
	OS::Rtos::Sleep(30ms);
	int stopped = autoRestartCount.load();
	OS::Rtos::Sleep(30ms);
	VHAL_CHECK_EQ(autoRestartCount.load(), stopped);
}


void TestAutoStartDuringRunIsIgnored() {
	autoStart.interval = 5ms;
	autoStart.autoReload = true;
	autoStart.onTick = []() {
		if (autoStartCount.fetch_add(1) == 0) {
			autoStart.Start();
		}
	};
	OS::Rtos::CreateThread(autoStart, OS::ThreadPriority::normal, "auto-start");
	autoStart.Start();

	VHAL_CHECK(WaitForCount(autoStartCount, 3, 2000ms));
	autoStart.Stop();
}


void TestRestartOnStoppedTimerIsIgnored() {
	idleRestart.interval = 5ms;
	idleRestart.autoReload = true;
	idleRestart.onTick = []() {
		idleRestartCount.fetch_add(1);
	};
	OS::Rtos::CreateThread(idleRestart, OS::ThreadPriority::normal, "idle-restart");
	idleRestart.Restart();
	OS::Rtos::Sleep(30ms);
	VHAL_CHECK_EQ(idleRestartCount.load(), 0);

	idleRestart.Start();
	VHAL_CHECK(WaitForCount(idleRestartCount, 1, 2000ms));
	idleRestart.Stop();
}


void TestStartAndStopFromInterrupt() {
	isrStart.interval = 5ms;
	isrStart.autoReload = false;
	isrStart.onTick = []() {
		isrStartCount.fetch_add(1);
	};
	OS::Rtos::CreateThread(isrStart, OS::ThreadPriority::normal, "isr-start");
	OS::RtosWrapper::RunAsInterrupt([]() {
		isrStart.Start();
	});
	VHAL_CHECK(WaitForCount(isrStartCount, 1, 2000ms));
	OS::Rtos::Sleep(30ms);
	VHAL_CHECK_EQ(isrStartCount.load(), 1);

	isrStop.interval = 5ms;
	isrStop.autoReload = true;
	isrStop.onTick = []() {
		isrStopCount.fetch_add(1);
	};
	OS::Rtos::CreateThread(isrStop, OS::ThreadPriority::normal, "isr-stop");
	isrStop.Start();
	VHAL_CHECK(WaitForCount(isrStopCount, 2, 2000ms));
	OS::RtosWrapper::RunAsInterrupt([]() {
		isrStop.Stop();
	});
	OS::Rtos::Sleep(30ms);
	int stopped = isrStopCount.load();
	OS::Rtos::Sleep(30ms);
	VHAL_CHECK_EQ(isrStopCount.load(), stopped);
}


// Every start from the test thread that finds the timer stopped must run it. The starts are repeated until the run is seen, so a start
// that is ignored is retried, and a start that is lost never gets a run. The host port keeps a resume that comes before a suspend. This
// test runs the FreeRTOS behaviour instead, in which that resume is lost, because the lost resume is the fault that the timer had.
void TestStartsAreNotLost() {
	constexpr int rounds = 300;
	raceTimer.interval = 1ms;
	raceTimer.autoReload = false;
	raceTimer.onTick = []() {
		raceCount.fetch_add(1);
	};
	OS::RtosWrapper::SetKeepsEarlyResume(false);
	OS::Rtos::CreateThread(raceTimer, OS::ThreadPriority::normal, "race");

	int missed = 0;
	for (int round = 1; round <= rounds; round++) {
		HostClock::time_point start = HostClock::now();
		// The starts follow each other with no sleep and no yield, so one of them lands in the few microseconds in which the thread has
		// read the stopped state and has not yet suspended.
		while (raceCount.load() < round && HostTest::MillisecondsSince(start) < 2000) {
			raceTimer.Start();
		}

		if (raceCount.load() < round) {
			missed++;
			break;
		}
	}

	OS::RtosWrapper::SetKeepsEarlyResume(true);
	VHAL_CHECK_EQ(missed, 0);
	VHAL_CHECK_EQ(raceCount.load(), rounds);
}


}


int main() {
	TestStartDuringRunIsIgnored();
	TestOneShotStopThenStartDuringRun();
	TestOneShotStopDuringRun();
	TestOneShotRestartDuringRun();
	TestAutoStopDuringRun();
	TestAutoRestartDuringRun();
	TestAutoStartDuringRunIsIgnored();
	TestRestartOnStoppedTimerIsIgnored();
	TestStartAndStopFromInterrupt();
	TestStartsAreNotLost();

	VhalCheck::ExitNow("TestHostTimerStates");
}
