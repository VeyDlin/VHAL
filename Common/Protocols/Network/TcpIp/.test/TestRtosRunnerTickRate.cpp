#include "BatchSupport.h"
#include <Protocols/Network/TcpIp/RtosRunner.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <vector>


// The runner's waits at 100 ticks per second (VHAL_RTOS_HOST_TICK_HZ, set by the CMake file of this folder). A wait of 2 ms is rounded up to two
// ticks, so it is no spin: each wait asks the condition a few times and ends after its time. The waits for an event still end by the event.
using namespace RunnerTest;


namespace {


constexpr uint32 ioTimeoutMs = 5000U;


// Twenty waits of 2 ms on a condition that never holds. Each wait lasts at least its time, and asks the condition at most five times: a wait
// cut to nothing would ask thousands of times in the same time.
void TwoMillisecondWaitsDoNotSpin() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	pair->Start();

	for (std::size_t round = 0U; round < 20U; round++) {
		uint32 asked = 0U;
		HostClock::time_point start = HostClock::now();
		bool answer = pair->clientRunner.Wait(2U, [&asked](ClientStack& stack) -> bool {
			static_cast<void>(stack);
			asked++;
			return false;
		});
		int64 elapsedUs = std::chrono::duration_cast<std::chrono::microseconds>(HostClock::now() - start).count();
		VHAL_CHECK(!answer);
		VHAL_CHECK(elapsedUs >= 1000);
		VHAL_CHECK(asked <= 5U);
	}
}


// The round trip of 100 bytes: each event wakes the waiting thread at once, so the median is well below one tick and the echo answers within 20 ms.
void EventsStillWakeTheWaitAtOnce() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	pair->Start();
	ServerListener *listener = ListenOnServicePort(pair->serverRunner);
	Connected connected = ConnectPair(*pair, *listener, ioTimeoutMs);
	VHAL_CHECK(connected.client->IsOpen());

	std::vector<int64> latencies = PingPongLatencies(*connected.client, connected.server, 100U);
	double median = PrintLatencies("100 Hz, event to wake", latencies);
	VHAL_CHECK(median < 20.0);
}


}


int main() {
	static_assert(OS::TicksPerSecond::period::den == 100, "the tick rate of this test is 100 per second");

	TwoMillisecondWaitsDoNotSpin();
	EventsStillWakeTheWaitAtOnce();
	CheckCallerGetsItsTurnInAFlood("100 Hz");

	VhalCheck::ExitNow("TestRtosRunnerTickRate");
}
