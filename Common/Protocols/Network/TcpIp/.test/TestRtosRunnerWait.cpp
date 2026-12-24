// The window hook of the runner: it runs in the runner's thread after a wake for a frame, before the pass that takes the frame.
namespace RunnerTest {
void WindowHook();
}
#define VHAL_RTOS_RUNNER_WINDOW_HOOK() ::RunnerTest::WindowHook()
#include "RtosRunnerSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/RtosRunner.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <thread>
#include <vector>


// The waits of RtosRunner over two stacks, each with a runner and its thread, on one wire. A wait ends by its event, and not by its time-out:
// the latency from an event to the wake is measured over 200 events. The time-outs are 0, 1 and 200 ms. More waiters than the bits of the
// waiter event wait at once. WaitForActivity misses no change between two of its calls. The lost wake-up of two waiters whose events come at the
// same time is tested over 300 rounds. Threads record their results in atomics, and the test's own thread checks them.
using namespace RunnerTest;


namespace {


using NarrowPort = SocketPort<ClientRunnerOf<2U>>;
using NarrowPair = RunnerPair<2U>;


constexpr std::size_t pingRounds = 200U;
constexpr std::size_t lostWakeRounds = 300U;
constexpr uint32 ioTimeoutMs = 2000U;


// Waits until the counter reaches target, up to limitMs. The poll is 200 microseconds.
bool WaitForCount(const std::atomic<uint32>& counter, uint32 target, uint32 limitMs) {
	int64 start = MicrosecondsNow();
	while (counter.load() < target) {
		if (MicrosecondsNow() - start >= static_cast<int64>(limitMs) * 1000) {
			return false;
		}

		std::this_thread::sleep_for(std::chrono::microseconds(200));
	}

	return true;
}


// A reader thread: it reads one byte per round from its connection, and stores the time at which each read returned.
struct Reader {
	SocketAdapter *port = nullptr;
	std::size_t rounds = 0U;
	std::atomic<uint32> completed{ 0U };
	std::atomic<bool> failed{ false };
	std::vector<int64> wokeUs;


	Reader(SocketAdapter *given, std::size_t roundCount) : port(given), rounds(roundCount) {
		wokeUs.resize(roundCount);
	}
};


void RunReader(Reader *reader) {
	for (std::size_t round = 0U; round < reader->rounds; round++) {
		uint8 byte = 0U;
		Result<uint32> received = reader->port->ReadByteArray(&byte, 1U);
		reader->wokeUs[round] = MicrosecondsNow();
		if (received.IsErr() || received.Value() != 1U || byte != static_cast<uint8>(round)) {
			reader->failed.store(true);
			break;
		}

		reader->completed.store(static_cast<uint32>(round + 1U));
	}
}


// The event-to-wake latency of a byte that the echo returns: the ping-pong of pingRounds rounds.
void EventWakesTheWaitWithin20Ms() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	pair->Start();
	ServerListener *listener = ListenOnServicePort(pair->serverRunner);
	Connected connected = ConnectPair(*pair, *listener, ioTimeoutMs);
	VHAL_CHECK(connected.server != nullptr);
	if (connected.server == nullptr) {
		return;
	}

	std::vector<int64> latencies = PingPongLatencies(*connected.client, connected.server, pingRounds);
	double median = PrintLatencies("event to wake, ping-pong", latencies);
	VHAL_CHECK(median < 20.0);
}


// A zero timeout asks once and does not wait. The timeouts of 1 ms and 200 ms end after their time on the stack's clock, and the condition is
// asked at the end of each.
void WaitTimeOutsZeroOneAndTwoHundredMs() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	pair->Start();

	uint32 asked = 0U;
	HostClock::time_point start = HostClock::now();
	bool zero = pair->clientRunner.Wait(0U, [&asked](ClientStack& stack) -> bool {
		static_cast<void>(stack);
		asked++;
		return false;
	});
	VHAL_CHECK(!zero);
	VHAL_CHECK_EQ(asked, 1U);
	VHAL_CHECK(std::chrono::duration_cast<std::chrono::milliseconds>(HostClock::now() - start).count() < 20);

	start = HostClock::now();
	bool one = pair->clientRunner.Wait(1U, [](ClientStack& stack) -> bool {
		static_cast<void>(stack);
		return false;
	});
	int64 oneMs = std::chrono::duration_cast<std::chrono::milliseconds>(HostClock::now() - start).count();
	VHAL_CHECK(!one);
	VHAL_CHECK(oneMs < 100);

	start = HostClock::now();
	bool two = pair->clientRunner.Wait(200U, [](ClientStack& stack) -> bool {
		static_cast<void>(stack);
		return false;
	});
	int64 twoMs = std::chrono::duration_cast<std::chrono::milliseconds>(HostClock::now() - start).count();
	VHAL_CHECK(!two);
	VHAL_CHECK(twoMs >= 199);
	VHAL_CHECK(twoMs < 1000);
}


// Four readers wait at once on a runner with two waiter bits. Their events come after all four are waiting, and each one wakes by its event: its
// read returns the byte well before the time-out of its read, and each wake is measured from the event.
void MoreWaitersThanBitsEndByTheirEvent() {
	NarrowPair *pair = new NarrowPair(true, true);
	pair->Start();
	ServerListener *listener = ListenOnServicePort(pair->serverRunner);

	constexpr std::size_t readers = 4U;
	std::array<NarrowPort *, readers> clientPorts{};
	for (std::size_t index = 0U; index < readers; index++) {
		clientPorts[index] = new NarrowPort(pair->clientRunner);
		VHAL_CHECK_EQ(clientPorts[index]->SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
		clientPorts[index]->SetIoTimeout(ioTimeoutMs);
		VHAL_CHECK_EQ(clientPorts[index]->Open("192.168.1.10", servicePort), ResultStatus::ok);
	}

	std::array<SocketAdapter *, readers> serverConnections{};
	for (std::size_t index = 0U; index < readers; index++) {
		Result<SocketAdapter *> accepted = listener->Accept();
		VHAL_CHECK(accepted.IsOk());
		serverConnections[index] = accepted.IsOk() ? accepted.Value() : nullptr;
	}

	std::array<Reader *, readers> threads{};
	for (std::size_t index = 0U; index < readers; index++) {
		threads[index] = new Reader(clientPorts[index], 1U);
		std::thread(RunReader, threads[index]).detach();
	}

	// The readers are waiting when the event comes: each one has asked, and its bit is claimed or it polls for one.
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	int64 eventUs = MicrosecondsNow();
	for (std::size_t index = 0U; index < readers && serverConnections[index] != nullptr; index++) {
		uint8 byte = 0U;
		VHAL_CHECK_EQ(serverConnections[index]->WriteByteArray(&byte, 1U), ResultStatus::ok);
	}

	std::vector<int64> latencies;
	for (std::size_t index = 0U; index < readers; index++) {
		bool done = WaitForCount(threads[index]->completed, 1U, 5000U);
		VHAL_CHECK(done);
		if (!done) {
			continue;
		}

		VHAL_CHECK(!threads[index]->failed.load());
		latencies.push_back(threads[index]->wokeUs[0] - eventUs);
	}

	VHAL_CHECK_EQ(latencies.size(), readers);
	if (latencies.size() == readers) {
		std::sort(latencies.begin(), latencies.end());
		VHAL_CHECK(latencies.back() < 200000);
		PrintLatencies("more waiters than bits", latencies);
	}
}


// Two waiters on one runner, each on its own connection, read one byte per round. The server writes both bytes at once, so both waiters
// have their events in the same pass. Each waiter has a bit of its own, so both wake at once and no wake is lost: a lost wake would end at the
// read's time-out of two seconds, and the test allows 150 ms per round.
void LostWakeUpIsNotLost() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	pair->Start();
	ServerListener *listener = ListenOnServicePort(pair->serverRunner);

	std::array<ClientPort *, 2U> clientPorts{};
	for (std::size_t index = 0U; index < 2U; index++) {
		clientPorts[index] = MakeClientPort(pair->clientRunner, ioTimeoutMs);
		VHAL_CHECK_EQ(clientPorts[index]->Open("192.168.1.10", servicePort), ResultStatus::ok);
	}

	std::array<SocketAdapter *, 2U> serverConnections{};
	for (std::size_t index = 0U; index < 2U; index++) {
		Result<SocketAdapter *> accepted = listener->Accept();
		VHAL_CHECK(accepted.IsOk());
		serverConnections[index] = accepted.IsOk() ? accepted.Value() : nullptr;
	}

	std::array<Reader *, 2U> readers{};
	for (std::size_t index = 0U; index < 2U; index++) {
		readers[index] = new Reader(clientPorts[index], lostWakeRounds);
	}

	std::thread(RunReader, readers[0]).detach();
	std::thread(RunReader, readers[1]).detach();

	std::vector<int64> latencies;
	latencies.reserve(lostWakeRounds * 2U);
	bool allRounds = true;
	for (std::size_t round = 0U; round < lostWakeRounds && allRounds; round++) {
		uint8 byte = static_cast<uint8>(round);
		int64 eventUs = MicrosecondsNow();
		for (std::size_t index = 0U; index < 2U; index++) {
			VHAL_CHECK_EQ(serverConnections[index]->WriteByteArray(&byte, 1U), ResultStatus::ok);
		}

		for (std::size_t index = 0U; index < 2U && allRounds; index++) {
			allRounds = WaitForCount(readers[index]->completed, static_cast<uint32>(round + 1U), 5000U);
		}

		if (!allRounds) {
			break;
		}

		for (std::size_t index = 0U; index < 2U; index++) {
			latencies.push_back(readers[index]->wokeUs[round] - eventUs);
		}
	}

	VHAL_CHECK(allRounds);
	VHAL_CHECK(!readers[0]->failed.load());
	VHAL_CHECK(!readers[1]->failed.load());
	std::sort(latencies.begin(), latencies.end());
	VHAL_CHECK(latencies.back() < 150000);
	PrintLatencies("two waiters, same event", latencies);
}


// WaitForActivity returns at once when the count it was given differs from the current one. An event between two of its calls is never missed:
// the count changes when the server thread takes the frame, so the second call returns at once.
void WaitForActivityNeverMissesAnEvent() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	pair->Start();
	ServerListener *listener = ListenOnServicePort(pair->serverRunner);
	ClientPort *port = MakeClientPort(pair->clientRunner, ioTimeoutMs);
	VHAL_CHECK_EQ(port->Open("192.168.1.10", servicePort), ResultStatus::ok);
	Result<SocketAdapter *> accepted = listener->Accept();
	VHAL_CHECK(accepted.IsOk());
	if (accepted.IsErr()) {
		return;
	}

	SocketAdapter *connection = accepted.Value();
	uint32 seen = pair->serverRunner.WaitForActivity(0U, 0U);

	uint8 byte = 42U;
	VHAL_CHECK_EQ(port->WriteByteArray(&byte, 1U), ResultStatus::ok);

	HostClock::time_point start = HostClock::now();
	uint32 changed = pair->serverRunner.WaitForActivity(seen, 1000U);
	int64 waitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(HostClock::now() - start).count();
	VHAL_CHECK(changed != seen);
	VHAL_CHECK(waitedMs < 200);

	uint8 received = 0U;
	Result<uint32> read = connection->ReadByteArray(&received, 1U);
	VHAL_CHECK(read.IsOk());
	VHAL_CHECK_EQ(received, byte);

	start = HostClock::now();
	uint32 again = pair->serverRunner.WaitForActivity(seen, 1000U);
	int64 againMs = std::chrono::duration_cast<std::chrono::milliseconds>(HostClock::now() - start).count();
	VHAL_CHECK(again == changed);
	VHAL_CHECK(againMs < 50);
}


// Call returns the value of its function, and a function that returns nothing runs too. Start refuses a zero poll interval and runs once.
void CallReturnsAndStartRunsOnce() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);

	RtosRunnerSettings zeroPoll;
	zeroPoll.pollIntervalMs = 0U;
	VHAL_CHECK_EQ(pair->clientRunner.Start(zeroPoll), ResultStatus::invalidParameter);

	uint32 value = pair->clientRunner.Call([](ClientStack& stack) -> uint32 {
		static_cast<void>(stack);
		return 42U;
	});
	VHAL_CHECK_EQ(value, 42U);

	bool ran = false;
	pair->clientRunner.Call([&ran](ClientStack& stack) {
		static_cast<void>(stack);
		ran = true;
	});
	VHAL_CHECK(ran);

	VHAL_CHECK_EQ(pair->clientRunner.Start(), ResultStatus::ok);
	VHAL_CHECK_EQ(pair->clientRunner.Start(), ResultStatus::busy);
}


}


namespace RunnerTest {


std::atomic<bool> hookArmed{ false };
std::atomic<uint32> hookRuns{ 0U };
std::atomic<uint32> hookLostActivities{ 0U };
ServerRunner *hookRunner = nullptr;
ThreadedLink *hookLink = nullptr;
uint32 hookSeen = 0U;


// Runs in the server runner's thread between the wake for a frame and the pass that takes it. It reads the activity count, and whether the frame
// still waits. A count that has changed while the frame waits is a lost activity.
void WindowHook() {
	if (!hookArmed.exchange(false)) {
		return;
	}

	uint32 count = hookRunner->WaitForActivity(hookSeen, 0U);
	bool waiting = hookRunner->Call([](ServerStack& stack) -> bool {
		static_cast<void>(stack);
		return !hookLink->PeekFrame().empty();
	});
	hookRuns.fetch_add(1U);
	if (count != hookSeen && waiting) {
		hookLostActivities.fetch_add(1U);
	}
}


}


namespace {


// The count of activity changes only when a pass takes a frame. The hook reads the count and the frame between the wake of the runner and its
// pass: a count that has changed while the frame still waits would make the server's WaitForActivity return at once, before the frame is there.
// The frame must be taken when WaitForActivity returns, within 20 ms.
void CountChangesOnlyWhenTheFrameIsTaken() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	pair->Start();
	hookRunner = &pair->serverRunner;
	hookLink = &pair->serverLink;
	hookSeen = pair->serverRunner.WaitForActivity(0U, 0U);

	std::array<uint8, 60> frame{};
	std::this_thread::sleep_for(std::chrono::milliseconds(30));
	hookArmed.store(true);
	int64 startUs = MicrosecondsNow();
	VHAL_CHECK_EQ(pair->serverLink.Inject(frame), ResultStatus::ok);
	uint32 changed = pair->serverRunner.WaitForActivity(hookSeen, 1000U);
	int64 waitedUs = MicrosecondsNow() - startUs;
	bool taken = pair->serverRunner.Call([pair](ServerStack& stack) -> bool {
		static_cast<void>(stack);
		return pair->serverLink.PeekFrame().empty();
	});

	std::printf("activity seen after %lld us, frame taken: %s, hook runs %u, lost activities %u\n", static_cast<long long>(waitedUs),
		taken ? "yes" : "no", hookRuns.load(), hookLostActivities.load());
	VHAL_CHECK_EQ(hookRuns.load(), 1U);
	VHAL_CHECK_EQ(hookLostActivities.load(), 0U);
	VHAL_CHECK(changed != hookSeen);
	VHAL_CHECK(taken);
	VHAL_CHECK(waitedUs < 20000);
}


}


int main() {
	CountChangesOnlyWhenTheFrameIsTaken();
	EventWakesTheWaitWithin20Ms();
	WaitTimeOutsZeroOneAndTwoHundredMs();
	MoreWaitersThanBitsEndByTheirEvent();
	LostWakeUpIsNotLost();
	WaitForActivityNeverMissesAnEvent();
	CallReturnsAndStartRunsOnce();

	VhalCheck::ExitNow("TestRtosRunnerWait");
}
