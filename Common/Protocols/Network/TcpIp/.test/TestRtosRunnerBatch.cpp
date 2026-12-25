#include "BatchSupport.h"
#include <Protocols/Network/TcpIp/RtosRunner.h>
#include <Protocols/Network/TcpIp/SocketListenerPort.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <random>
#include <thread>
#include <vector>

#if defined(_WIN32)
	#define WIN32_LEAN_AND_MEAN
	#ifndef NOMINMAX
		#define NOMINMAX
	#endif
	#include <windows.h>
	#include <timeapi.h>
#endif


// Blocks of frames, as USB CDC-NCM delivers them: two stacks over BatchLink, each runner calls its link's Process() in its work function. A
// megabyte goes from the client to the server over one connection, and no pass sleeps while there is more to move. A caller that
// shares the runner of a flood gets the lock between two passes, and the passes go on without a sleep.
using namespace RunnerTest;


namespace {


constexpr std::size_t transferBytes = 1024U * 1024U;
constexpr std::size_t pieceBytes = 4096U;
// The sleeps of both runners in the transfer. The transfer ends in less than a second, also under a sanitizer. A runner that slept after each pass
// would need a sleep for each 16 KB of the rings, more than a minute in all, so the limit tells the two apart on a loaded PC as well.
constexpr uint32 transferSleepMs = 1000U;
constexpr double transferLimitSeconds = 20.0;
constexpr uint32 ioTimeoutMs = 20000U;


uint8 PatternByte(std::size_t index) {
	return static_cast<uint8>(index * 7U + 3U);
}


struct Transfer {
	BatchClientPort *port = nullptr;
	BatchListener *listener = nullptr;
	std::atomic<bool> clientOpened{ false };
	std::atomic<bool> serverDone{ false };
	std::atomic<bool> matched{ false };
	std::atomic<int64> startUs{ 0 };
	std::atomic<int64> endUs{ 0 };
};


void RunServer(Transfer *transfer) {
	Result<SocketAdapter *> accepted = transfer->listener->Accept();
	bool ok = accepted.IsOk();
	std::array<uint8, pieceBytes> piece{};
	std::size_t received = 0U;
	while (ok && received < transferBytes) {
		uint32 want = static_cast<uint32>(std::min(pieceBytes, transferBytes - received));
		Result<uint32> got = accepted.Value()->ReadByteArray(piece.data(), want);
		if (got.IsErr() || got.Value() == 0U) {
			ok = false;
			break;
		}

		for (uint32 index = 0U; index < got.Value(); index++) {
			if (piece[index] != PatternByte(received + index)) {
				ok = false;
			}
		}

		received = received + got.Value();
	}

	transfer->endUs.store(MicrosecondsNow());
	transfer->matched.store(ok && received == transferBytes);
	transfer->serverDone.store(true);
}


void RunClient(Transfer *transfer) {
	transfer->startUs.store(MicrosecondsNow());
	bool ok = transfer->port->Open("192.168.1.10", servicePort) == ResultStatus::ok;
	transfer->clientOpened.store(ok);
	std::array<uint8, pieceBytes> piece{};
	std::size_t sent = 0U;
	while (ok && sent < transferBytes) {
		std::size_t count = std::min(pieceBytes, transferBytes - sent);
		for (std::size_t index = 0U; index < count; index++) {
			piece[index] = PatternByte(sent + index);
		}

		if (transfer->port->WriteByteArray(piece.data(), static_cast<uint32>(count)) != ResultStatus::ok) {
			ok = false;
			break;
		}

		sent = sent + count;
	}
}


constexpr std::size_t callCount = 10000U;


// The times of Call from one thread: when each call started and how long it took, in microseconds.
struct CallSamples {
	std::vector<int64> startUs;
	std::vector<int64> durationUs;
	std::atomic<bool> done{ false };
};


void RunCalls(BatchClientRunner *runner, CallSamples *samples) {
	samples->startUs.reserve(callCount);
	samples->durationUs.reserve(callCount);
	for (std::size_t index = 0U; index < callCount; index++) {
		int64 start = MicrosecondsNow();
		static_cast<void>(runner->Call([](BatchClientStack& given) -> uint32 {
			static_cast<void>(given);
			return 0U;
		}));
		int64 end = MicrosecondsNow();
		samples->startUs.push_back(start);
		samples->durationUs.push_back(end - start);
	}

	samples->done.store(true);
}


// Prints the median and the largest duration of the calls that started from fromUs up to toUs.
void PrintCalls(const char *label, const CallSamples& samples, int64 fromUs, int64 toUs) {
	std::vector<int64> durations;
	for (std::size_t index = 0U; index < samples.startUs.size(); index++) {
		if (samples.startUs[index] >= fromUs && samples.startUs[index] < toUs) {
			durations.push_back(samples.durationUs[index]);
		}
	}

	if (durations.empty()) {
		std::printf("%s: no calls\n", label);
		return;
	}

	std::sort(durations.begin(), durations.end());
	std::printf("%s: %zu calls, median %lld us, largest %lld us\n", label, durations.size(), static_cast<long long>(durations[durations.size() / 2U]),
		static_cast<long long>(durations.back()));
}


void MegabyteOverBlockedLinkNeedsNoSleep() {
	BatchLink *serverLink = new BatchLink(macServer);
	BatchLink *clientLink = new BatchLink(macClient);
	BatchLink::Connect(*serverLink, *clientLink);
	batchServerLink = serverLink;
	batchClientLink = clientLink;

	BatchServerStack& server = *new BatchServerStack(*serverLink);
	BatchClientStack& client = *new BatchClientStack(*clientLink);
	VHAL_CHECK_EQ(server.SetAddress(addressServer, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(client.SetAddress(addressClient, netmask24, noAddress), ResultStatus::ok);
	BatchServerRunner& serverRunner = *new BatchServerRunner(server);
	BatchClientRunner& clientRunner = *new BatchClientRunner(client);
	serverRunner.SetWork(Callback::Function<void()>(&ProcessServerBlock));
	clientRunner.SetWork(Callback::Function<void()>(&ProcessClientBlock));
	RtosRunnerSettings settings;
	settings.pollIntervalMs = transferSleepMs;
	settings.maximumSleepMs = transferSleepMs;
	VHAL_CHECK_EQ(serverRunner.Start(settings), ResultStatus::ok);
	VHAL_CHECK_EQ(clientRunner.Start(settings), ResultStatus::ok);

	Transfer *transfer = new Transfer();
	transfer->listener = new BatchListener(serverRunner);
	SocketListenerAdapter::Parameters parameters;
	parameters.port = servicePort;
	parameters.backlog = 2U;
	VHAL_CHECK_EQ(transfer->listener->SetParameters(parameters), ResultStatus::ok);
	transfer->listener->SetAcceptTimeout(20000U);
	transfer->port = new BatchClientPort(clientRunner);
	VHAL_CHECK_EQ(transfer->port->SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
	transfer->port->SetIoTimeout(ioTimeoutMs);

	CallSamples *idleCalls = new CallSamples();
	RunCalls(&clientRunner, idleCalls);
	PrintCalls("Call with the runner idle", *idleCalls, 0, INT64_MAX);

	CallSamples *transferCalls = new CallSamples();
	std::thread(RunCalls, &clientRunner, transferCalls).detach();
	std::thread(RunServer, transfer).detach();
	std::thread(RunClient, transfer).detach();

	int64 limitUs = MicrosecondsNow() + 60000000;
	while (!transfer->serverDone.load() && MicrosecondsNow() < limitUs) {
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}

	VHAL_CHECK(transfer->serverDone.load());
	VHAL_CHECK(transfer->clientOpened.load());
	VHAL_CHECK(transfer->matched.load());
	if (!transfer->serverDone.load()) {
		return;
	}

	int64 callsLimitUs = MicrosecondsNow() + 60000000;
	while (!transferCalls->done.load() && MicrosecondsNow() < callsLimitUs) {
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}

	VHAL_CHECK(transferCalls->done.load());
	PrintCalls("Call during the transfer", *transferCalls, transfer->startUs.load(), transfer->endUs.load());
	double seconds = static_cast<double>(transfer->endUs.load() - transfer->startUs.load()) / 1000000.0;
	std::printf("1 MB over the block link: %.3f s, %.2f MB/s\n", seconds, static_cast<double>(transferBytes) / seconds / 1000000.0);
	VHAL_CHECK(seconds < transferLimitSeconds);
}


}


// A link that brings its frames in the work function, as the USB link does, and has no service handler: the thread polls it, and it sends no kick.
class NoServiceBatchLink : public BatchLink {
public:
	explicit NoServiceBatchLink(MacAddress address) : BatchLink(address) {
	}


	ResultStatus SetServiceHandler(ServiceDelegate handler) override {
		static_cast<void>(handler);
		return ResultStatus::notSupported;
	}
};


constexpr std::size_t seenFrames = 2000U;
// The bounds of the time from a frame to the server's look at it. The thread polls every 2 ms, so half of the frames are seen within a few
// milliseconds. The bounds allow for a loaded PC: the largest one lies below the server's time-out of one second, which a frame that a pass does not
// count is seen at, so the check still tells the two apart.
constexpr double seenMedianLimitMs = 100.0;
constexpr int64 seenLimitUs = 900000;
// A generous bound for injecting all the frames and for the server to see them, so that a loaded PC does not fail the test. A frame that is lost keeps
// the server's count short, and then the test fails: the latencies are not taken.
constexpr int64 injectLimitUs = 120000000;
constexpr int64 seenWaitUs = 120000000;


// The link of the random-arrival test. Its own global, since the runner of this test lives on after the test, and the transfer below sets the
// links of its own runners.
BatchLink *seenServerLink = nullptr;


void ProcessSeenBlock() {
	seenServerLink->Process();
}


struct SeenServer {
	BatchServerRunner *runner = nullptr;
	NoServiceBatchLink *link = nullptr;
	std::atomic<bool> finished{ false };
	std::array<int64, seenFrames> seenUs{};
};


// The server: it waits for activity, then notes the time at which each frame released so far was first seen by it.
void RunSeenServer(SeenServer *server) {
	uint32 seen = 0U;
	std::size_t reported = 0U;
	while (reported < seenFrames) {
		seen = server->runner->WaitForActivity(seen, 1000U);
		int64 now = MicrosecondsNow();
		std::size_t released = server->link->Released();
		for (; reported < released && reported < seenFrames; reported++) {
			server->seenUs[reported] = now;
		}
	}

	server->finished.store(true);
}


// Frames arrive at random distances of 0 to 2 ms. A frame that is taken by a pass which the server's wait does not count is seen only at the
// server's time-out of one second. The distances are spun, since a sleep is not exact enough for them.
void EveryFrameIsSeenBeforeTheTimeOut() {
	NoServiceBatchLink *link = new NoServiceBatchLink(macServer);
	seenServerLink = link;
	BatchServerStack& stack = *new BatchServerStack(*link);
	BatchServerRunner& runner = *new BatchServerRunner(stack);
	runner.SetWork(Callback::Function<void()>(&ProcessSeenBlock));
	VHAL_CHECK_EQ(runner.Start(), ResultStatus::ok);

	SeenServer *server = new SeenServer();
	server->runner = &runner;
	server->link = link;
	std::thread(RunSeenServer, server).detach();

	std::array<int64, seenFrames> *sentUs = new std::array<int64, seenFrames>{};
	std::mt19937 random(7U);
	std::uniform_int_distribution<int64> distance(0, 2000);
	std::array<uint8, 60> frame{};
	int64 limitUs = MicrosecondsNow() + injectLimitUs;
	std::size_t injected = 0U;
	for (; injected < seenFrames && MicrosecondsNow() < limitUs; injected++) {
		int64 until = MicrosecondsNow() + distance(random);
		while (MicrosecondsNow() < until) {
			std::this_thread::yield();
		}

		(*sentUs)[injected] = MicrosecondsNow();
		while (link->Inject(frame) == ResultStatus::busy) {
			std::this_thread::yield();
		}
	}

	int64 waitUntil = MicrosecondsNow() + seenWaitUs;
	while (!server->finished.load() && MicrosecondsNow() < waitUntil) {
		std::this_thread::yield();
	}

	std::vector<int64> latencies;
	for (std::size_t index = 0U; index < injected && server->finished.load(); index++) {
		latencies.push_back(server->seenUs[index] - (*sentUs)[index]);
	}

	VHAL_CHECK_EQ(injected, seenFrames);
	VHAL_CHECK(!latencies.empty());
	if (latencies.empty()) {
		return;
	}

	double median = PrintLatencies("frames from a link with no service handler, seen by the server", latencies);
	std::sort(latencies.begin(), latencies.end());
	VHAL_CHECK(latencies.back() < seenLimitUs);
	VHAL_CHECK(median < seenMedianLimitMs);
}


// Windows wakes a wait at its timer tick, which is 15.6 ms by default. A resolution of 1 ms is asked for, so that the thread's poll every 2 ms is one.
int main() {
#if defined(_WIN32)
	timeBeginPeriod(1);
#endif

	EveryFrameIsSeenBeforeTheTimeOut();
	MegabyteOverBlockedLinkNeedsNoSleep();
	CheckCallerAndThreadGoOnInAFlood("1000 Hz");

	VhalCheck::ExitNow("TestRtosRunnerBatch");
}
