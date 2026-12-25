// The gate of the runner against a slow wake-up of the waiters (VHAL_RTOS_HOST_MUTEX_WAKE_US, 50 by the CMake file of this test). A flood keeps the
// thread busy. Two checks share one rig and one window, and differ in the hold of the lock and in the side that waits:
// - The caller holds the lock for 100 microseconds in each call, and the thread waits. Checked: the largest number of calls of the caller that end
//   between two rounds of the thread.
// - The thread holds the lock for 100 microseconds in each round, and the caller waits. Checked: the largest number of rounds of the thread that
//   end during one call of the caller, which has an empty function.
// The bound is the same for both: at most 200 turns of the other side in a row. With the gate, a side that waits gets the lock as soon as it has
// woken up. A wake-up takes 50 microseconds by the model, and at worst one time slice of the PC, about 16 ms on Windows, which is 160 holds of
// 100 microseconds. So more than 200 turns of the other side in a row is starvation.
// Measured on Windows: without the gate the thread waits through about 2000 calls, and through at most 67 with it, so the first check fails
// without the gate. The caller waits through 74 to 138 rounds without the gate, and through at most 7 with it: the second check passes in both
// cases, and it is here to show that the gate does not starve the caller.
// Each side makes at least 10 turns in a window of 200 ms, so that a window in which a side stood still does not count. The check does not ask
// for speed: a loaded PC changes threads in milliseconds. The best of up to eight windows counts, since it can also stop a thread for longer.
// A window does not wait for a side that starves. The run that goes on at the end of a window counts too: it runs from the last turn of the
// waiting side to the end of the window.
#include "BatchSupport.h"
#include <Protocols/Network/TcpIp/RtosRunner.h>
#include <VhalCheck.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <thread>


using namespace RunnerTest;


namespace {


constexpr int64 holdUs = 100;
constexpr uint64_t maximumTurnsInARow = 200U;
constexpr uint64_t minimumTurns = 10U;
constexpr uint32 windowMs = 200U;
constexpr uint32 maximumWindows = 8U;


// The side that waits for the lock in a check. The turns of the other side are the ones that are counted.
enum class WaitingSide {
	thread,
	caller
};


// One check: its label, the run that it counts, the hold of the lock per round of the thread and per call of the caller, and the side that waits.
struct GateCheck {
	const char *label = "";
	const char *runWording = "";
	int64 threadHoldUs = 0;
	int64 callerHoldUs = 0;
	WaitingSide waitingSide = WaitingSide::thread;
};


constexpr GateCheck callerHoldsTheLock{ "the caller holds the lock", "calls between two rounds of the thread", 0, holdUs, WaitingSide::thread };
constexpr GateCheck threadHoldsTheLock{ "the thread holds the lock", "rounds during one call of the caller", holdUs, 0, WaitingSide::caller };


// The turns of one window. A turn of the thread is a round, and a turn of the caller is a completed call. The run of the waiting side is the number
// of the other side's turns since the waiting side's last turn. The waiting side writes lastOtherTurns and largestRun, and so does the end of the
// window.
struct Window {
	std::atomic<uint64_t> threadTurns{ 0U };
	std::atomic<uint64_t> callerTurns{ 0U };
	std::atomic<uint64_t> lastOtherTurns{ 0U };
	std::atomic<uint64_t> largestRun{ 0U };
	std::atomic<bool> stop{ false };
};


// The rig of one check: a runner whose thread moves one block of its link in each round, and a driver that keeps the link full. The rig's
// current window is the one that counts the turns.
struct GateRig {
	BatchLink *link = nullptr;
	BatchServerRunner *runner = nullptr;
	GateCheck check{};
	std::atomic<Window *> current{ nullptr };
	std::atomic<bool> driverStop{ false };
};


// Holds the lock for microseconds, by a spin: a sleep of 100 microseconds lasts about 15 ms on Windows. Zero holds for no time.
void SpinFor(int64 microseconds) {
	int64 until = MicrosecondsNow() + microseconds;
	while (MicrosecondsNow() < until) {
	}
}


// Records the run of the other side since the waiting side's last turn, and keeps the largest run of the window. The end of the window records
// from another thread: a turn of the waiting side may come between the two loads, and the run is zero then.
void RecordRun(Window& window, const std::atomic<uint64_t>& otherTurns) {
	uint64_t others = otherTurns.load();
	uint64_t last = window.lastOtherTurns.load();
	uint64_t run = others > last ? others - last : 0U;
	if (run > window.largestRun.load()) {
		window.largestRun.store(run);
	}

	window.lastOtherTurns.store(others);
}


// One round of the thread: a block of the link, then the hold of the lock. It is a turn of the thread in the current window, and when the thread
// waits, the round also records the run of the caller.
void RunRound(GateRig *rig) {
	rig->link->Process();
	SpinFor(rig->check.threadHoldUs);
	Window *window = rig->current.load();
	if (rig->check.waitingSide == WaitingSide::thread) {
		RecordRun(*window, window->callerTurns);
	}

	window->threadTurns.fetch_add(1U);
}


// The caller's loop of one window: a call with the hold of the lock, and the completed call is a turn of the caller. When the caller waits, the
// turn also records the run of the thread.
void RunCaller(GateRig *rig, Window *window) {
	while (!window->stop.load()) {
		static_cast<void>(rig->runner->Call([rig](BatchServerStack& given) -> uint32 {
			static_cast<void>(given);
			SpinFor(rig->check.callerHoldUs);
			return 0U;
		}));
		window->callerTurns.fetch_add(1U);
		if (rig->check.waitingSide == WaitingSide::caller) {
			RecordRun(*window, window->threadTurns);
		}
	}
}


GateRig *StartGateRig(const GateCheck& check) {
	GateRig *rig = new GateRig();
	rig->check = check;
	rig->link = new BatchLink(macServer);
	BatchServerStack& stack = *new BatchServerStack(*rig->link);
	rig->runner = new BatchServerRunner(stack);
	rig->current.store(new Window());
	rig->runner->SetWork(Callback::Function<void()>([rig]() {
		RunRound(rig);
	}));
	VHAL_CHECK_EQ(rig->runner->Start(), ResultStatus::ok);

	std::thread driver([rig]() {
		std::array<uint8, 60> frame{};
		while (!rig->driverStop.load()) {
			if (rig->link->Inject(frame) == ResultStatus::busy) {
				std::this_thread::yield();
			}
		}
	});
	driver.detach();

	std::this_thread::sleep_for(std::chrono::milliseconds(20));
	return rig;
}


// One window of windowMs. A caller thread of its own runs the loop, and the window ends without waiting for that thread, since a caller that
// starves may stay in its call. The run that goes on at the end is recorded, for the side that waits.
Window *MeasureWindow(GateRig *rig) {
	Window *window = new Window();
	rig->current.store(window);
	std::thread caller([rig, window]() {
		RunCaller(rig, window);
	});
	caller.detach();

	std::this_thread::sleep_for(std::chrono::milliseconds(windowMs));
	window->stop.store(true);
	const std::atomic<uint64_t>& otherTurns = rig->check.waitingSide == WaitingSide::thread ? window->callerTurns : window->threadTurns;
	RecordRun(*window, otherTurns);
	return window;
}


// A window passes when both sides make their turns, and no run of the other side is longer than the bound.
bool WindowPasses(const Window& window) {
	return window.largestRun.load() <= maximumTurnsInARow && window.threadTurns.load() >= minimumTurns && window.callerTurns.load() >= minimumTurns;
}


// The best of up to eight windows must pass. Every window prints its numbers.
void CheckTheGate(const GateCheck& check) {
	GateRig *rig = StartGateRig(check);
	bool passed = false;
	for (uint32 index = 0U; index < maximumWindows && !passed; index++) {
		Window *window = MeasureWindow(rig);
		passed = WindowPasses(*window);
		std::printf("%s: window %u: %llu rounds, %llu calls; the largest run of %s: %llu; %s\n", check.label, index,
			static_cast<unsigned long long>(window->threadTurns.load()), static_cast<unsigned long long>(window->callerTurns.load()),
			check.runWording, static_cast<unsigned long long>(window->largestRun.load()), passed ? "passes" : "fails");
	}

	rig->driverStop.store(true);
	VHAL_CHECK(passed);
}


}


int main() {
	CheckTheGate(callerHoldsTheLock);
	CheckTheGate(threadHoldsTheLock);
	VhalCheck::ExitNow("TestRtosRunnerGate");
}
