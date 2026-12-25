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


// A flood: a runner whose work moves one block of its link for each round, and counts the round. The work captures the link and the count, so each
// flood has its own, and a flood that is still running after its test does not read the globals of a later one.
struct FloodRig {
	BatchServerRunner *runner = nullptr;
	std::atomic<bool> *stop = nullptr;
	std::atomic<uint32> *rounds = nullptr;
};


// What one window of 200 ms of the flood gave.
struct FloodWindow {
	uint32 rounds = 0U;
	uint32 acquired = 0U;
	uint32 mostRoundsDuringACall = 0U;
};


// Starts a runner over a link that a driver on its own thread fills as fast as the link takes frames, so every pass finds a block.
inline FloodRig StartFlood() {
	BatchLink *link = new BatchLink(macServer);
	BatchServerStack& stack = *new BatchServerStack(*link);
	BatchServerRunner *runner = new BatchServerRunner(stack);
	std::atomic<uint32> *rounds = new std::atomic<uint32>(0U);
	runner->SetWork(Callback::Function<void()>([link, rounds]() {
		link->Process();
		rounds->fetch_add(1U);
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
	return FloodRig{ runner, stop, rounds };
}


// One window: the caller takes the lock again and again, with a pause of 200 microseconds between its calls. The pause is a yield loop, since a
// sleep is not exact enough. A caller with no pause at all is the subject of TestRtosRunnerGate.
inline FloodWindow MeasureFloodWindow(const FloodRig& rig) {
	FloodWindow window;
	uint32 roundsBefore = rig.rounds->load();
	int64 startUs = MicrosecondsNow();
	while (MicrosecondsNow() - startUs < 200000) {
		uint32 roundsAtCall = rig.rounds->load();
		static_cast<void>(rig.runner->Call([](BatchServerStack& given) -> uint32 {
			static_cast<void>(given);
			return 0U;
		}));
		window.mostRoundsDuringACall = std::max(window.mostRoundsDuringACall, rig.rounds->load() - roundsAtCall);
		window.acquired++;
		int64 pauseUntilUs = MicrosecondsNow() + 200;
		while (MicrosecondsNow() < pauseUntilUs) {
			std::this_thread::yield();
		}
	}

	window.rounds = rig.rounds->load() - roundsBefore;
	return window;
}


// A runner that a flood keeps busy, and a caller beside it: the thread must go on without a sleep while frames wait, and the caller must get the
// lock between two passes. The two sides are compared with each other and not with the clock, since a loaded PC slows both. The caller pauses for
// 200 microseconds, and a thread that does not sleep makes at least one round for each call. A thread that sleeps a tick after a pass of four
// rounds makes far fewer: 50 or more calls fit into a tick of 10 ms. The caller must get the lock at least 10 times in 200 ms, so a window in
// which it stood still does not count. The best of up to eight windows counts.
inline void CheckCallerAndThreadGoOnInAFlood(const char *label) {
	FloodRig rig = StartFlood();
	bool passed = false;
	for (uint32 attempt = 0U; attempt < 8U && !passed; attempt++) {
		FloodWindow window = MeasureFloodWindow(rig);
		std::printf("%s: %u rounds in 200 ms; the caller had the lock %u times, at most %u rounds ran during one call\n", label, window.rounds,
			window.acquired, window.mostRoundsDuringACall);
		passed = window.acquired >= 10U && window.rounds >= window.acquired;
	}

	rig.stop->store(true);
	VHAL_CHECK(passed);
}


}
