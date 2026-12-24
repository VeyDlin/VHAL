#pragma once
// Support of the tests with blocks of frames: two stacks with 16 KB rings, each with a runner, over BatchLink. The work function of each runner
// calls the Process() of its link. The stacks use the clock and the random source of RtosRunnerSupport.h.
#include "BatchLink.h"
#include "RtosRunnerSupport.h"
#include <Utilities/Callback/Function.h>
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


// The work of the flood: one block moved for each round, and each round counted.
inline void ProcessFloodBlock() {
	batchFloodLink->Process();
	floodRounds.fetch_add(1U);
}


// A caller on its own thread, against a runner that a flood keeps busy: the flood driver injects frames as fast as the link takes them, so every
// pass finds a block. In 200 ms the rounds of the runner must be far above 200 / 3 (one round for each pass of 3 ticks at 1000 Hz), and the caller
// must get the lock once for each round that it waits through: the thread gives the caller its turn after each pass.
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
	uint32 acquired = 0U;
	int64 startUs = MicrosecondsNow();
	while (MicrosecondsNow() - startUs < 200000) {
		static_cast<void>(runner.Call([](BatchServerStack& given) -> uint32 {
			static_cast<void>(given);
			return 0U;
		}));
		acquired++;
	}

	uint32 rounds = floodRounds.load() - roundsBefore;
	stop->store(true);
	std::printf("%s: %u rounds of the runner in 200 ms, the caller had the lock %u times\n", label, rounds, acquired);
	VHAL_CHECK(rounds > 200U);
	VHAL_CHECK(acquired * 10U >= rounds * 9U);
}


}
