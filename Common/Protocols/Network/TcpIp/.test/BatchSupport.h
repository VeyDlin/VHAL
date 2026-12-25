#pragma once
// Support of the tests with blocks of frames: two stacks with 16 KB rings, each with a runner, over BatchLink. The work function of each runner
// calls the Process() of its link. The stacks use the clock and the random source of RtosRunnerSupport.h.
#include "BatchLink.h"
// The window seam of the runner runs once in each pass, after the wait that ends it: it counts the passes.
namespace RunnerTest {
inline void PassEnded();
}
#define VHAL_RTOS_RUNNER_WINDOW_HOOK() ::RunnerTest::PassEnded()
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
inline std::atomic<uint32> passCount{ 0U };


inline void ProcessClientBlock() {
	batchClientLink->Process();
}


inline void ProcessServerBlock() {
	batchServerLink->Process();
}


inline void PassEnded() {
	passCount.fetch_add(1U);
}


// The work of the flood: one block moved for each round, and each round counted.
inline void ProcessFloodBlock() {
	batchFloodLink->Process();
	floodRounds.fetch_add(1U);
}


// A caller on its own thread, against a runner that a flood keeps busy: the flood driver injects frames as fast as the link takes them, so every
// pass finds a block. In 200 ms the passes must be at least twice 200 / 3 (the passes of a runner that sleeps 3 ticks at 1000 Hz), and the caller must
// get the lock at least once for each pass: the thread gives the caller its turn after a pass, and the caller gives the thread its turn back.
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
	uint32 roundsBefore = floodRounds.load();
	uint32 passesBefore = passCount.load();
	uint32 acquired = 0U;
	uint32 mostPassesDuringACall = 0U;
	uint32 callsWithMoreThanTwoPasses = 0U;
	int64 startUs = MicrosecondsNow();
	while (MicrosecondsNow() - startUs < 200000) {
		uint32 passesAtCall = passCount.load();
		static_cast<void>(runner.Call([](BatchServerStack& given) -> uint32 {
			static_cast<void>(given);
			return 0U;
		}));
		uint32 duringCall = passCount.load() - passesAtCall;
		mostPassesDuringACall = std::max(mostPassesDuringACall, duringCall);
		callsWithMoreThanTwoPasses += duringCall > 2U ? 1U : 0U;
		acquired++;
		// The pause is a yield loop: a sleep of 200 microseconds lasts about 15 ms on Windows, where the tests run under the test command.
		int64 pauseUntilUs = MicrosecondsNow() + 200;
		while (MicrosecondsNow() < pauseUntilUs) {
			std::this_thread::yield();
		}
	}

	uint32 rounds = floodRounds.load() - roundsBefore;
	uint32 passes = passCount.load() - passesBefore;
	stop->store(true);
	std::printf("%s: %u passes (%u rounds) in 200 ms; the caller had the lock %u times, at most %u passes ended during one call, %u calls had more than two\n",
		label, passes, rounds, acquired, mostPassesDuringACall, callsWithMoreThanTwoPasses);
	VHAL_CHECK(passes >= 134U);
	VHAL_CHECK(acquired >= 100U);
	VHAL_CHECK(callsWithMoreThanTwoPasses * 100U <= acquired);
}


}
