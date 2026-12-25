#pragma once
// Support of the tests with blocks of frames: two stacks with 16 KB rings, each with a runner, over BatchLink. The work function of each runner
// calls the Process() of its link. The stacks use the clock and the random source of RtosRunnerSupport.h.
#include "BatchLink.h"
#include "RtosRunnerSupport.h"
#include <Utilities/Callback/Function.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>


namespace RunnerTest {


inline constexpr auto BuildBatchClient() {
	return TcpIp::InterfaceBuilder().Clock<&SteadyNowMs>().Random<&ThreadSafeRandom>().Tcp(8U, 16384U, 16384U).ArpPending(2U);
}


inline constexpr auto BuildBatchServer() {
	return TcpIp::InterfaceBuilder().Clock<&SteadyNowMs>().Random<&ThreadSafeRandom>().Tcp(8U, 16384U, 16384U).TcpListeners(2U).ArpPending(2U);
}


using BatchClientStack = TcpIp::Interface<&BuildBatchClient>;
using BatchServerStack = TcpIp::Interface<&BuildBatchServer>;
using BatchClientRunner = RtosRunner<BatchClientStack, 512U>;
using BatchServerRunner = RtosRunner<BatchServerStack, 512U>;
using BatchListener = SocketListenerPort<BatchServerRunner, 2U>;
using BatchClientPort = SocketPort<BatchClientRunner>;


// The links of the work functions. Each one is set before its runner starts.
inline BatchLink *batchClientLink = nullptr;
inline BatchLink *batchServerLink = nullptr;


inline void ProcessClientBlock() {
	batchClientLink->Process();
}


inline void ProcessServerBlock() {
	batchServerLink->Process();
}


// What a flood counts: its rounds, the time of the last round, and the longest gap between two rounds. A gap is a time in which the thread made
// no pass while frames waited, so it is the longest time the thread waited for the lock.
struct FloodCounters {
	std::atomic<uint32> rounds{ 0U };
	std::atomic<int64> lastUs{ 0 };
	std::atomic<int64> largestGapUs{ 0 };
};


// A flood: a runner whose work moves one block of its link for each round, and counts the round. The work captures the link and the counters,
// so each flood has its own, and a flood that is still running after its test does not read the globals of a later one.
struct FloodRig {
	BatchServerRunner *runner = nullptr;
	std::atomic<bool> *stop = nullptr;
	FloodCounters *counters = nullptr;
};


// What one window of 200 ms of the flood gave.
struct FloodWindow {
	uint32 rounds = 0U;
	uint32 acquired = 0U;
	uint32 mostRoundsDuringACall = 0U;
	uint32 callsWithMoreThanTwoPasses = 0U;
};


// Starts a runner over a link that a driver on its own thread fills as fast as the link takes frames, so every pass finds a block.
inline FloodRig StartFlood() {
	BatchLink *link = new BatchLink(macServer);
	BatchServerStack& stack = *new BatchServerStack(*link);
	BatchServerRunner *runner = new BatchServerRunner(stack);
	FloodCounters *counters = new FloodCounters();
	counters->lastUs.store(MicrosecondsNow());
	runner->SetWork(Callback::Function<void()>([link, counters]() {
		link->Process();
		int64 now = MicrosecondsNow();
		int64 gap = now - counters->lastUs.load();
		if (gap > counters->largestGapUs.load()) {
			counters->largestGapUs.store(gap);
		}

		counters->lastUs.store(now);
		counters->rounds.fetch_add(1U);
	}));
	VHAL_CHECK_EQ(runner->Start(), ResultStatus::ok);

	std::atomic<bool> *stop = new std::atomic<bool>(false);
	std::thread driver([link, stop]() {
		std::array<uint8, 60> frame{};
		while (!stop->load()) {
			if (link->Inject(frame) == ResultStatus::busy) {
				std::this_thread::yield();
			}
		}
	});
	driver.detach();

	std::this_thread::sleep_for(std::chrono::milliseconds(20));
	return FloodRig{ runner, stop, counters };
}


// One window: the caller takes the lock again and again, with no pause between its calls. A call that waits through more than two passes of
// four rounds each is counted as slow.
inline FloodWindow MeasureFloodWindow(const FloodRig& rig) {
	FloodWindow window;
	uint32 roundsBefore = rig.counters->rounds.load();
	int64 startUs = MicrosecondsNow();
	while (MicrosecondsNow() - startUs < 200000) {
		uint32 roundsAtCall = rig.counters->rounds.load();
		static_cast<void>(rig.runner->Call([](BatchServerStack& given) -> uint32 {
			static_cast<void>(given);
			return 0U;
		}));
		uint32 duringCall = rig.counters->rounds.load() - roundsAtCall;
		window.mostRoundsDuringACall = std::max(window.mostRoundsDuringACall, duringCall);
		window.callsWithMoreThanTwoPasses += duringCall > 8U ? 1U : 0U;
		window.acquired++;
	}

	window.rounds = rig.counters->rounds.load() - roundsBefore;
	return window;
}


// A caller on its own thread, in a tight loop of Call with no pause, against a flood. In 200 ms the rounds must be at least 134, twice what a
// runner gives that sleeps 3 ticks at 1000 Hz after each round, and the caller must get the lock at least 100 times. Both numbers fall on a busy
// PC, so the best of up to eight windows counts. In every window, at most 1% of all calls may be slow.
inline void CheckCallerAndThreadGoOnInAFlood(const char *label) {
	FloodRig rig = StartFlood();
	bool fast = false;
	uint32 allCalls = 0U;
	uint32 slowCalls = 0U;
	for (uint32 attempt = 0U; attempt < 8U && !fast; attempt++) {
		FloodWindow window = MeasureFloodWindow(rig);
		std::printf("%s: %u rounds in 200 ms; the caller had the lock %u times, at most %u rounds ran during one call, %u calls had more than eight\n",
			label, window.rounds, window.acquired, window.mostRoundsDuringACall, window.callsWithMoreThanTwoPasses);
		allCalls += window.acquired;
		slowCalls += window.callsWithMoreThanTwoPasses;
		fast = window.rounds >= 134U && window.acquired >= 100U;
	}

	rig.stop->store(true);
	VHAL_CHECK(fast);
	VHAL_CHECK(slowCalls * 100U <= allCalls);
}


// The other direction, alone: the same tight loop of Call, and the thread must still make its passes. One window of 200 ms, and the rounds
// must be at least 100. A host whose lock is unfair starves the thread here, since the caller takes the lock again before the thread wakes.
inline void CheckThreadMakesItsPassesAgainstATightCaller(const char *label) {
	FloodRig rig = StartFlood();
	bool passed = false;
	for (uint32 attempt = 0U; attempt < 8U && !passed; attempt++) {
		FloodWindow window = MeasureFloodWindow(rig);
		passed = window.rounds >= 100U;
		std::printf("%s: window %u: %u rounds in 200 ms against a caller in a tight loop of %u calls; the longest gap between rounds %lld us; %s\n",
			label, attempt, window.rounds, window.acquired, static_cast<long long>(rig.counters->largestGapUs.load()), passed ? "passes" : "fails");
	}

	rig.stop->store(true);
	VHAL_CHECK(passed);
}


}
