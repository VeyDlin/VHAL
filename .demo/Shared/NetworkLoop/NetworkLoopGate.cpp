#include "NetworkLoopCases.h"
#include "NetworkLoopCommon.h"
#include "NetworkLoopJobs.h"
#include "NetworkLoopRig.h"
#include <Utilities/Callback/Function.h>
#include <NetworkLoopBoard.h>
#include <OS/Mutex.h>
#include <OS/Rtos.h>
#include <array>
#include <atomic>
#include <chrono>


// The gate of the runner against a waiting caller and a waiting thread. A flood of frames keeps the runner's thread busy. Two checks share one
// rig: in the first the caller holds the lock for 100 microseconds in each call and the thread waits, in the second the thread holds it for 100
// microseconds in each round and the caller waits. In both, the side that waits must get the lock at least once for every 200 turns of the
// other side: a longer run is starvation. A window passes when both sides make at least 10 turns in it, so that a side that stood still does
// not count. Each check takes the best of up to eight windows, since a window may catch a stop of the PC. The two sides are compared with each
// other by their turns, not with the clock.
//
// The control runs a stand-in of the runner's two mutexes: a thread that takes only the lock, and a caller that takes the gate and then the
// lock, as the runner's caller does. Its numbers are printed, with no verdict: they show what the gate changes.
namespace NetworkLoop {
namespace {


constexpr int64 holdUs = 100;
constexpr uint32 maximumTurnsInARow = 200U;
constexpr uint32 minimumTurns = 10U;
constexpr uint32 windowMs = 200U;
constexpr uint32 maximumWindows = 8U;
constexpr uint32 controlWindows = 3U;
constexpr uint32 jobLimitMs = 5000U;
constexpr uint32 frameBytes = 60U;
constexpr std::size_t callerWorker = 0U;
constexpr std::size_t floodWorker = 1U;
constexpr std::size_t controlThreadWorker = 2U;
constexpr std::size_t controlCallerWorker = 3U;
constexpr const char* gateName = "gate, the caller holds the lock";
constexpr const char* gateThreadName = "gate, the thread holds the lock";
constexpr const char* gateCallerRun = "calls between two rounds of the thread";
constexpr const char* gateThreadRun = "rounds during one call of the caller";


// The turns of one window. A turn of the thread is a round, a turn of the caller is a completed call. The run of the side that waits is the number
// of turns of the other side since its own last turn; the largest run of the window must stay within maximumTurnsInARow.
struct GateWindow {
	std::atomic<uint32> threadTurns{ 0U };
	std::atomic<uint32> callerTurns{ 0U };
	std::atomic<uint32> lastOtherTurns{ 0U };
	std::atomic<uint32> largestRun{ 0U };
	std::atomic<bool> stop{ false };


	void Reset() {
		threadTurns.store(0U);
		callerTurns.store(0U);
		lastOtherTurns.store(0U);
		largestRun.store(0U);
		stop.store(false);
	}
};


// One check: its name, what its run counts, the hold of the lock in a round and in a call, and which side waits.
struct GateCheck {
	const char* name = "";
	const char* runWording = "";
	int64 threadHold = 0;
	int64 callerHold = 0;
	bool threadWaits = false;
};


constexpr GateCheck callerHoldsTheLock{ gateName, gateCallerRun, 0, holdUs, true };
constexpr GateCheck threadHoldsTheLock{ gateThreadName, gateThreadRun, holdUs, 0, false };


GateWindow gateWindow;
GateWindow controlWindow;
std::atomic<bool> gateOpen{ false };
int64 gateThreadHoldUs = 0;
int64 gateCallerHoldUs = 0;
bool gateThreadWaits = false;
OS::Mutex controlGate;
OS::Mutex controlLock;


// Records the run of the other side since the waiting side's last turn, and keeps the largest run of the window.
void RecordRun(GateWindow& window, const std::atomic<uint32>& otherTurns) {
	uint32 others = otherTurns.load();
	uint32 last = window.lastOtherTurns.load();
	uint32 run = others > last ? others - last : 0U;
	if (run > window.largestRun.load()) {
		window.largestRun.store(run);
	}

	window.lastOtherTurns.store(others);
}


bool WindowPasses(const GateWindow& window) {
	return window.largestRun.load() <= maximumTurnsInARow && window.threadTurns.load() >= minimumTurns && window.callerTurns.load() >= minimumTurns;
}


// The work of the runner's thread, in each round after the poll, with the lock held. It does nothing between the windows.
void GateRound() {
	if (!gateOpen.load()) {
		return;
	}

	SpinFor(gateThreadHoldUs);
	if (gateThreadWaits) {
		RecordRun(gateWindow, gateWindow.callerTurns);
	}

	gateWindow.threadTurns.fetch_add(1U);
}


void GateCallerJob(void* argument) {
	static_cast<void>(argument);
	while (!gateWindow.stop.load()) {
		static_cast<void>(rig.gateRunner.Call([](GateStack& stack) -> uint32 {
			static_cast<void>(stack);
			SpinFor(gateCallerHoldUs);
			return 0U;
		}));
		gateWindow.callerTurns.fetch_add(1U);
		if (!gateThreadWaits) {
			RecordRun(gateWindow, gateWindow.threadTurns);
		}
	}
}


// Puts frames of zeros on the gate's link as fast as the queue takes them, so that the runner's thread has a pass to make each time.
void GateFloodJob(void* argument) {
	static_cast<void>(argument);
	std::array<uint8, frameBytes> frame{};
	while (!gateWindow.stop.load()) {
		if (rig.gateLink.Inject(frame) == ResultStatus::busy) {
			OS::Rtos::Sleep(std::chrono::milliseconds(1));
		}
	}
}


void ControlThreadJob(void* argument) {
	static_cast<void>(argument);
	while (!controlWindow.stop.load()) {
		controlLock.Lock(OS::Mutex::waitForEver);
		SpinFor(holdUs);
		RecordRun(controlWindow, controlWindow.callerTurns);
		controlWindow.threadTurns.fetch_add(1U);
		controlLock.UnLock();
	}
}


void ControlCallerJob(void* argument) {
	static_cast<void>(argument);
	while (!controlWindow.stop.load()) {
		controlGate.Lock(OS::Mutex::waitForEver);
		controlLock.Lock(OS::Mutex::waitForEver);
		controlGate.UnLock();
		SpinFor(holdUs);
		controlLock.UnLock();
		controlWindow.callerTurns.fetch_add(1U);
	}
}


// Runs the windows of one check, and prints the numbers of each. The check passes when one window passes.
void RunGateCheck(const GateCheck& check) {
	gateThreadHoldUs = check.threadHold;
	gateCallerHoldUs = check.callerHold;
	gateThreadWaits = check.threadWaits;
	bool passed = false;
	bool stuck = false;
	for (uint32 index = 0U; index < maximumWindows && !passed && !stuck; index++) {
		gateWindow.Reset();
		gateOpen.store(true);
		if (!StartJobOn(callerWorker, GateCallerJob, nullptr) || !StartJobOn(floodWorker, GateFloodJob, nullptr)) {
			gateOpen.store(false);
			Fail(check.name, "no free worker");
			return;
		}

		OS::Rtos::Sleep(std::chrono::milliseconds(windowMs));
		gateWindow.stop.store(true);
		RecordRun(gateWindow, check.threadWaits ? gateWindow.callerTurns : gateWindow.threadTurns);
		bool callerDone = WaitForJob(callerWorker, jobLimitMs);
		bool floodDone = WaitForJob(floodWorker, jobLimitMs);
		gateOpen.store(false);
		stuck = !callerDone || !floodDone;
		passed = !stuck && WindowPasses(gateWindow);
		Out() << "  window " << index << ": " << gateWindow.threadTurns.load() << " rounds, " << gateWindow.callerTurns.load() << " calls, largest run of "
			  << check.runWording << ": " << gateWindow.largestRun.load() << (passed ? ", passes" : ", fails") << Console::endl;
	}

	if (stuck) {
		Fail(check.name, "a side did not return from its job after the window");
	} else if (passed) {
		Pass(check.name);
	} else {
		Fail(check.name, "the other side ran more than 200 turns in a row, or a side made fewer than 10 turns");
	}
}


// Pins the gate's thread to core 0 and its caller to core 1, or lifts the pins.
void PinGate(uint32 threadMask, uint32 callerMask) {
	NetworkLoopBoard::SetCoreAffinity(gateRunnerName, threadMask);
	NetworkLoopBoard::SetCoreAffinity(WorkerName(callerWorker), callerMask);
}


}


void InitGateCase() {
	rig.gateRunner.SetWork(Callback::Function<void()>([]() -> void {
		GateRound();
	}));
}


void RunGateCases() {
	PinGate(NetworkLoopBoard::coreZeroMask, NetworkLoopBoard::coreOneMask);
	RunGateCheck(callerHoldsTheLock);
	RunGateCheck(threadHoldsTheLock);
	PinGate(NetworkLoopBoard::allCoresMask, NetworkLoopBoard::allCoresMask);
}


void RunGateControl() {
	NetworkLoopBoard::SetCoreAffinity(WorkerName(controlThreadWorker), NetworkLoopBoard::coreZeroMask);
	NetworkLoopBoard::SetCoreAffinity(WorkerName(controlCallerWorker), NetworkLoopBoard::coreOneMask);
	for (uint32 index = 0U; index < controlWindows; index++) {
		controlWindow.Reset();
		if (!StartJobOn(controlThreadWorker, ControlThreadJob, nullptr) || !StartJobOn(controlCallerWorker, ControlCallerJob, nullptr)) {
			Out() << "control: no free worker" << Console::endl;
			break;
		}

		OS::Rtos::Sleep(std::chrono::milliseconds(windowMs));
		controlWindow.stop.store(true);
		RecordRun(controlWindow, controlWindow.callerTurns);
		bool threadDone = WaitForJob(controlThreadWorker, jobLimitMs);
		bool callerDone = WaitForJob(controlCallerWorker, jobLimitMs);
		Out() << "control, no verdict, window " << index << ": " << controlWindow.threadTurns.load() << " rounds of the thread, " << controlWindow.callerTurns.load()
			  << " calls of the caller, largest run of calls between two rounds: " << controlWindow.largestRun.load();
		if (!threadDone || !callerDone) {
			Out() << ", a side did not return";
		}

		Out() << Console::endl;
		if (!threadDone || !callerDone) {
			break;
		}
	}

	NetworkLoopBoard::SetCoreAffinity(WorkerName(controlThreadWorker), NetworkLoopBoard::allCoresMask);
	NetworkLoopBoard::SetCoreAffinity(WorkerName(controlCallerWorker), NetworkLoopBoard::allCoresMask);
}


}
