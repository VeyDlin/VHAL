// The gate of the runner against a slow wake-up of the waiters (VHAL_RTOS_HOST_MUTEX_WAKE_US, 50 by the CMake file of this test): a flood keeps
// the thread busy, and a caller runs a tight loop of Call whose function holds the lock for 100 microseconds. The checks count and do not
// measure time. The bounds come from the gate's logic:
// - After a pass the thread waits at the gate. The caller's call holds the lock for 100 microseconds, so the thread's wake-up (50 microseconds,
//   spun without the port's lock) ends while the caller holds the lock, and the thread takes the gate before the caller's next call. So the
//   caller completes at most three calls between two rounds of the thread; two is the logic, the third leaves room for a busy PC.
// - A call waits for the lock at most while one pass of the thread runs, which is at most four rounds. A call with more than eight rounds is
//   slow, and at most 1% of the calls may be slow: two passes, with room for a busy PC.
// - In 200 ms the thread runs at least 100 rounds, and the caller completes at least 100 calls.
// The best of up to eight windows counts, as the flood test does. A thread without the gate, a caller without the gate and the header of
// c2bb484, which gave the caller a turn, each must fail these bounds; the test prints the numbers of every window.

#include "BatchSupport.h"
#include <Protocols/Network/TcpIp/RtosRunner.h>
#include <VhalCheck.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <thread>


using namespace RunnerTest;


namespace {


constexpr uint64_t maximumCallsBetweenRounds = 3U;
constexpr uint32 maximumRoundsPerCall = 8U;
constexpr uint64_t minimumRounds = 100U;
constexpr uint64_t minimumCalls = 100U;
constexpr int64 holdUs = 100;
constexpr uint32 windowMs = 200U;
constexpr uint32 maximumWindows = 8U;


// The counters of the test. The work function of the thread sets maxCallsBetweenRounds from the calls that the caller completed since its last
// round. The caller counts its calls, and the flood's work counts the rounds.
struct GateCounters {
	std::atomic<uint64_t> calls { 0U };
	std::atomic<uint64_t> rounds { 0U };
	std::atomic<uint64_t> lastCalls { 0U };
	std::atomic<uint64_t> maxCallsBetweenRounds { 0U };
};


struct GateRig {
	BatchServerRunner *runner = nullptr;
	std::atomic<bool> *driverStop = nullptr;
	GateCounters *counters = nullptr;
};


// The thread's round: one block of the link, and the counts of the round.
GateRig StartGateRig() {
	BatchLink *link = new BatchLink(macServer);
	BatchServerStack& stack = *new BatchServerStack(*link);
	BatchServerRunner *runner = new BatchServerRunner(stack);
	GateCounters *counters = new GateCounters();
	runner->SetWork(Callback::Function<void()>([link, counters]() {
		link->Process();
		uint64_t calls = counters->calls.load();
		uint64_t between = calls - counters->lastCalls.load();
		if (between > counters->maxCallsBetweenRounds.load()) {
			counters->maxCallsBetweenRounds.store(between);
		}

		counters->lastCalls.store(calls);
		counters->rounds.fetch_add(1U);
	}));
	VHAL_CHECK_EQ(runner->Start(), ResultStatus::ok);

	std::atomic<bool> *driverStop = new std::atomic<bool>(false);
	std::thread driver([link, driverStop]() {
		std::array<uint8, 60> frame{};
		while (!driverStop->load()) {
			if (link->Inject(frame) == ResultStatus::busy) {
				std::this_thread::yield();
			}
		}
	});
	driver.detach();

	std::this_thread::sleep_for(std::chrono::milliseconds(20));
	return GateRig { runner, driverStop, counters };
}


// Holds the lock for holdUs: a spin, since a sleep of 100 microseconds lasts about 15 ms on Windows.
uint32 HoldTheLock(BatchServerStack& given) {
	static_cast<void>(given);
	int64 until = MicrosecondsNow() + holdUs;
	while (MicrosecondsNow() < until) {
	}

	return 0U;
}


// One window: the caller runs its tight loop for 200 ms, and the counts of the window are returned.
struct WindowCounts {
	uint64_t rounds = 0U;
	uint64_t calls = 0U;
	uint64_t slowCalls = 0U;
	uint64_t maxCallsBetweenRounds = 0U;
	uint32 mostRoundsDuringACall = 0U;
};


WindowCounts MeasureWindow(const GateRig& rig) {
	GateCounters& counters = *rig.counters;
	std::atomic<bool> *stop = new std::atomic<bool>(false);
	std::atomic<bool> *done = new std::atomic<bool>(false);
	std::atomic<uint64_t> *slow = new std::atomic<uint64_t>(0U);
	std::atomic<uint32> *mostRounds = new std::atomic<uint32>(0U);
	uint64_t roundsBefore = counters.rounds.load();
	uint64_t callsBefore = counters.calls.load();
	counters.maxCallsBetweenRounds.store(0U);

	std::thread caller([&counters, rig, stop, done, slow, mostRounds]() {
		while (!stop->load()) {
			uint64_t roundsAtCall = counters.rounds.load();
			static_cast<void>(rig.runner->Call(&HoldTheLock));
			uint64_t duringCall = counters.rounds.load() - roundsAtCall;
			if (duringCall > maximumRoundsPerCall) {
				slow->fetch_add(1U);
			}

			if (duringCall > mostRounds->load()) {
				mostRounds->store(static_cast<uint32>(duringCall));
			}

			counters.calls.fetch_add(1U);
		}

		done->store(true);
	});
	caller.detach();

	std::this_thread::sleep_for(std::chrono::milliseconds(windowMs));
	stop->store(true);
	while (!done->load()) {
		std::this_thread::yield();
	}

	WindowCounts counts;
	counts.rounds = counters.rounds.load() - roundsBefore;
	counts.calls = counters.calls.load() - callsBefore;
	counts.slowCalls = slow->load();
	counts.maxCallsBetweenRounds = counters.maxCallsBetweenRounds.load();
	counts.mostRoundsDuringACall = mostRounds->load();
	return counts;
}


bool WindowPasses(const WindowCounts& counts) {
	return counts.maxCallsBetweenRounds <= maximumCallsBetweenRounds && counts.slowCalls * 100U <= counts.calls && counts.rounds >= minimumRounds &&
		counts.calls >= minimumCalls;
}


// The gate: the caller in a tight loop, against a flood. The best of up to eight windows must pass the bounds.
void CheckTheGateInATightLoop(const char *label) {
	GateRig rig = StartGateRig();
	bool passed = false;
	for (uint32 window = 0U; window < maximumWindows && !passed; window++) {
		WindowCounts counts = MeasureWindow(rig);
		passed = WindowPasses(counts);
		std::printf("%s: window %u: %llu rounds, %llu calls, at most %llu calls between two rounds, %llu calls with more than %u rounds, "
			"at most %u rounds in one call; %s\n",
			label, window, static_cast<unsigned long long>(counts.rounds), static_cast<unsigned long long>(counts.calls),
			static_cast<unsigned long long>(counts.maxCallsBetweenRounds), static_cast<unsigned long long>(counts.slowCalls), maximumRoundsPerCall,
			counts.mostRoundsDuringACall, passed ? "passes" : "fails");
	}

	rig.driverStop->store(true);
	VHAL_CHECK(passed);
}


}


int main() {
	CheckTheGateInATightLoop("the gate, 50 us wake-up");
	VhalCheck::ExitNow("TestRtosRunnerGate");
}
