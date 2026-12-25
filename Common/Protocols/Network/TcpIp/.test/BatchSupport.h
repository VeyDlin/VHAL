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
inline BatchLink *batchFloodLink = nullptr;
inline std::atomic<uint32> floodRounds{ 0U };


inline void ProcessClientBlock() {
	batchClientLink->Process();
}


inline void ProcessServerBlock() {
	batchServerLink->Process();
}


// The work of the flood: one block moved for each round, and each round counted. A pass runs up to four rounds, so the rounds are the passes'
// work, and no hook of the runner is needed to see them.
inline void ProcessFloodBlock() {
	batchFloodLink->Process();
	floodRounds.fetch_add(1U);
}


// What one window of 200 ms of the flood gave.
struct FloodWindow {
	uint32 rounds = 0U;
	uint32 acquired = 0U;
	uint32 mostRoundsDuringACall = 0U;
	uint32 callsWithMoreThanTwoPasses = 0U;
};


// One window: the caller takes the lock again and again, with a pause between its calls. The host's mutex is not fair, so a caller that takes the
// lock in a tight loop starves the thread. That is a property of the host port, and the runner does not hand the lock over; the pause keeps the
// test about the turn. It is a yield loop, since a sleep is not exact enough for 200 microseconds.
inline FloodWindow MeasureFloodWindow(BatchServerRunner& runner) {
	FloodWindow window;
	uint32 roundsBefore = floodRounds.load();
	int64 startUs = MicrosecondsNow();
	while (MicrosecondsNow() - startUs < 200000) {
		uint32 roundsAtCall = floodRounds.load();
		static_cast<void>(runner.Call([](BatchServerStack& given) -> uint32 {
			static_cast<void>(given);
			return 0U;
		}));
		uint32 duringCall = floodRounds.load() - roundsAtCall;
		window.mostRoundsDuringACall = std::max(window.mostRoundsDuringACall, duringCall);
		window.callsWithMoreThanTwoPasses += duringCall > 8U ? 1U : 0U;
		window.acquired++;
		int64 pauseUntilUs = MicrosecondsNow() + 200;
		while (MicrosecondsNow() < pauseUntilUs) {
			std::this_thread::yield();
		}
	}

	window.rounds = floodRounds.load() - roundsBefore;
	return window;
}


// A caller on its own thread, against a runner that a flood keeps busy: the flood driver injects frames as fast as the link takes them, so every
// pass finds a block. In 200 ms the rounds must be at least 134, twice what a runner gives that sleeps 3 ticks at 1000 Hz after each round, and the
// caller must get the lock at least 100 times. Both numbers fall on a busy PC, where each change of the thread takes milliseconds, and nothing
// raises them. So the best of up to eight windows counts. In every window, a call that waits through more than two passes of four rounds each is
// slow, and at most 1% of all calls may be: the thread gives the caller its turn after a pass, however busy the PC is.
inline void CheckCallerGetsItsTurnInAFlood(const char *label) {
	BatchLink *link = new BatchLink(macServer);
	batchFloodLink = link;
	BatchServerStack& stack = *new BatchServerStack(*link);
	BatchServerRunner& runner = *new BatchServerRunner(stack);
	runner.SetWork(Callback::Function<void()>(&ProcessFloodBlock));
	VHAL_CHECK_EQ(runner.Start(), ResultStatus::ok);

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
	bool fast = false;
	uint32 allCalls = 0U;
	uint32 slowCalls = 0U;
	for (uint32 attempt = 0U; attempt < 8U && !fast; attempt++) {
		FloodWindow window = MeasureFloodWindow(runner);
		std::printf("%s: %u rounds in 200 ms; the caller had the lock %u times, at most %u rounds ran during one call, %u calls had more than eight\n",
			label, window.rounds, window.acquired, window.mostRoundsDuringACall, window.callsWithMoreThanTwoPasses);
		allCalls += window.acquired;
		slowCalls += window.callsWithMoreThanTwoPasses;
		fast = window.rounds >= 134U && window.acquired >= 100U;
	}

	stop->store(true);
	VHAL_CHECK(fast);
	VHAL_CHECK(slowCalls * 100U <= allCalls);
}


}
