#include "RtosRunnerSupport.h"
#include <Protocols/Network/TcpIp/RtosRunner.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <thread>
#include <vector>


// The schedule of the runner's thread. An idle runner with open connections makes a handful of passes in two seconds, so its thread sleeps.
// A flood of frames makes passes that follow the frames, and the thread does not spin after it. A link without a service handler is polled
// every pollIntervalMs, and the echo still returns within 20 ms. A retransmission that a call arms wakes the thread at its deadline: the first
// data frame is lost, and the retransmission comes at its time-out of one second, not at the longest sleep of three seconds.
using namespace RunnerTest;


namespace {


constexpr uint32 ioTimeoutMs = 5000U;
constexpr std::size_t floodBytes = 4000U;


std::atomic<uint32> clientPasses{ 0U };
std::atomic<uint32> serverPasses{ 0U };


void CountClientPass() {
	clientPasses.fetch_add(1U);
}


void CountServerPass() {
	serverPasses.fetch_add(1U);
}


// Reads floodBytes bytes from the connection, in pieces of up to 256 bytes, and checks their values.
struct FloodReader {
	SocketAdapter *connection = nullptr;
	std::atomic<uint32> received{ 0U };
	std::atomic<bool> failed{ false };
};


void RunFloodReader(FloodReader *reader) {
	std::array<uint8, 256U> buffer{};
	while (reader->received.load() < floodBytes) {
		Result<uint32> got = reader->connection->ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
		if (got.IsErr()) {
			reader->failed.store(true);
			return;
		}

		for (uint32 index = 0U; index < got.Value(); index++) {
			uint32 position = reader->received.load() + index;
			if (buffer[index] != static_cast<uint8>(position)) {
				reader->failed.store(true);
			}
		}

		reader->received.fetch_add(got.Value());
	}
}


// Two seconds with the connection open and nothing sent: the client's runner, with a longest sleep of one second, makes at most five passes.
void IdleRunnerMakesFewPasses() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	pair->clientRunner.SetWork(Callback::Function<void()>(&CountClientPass));
	RtosRunnerSettings settings;
	settings.maximumSleepMs = 1000U;
	pair->Start(settings);

	ServerListener *listener = ListenOnServicePort(pair->serverRunner);
	Connected connected = ConnectPair(*pair, *listener, ioTimeoutMs);
	VHAL_CHECK(connected.client->IsOpen());

	std::this_thread::sleep_for(std::chrono::milliseconds(300));
	uint32 before = clientPasses.load();
	std::this_thread::sleep_for(std::chrono::milliseconds(2000));
	uint32 idlePasses = clientPasses.load() - before;
	std::printf("idle passes in two seconds: %u\n", idlePasses);
	VHAL_CHECK(idlePasses <= 5U);
	VHAL_CHECK(idlePasses >= 1U);
}


// A flood of 4000 bytes, one write for each byte, while a reader takes them. The passes follow the frames. Then the connection is idle for a
// second, and the thread makes at most five passes: after the work it sleeps, and it does not spin.
void FloodMakesPassesThenTheThreadSleeps() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	pair->serverRunner.SetWork(Callback::Function<void()>(&CountServerPass));
	RtosRunnerSettings settings;
	settings.maximumSleepMs = 1000U;
	pair->Start(settings);

	ServerListener *listener = ListenOnServicePort(pair->serverRunner);
	Connected connected = ConnectPair(*pair, *listener, ioTimeoutMs);
	VHAL_CHECK(connected.client->IsOpen());
	VHAL_CHECK(connected.server != nullptr);
	if (connected.server == nullptr) {
		return;
	}

	FloodReader *reader = new FloodReader();
	reader->connection = connected.server;
	std::thread(RunFloodReader, reader).detach();

	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	uint32 beforeFlood = serverPasses.load();
	for (std::size_t index = 0U; index < floodBytes; index++) {
		uint8 byte = static_cast<uint8>(index);
		VHAL_CHECK_EQ(connected.client->WriteByteArray(&byte, 1U), ResultStatus::ok);
	}

	int64 deadlineUs = MicrosecondsNow() + 10000000;
	while (reader->received.load() < floodBytes && MicrosecondsNow() < deadlineUs) {
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}

	VHAL_CHECK(reader->received.load() == floodBytes);
	VHAL_CHECK(!reader->failed.load());
	uint32 floodPasses = serverPasses.load() - beforeFlood;
	std::printf("passes during the flood of %zu bytes: %u\n", floodBytes, floodPasses);
	VHAL_CHECK(floodPasses <= 2U * floodBytes + 100U);

	std::this_thread::sleep_for(std::chrono::milliseconds(300));
	uint32 afterFlood = serverPasses.load();
	std::this_thread::sleep_for(std::chrono::milliseconds(1000));
	uint32 idlePasses = serverPasses.load() - afterFlood;
	std::printf("idle passes in one second after the flood: %u\n", idlePasses);
	VHAL_CHECK(idlePasses <= 5U);
}


// The client's link goes down with a byte waiting in the stack. Nothing in the stack is due by a clock while the link is down, so the runner's
// thread makes about one pass in each maximumSleepMs of 100, not one in each millisecond. When the link comes up, its service handler wakes the
// thread, and the byte is sent at once.
void LinkDownHoldsThePassesAndLinkUpWakesThem() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	pair->clientRunner.SetWork(Callback::Function<void()>(&CountClientPass));
	pair->Start();

	ServerListener *listener = ListenOnServicePort(pair->serverRunner);
	Connected connected = ConnectPair(*pair, *listener, ioTimeoutMs);
	VHAL_CHECK(connected.server != nullptr);
	if (connected.server == nullptr) {
		return;
	}

	pair->clientRunner.Call([pair](ClientStack& stack) {
		static_cast<void>(stack);
		pair->clientLink.SetUp(false);
	});

	uint8 byte = 9U;
	VHAL_CHECK_EQ(connected.client->WriteByteArray(&byte, 1U), ResultStatus::ok);
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	uint32 before = clientPasses.load();
	std::this_thread::sleep_for(std::chrono::milliseconds(1000));
	uint32 downPasses = clientPasses.load() - before;
	std::printf("passes in one second with the link down: %u\n", downPasses);
	VHAL_CHECK(downPasses <= 15U);

	pair->clientRunner.Call([pair](ClientStack& stack) {
		static_cast<void>(stack);
		pair->clientLink.SetUp(true);
	});

	uint8 received = 0U;
	int64 upUs = MicrosecondsNow();
	Result<uint32> read = connected.server->ReadByteArray(&received, 1U);
	int64 waitedMs = (MicrosecondsNow() - upUs) / 1000;
	std::printf("the byte after the link came up: %lld ms\n", static_cast<long long>(waitedMs));
	VHAL_CHECK(read.IsOk());
	VHAL_CHECK_EQ(received, byte);
	VHAL_CHECK(waitedMs < 2000);
}


// A frame that arrives in an interrupt (RunAsInterrupt, as the host port has it) wakes the runner's thread through the service handler, and the thread
// takes the frame at once. The kick is the thread's own signal, which an interrupt may send: the host port aborts when a wait is made in one.
void KickFromAnInterruptWakesTheThread() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	RtosRunnerSettings settings;
	settings.maximumSleepMs = 20000U;
	pair->Start(settings);
	std::this_thread::sleep_for(std::chrono::milliseconds(30));

	uint32 seen = pair->serverRunner.WaitForActivity(0U, 0U);
	std::array<uint8, 60> frame{};
	int64 startUs = MicrosecondsNow();
	OS::RtosWrapper::RunAsInterrupt([pair, &frame]() {
		static_cast<void>(pair->serverLink.Inject(frame));
	});
	uint32 changed = pair->serverRunner.WaitForActivity(seen, 10000U);
	int64 waitedUs = MicrosecondsNow() - startUs;
	bool taken = pair->serverRunner.Call([pair](ServerStack& stack) -> bool {
		static_cast<void>(stack);
		return pair->serverLink.PeekFrame().empty();
	});
	std::printf("frame from an interrupt taken after %lld us\n", static_cast<long long>(waitedUs));
	VHAL_CHECK(changed != seen);
	VHAL_CHECK(taken);
	VHAL_CHECK(waitedUs < 5000000);
}


// A link without a service handler is polled every pollIntervalMs, so the echo's answer still comes within 20 ms.
void LinkWithoutServiceHandlerIsPolled() {
	RunnerPair<> *pair = new RunnerPair<>(false, true);
	pair->Start();

	ServerListener *listener = ListenOnServicePort(pair->serverRunner);
	Connected connected = ConnectPair(*pair, *listener, ioTimeoutMs);
	VHAL_CHECK(connected.client->IsOpen());

	std::vector<int64> latencies = PingPongLatencies(*connected.client, connected.server, 100U);
	double median = PrintLatencies("polled link, ping-pong", latencies);
	VHAL_CHECK(median < 20.0);
}


// The first data frame of the client is lost. Its retransmission is due one initial time-out later, which the call that sent the frame arms, so the
// runner's thread wakes then. The longest sleep is three seconds, so a thread that waited for its sleep would deliver the byte three seconds late.
void RetransmissionWakesTheThreadAtItsDeadline() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	RtosRunnerSettings settings;
	settings.maximumSleepMs = 3000U;
	pair->Start(settings);

	ServerListener *listener = ListenOnServicePort(pair->serverRunner);
	Connected connected = ConnectPair(*pair, *listener, ioTimeoutMs);
	VHAL_CHECK(connected.server != nullptr);
	if (connected.server == nullptr) {
		return;
	}

	// The connection is set up and its earlier timers have run, so the runner's thread sleeps its longest sleep when the byte is written.
	std::this_thread::sleep_for(std::chrono::milliseconds(1500));
	pair->clientLink.DropNextSent(1U);
	uint8 byte = 77U;
	int64 sentUs = MicrosecondsNow();
	VHAL_CHECK_EQ(connected.client->WriteByteArray(&byte, 1U), ResultStatus::ok);

	uint8 received = 0U;
	Result<uint32> read = connected.server->ReadByteArray(&received, 1U);
	int64 waitedMs = (MicrosecondsNow() - sentUs) / 1000;
	std::printf("the byte of a lost frame came after %lld ms\n", static_cast<long long>(waitedMs));
	VHAL_CHECK(read.IsOk());
	VHAL_CHECK_EQ(received, byte);
	VHAL_CHECK(waitedMs >= 900);
	VHAL_CHECK(waitedMs < 2000);
}


}


// The byte waits while the client's link is down, and the first frame that goes out after the link comes up is lost. The retransmission is armed
// by a pass that the link's service handler wakes, and the byte arrives one initial time-out after that pass.
void RetransmissionArmedInAPassWakesTheThread() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	RtosRunnerSettings settings;
	settings.maximumSleepMs = 3000U;
	pair->Start(settings);

	ServerListener *listener = ListenOnServicePort(pair->serverRunner);
	Connected connected = ConnectPair(*pair, *listener, ioTimeoutMs);
	VHAL_CHECK(connected.server != nullptr);
	if (connected.server == nullptr) {
		return;
	}

	pair->clientRunner.Call([pair](ClientStack& stack) {
		static_cast<void>(stack);
		pair->clientLink.SetUp(false);
	});

	uint8 byte = 78U;
	VHAL_CHECK_EQ(connected.client->WriteByteArray(&byte, 1U), ResultStatus::ok);
	pair->clientLink.DropNextSent(1U);
	std::this_thread::sleep_for(std::chrono::milliseconds(100));

	int64 upUs = MicrosecondsNow();
	pair->clientRunner.Call([pair](ClientStack& stack) {
		static_cast<void>(stack);
		pair->clientLink.SetUp(true);
	});

	uint8 received = 0U;
	Result<uint32> read = connected.server->ReadByteArray(&received, 1U);
	int64 waitedMs = (MicrosecondsNow() - upUs) / 1000;
	std::printf("the byte of a frame lost after the link came up: %lld ms\n", static_cast<long long>(waitedMs));
	VHAL_CHECK(read.IsOk());
	VHAL_CHECK_EQ(received, byte);
	VHAL_CHECK(waitedMs >= 900);
	VHAL_CHECK(waitedMs < 2000);
}


// Opens a connection from the client's stack to a listener of the server's stack, through the stacks' calls, and waits until it is established.
// Nothing is accepted: the handshake completes in the listener's backlog.
TcpIp::TcpSocket OpenThroughListener(RunnerPair<>& pair, uint16 port) {
	Result<TcpIp::TcpListener> listener = pair.serverRunner.Call([port](ServerStack& stack) -> Result<TcpIp::TcpListener> {
		return stack.ListenTcp(port, TcpIp::TcpListenerSettings{});
	});
	VHAL_CHECK(listener.IsOk());

	TcpIp::TcpSocketSettings settings;
	settings.noDelay = true;
	settings.connectTimeoutMs = 5000U;
	Result<TcpIp::TcpSocket> connected = pair.clientRunner.Call([port, settings](ClientStack& stack) -> Result<TcpIp::TcpSocket> {
		return stack.ConnectTcp(Endpoint{ addressServer, port }, settings);
	});
	VHAL_CHECK(connected.IsOk());
	TcpIp::TcpSocket socket = connected.IsOk() ? connected.Value() : TcpIp::TcpSocket{};
	bool established = pair.clientRunner.Wait(5000U, [socket](ClientStack& stack) -> bool {
		Result<TcpIp::TcpStatus> status = stack.StatusOf(socket);
		return status.IsOk() && status.Value().state == TcpIp::TcpState::established;
	});
	VHAL_CHECK(established);
	return socket;
}


// The server's link swallows what it gets and sends nothing, so the client's data is never acknowledged.
void SetServerSilent(RunnerPair<>& pair) {
	pair.serverRunner.Call([&pair](ServerStack& stack) {
		static_cast<void>(stack);
		pair.serverLink.SetUp(false);
	});
}


// Checks, at the wire, that the first frame after the write is followed by its retransmission one initial time-out later (1000 ms), which is
// 1 s to 1.5 s. The runner's longest sleep is 20 s, and nothing touches the runner after the write, so only the call that arms the timer, or the
// pass that sends the frame, can wake the thread in time.
void CheckRetransmissionAtItsTimeOut(RunnerPair<>& pair, std::size_t base) {
	std::size_t sent = pair.clientLink.SentCount();
	std::printf("frames sent after the write: %zu\n", sent - base);
	VHAL_CHECK(sent >= base + 2U);
	if (sent >= base + 2U) {
		int64 gapMs = (pair.clientLink.SentAtUs(base + 1U) - pair.clientLink.SentAtUs(base)) / 1000;
		std::printf("the retransmission came %lld ms after the frame\n", static_cast<long long>(gapMs));
		VHAL_CHECK(gapMs >= 900);
		VHAL_CHECK(gapMs <= 1500);
	}
}


// A write by Call on an established connection whose peer is silent. Nothing else touches the runner, so the retransmission is due only through
// the signal that the call sends when it arms the timer.
void RetransmissionAfterASilentPeerIsOnTime() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	RtosRunnerSettings settings;
	settings.maximumSleepMs = 20000U;
	pair->Start(settings);
	TcpIp::TcpSocket socket = OpenThroughListener(*pair, 7100U);
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	SetServerSilent(*pair);

	std::size_t base = pair->clientLink.SentCount();
	uint8 byte = 5U;
	std::span<const uint8> bytes(&byte, 1U);
	Result<uint32> written = pair->clientRunner.Call([socket, bytes](ClientStack& stack) -> Result<uint32> {
		return stack.SendTcp(socket, bytes);
	});
	VHAL_CHECK(written.IsOk());
	std::this_thread::sleep_for(std::chrono::milliseconds(2500));
	CheckRetransmissionAtItsTimeOut(*pair, base);
}


// The same write by a zero-timeout Wait whose condition sends: the condition may change the stack, so the Wait checks the deadline after its
// question, although its time-out is 0.
void RetransmissionAfterAZeroWaitIsOnTime() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	RtosRunnerSettings settings;
	settings.maximumSleepMs = 20000U;
	pair->Start(settings);
	TcpIp::TcpSocket socket = OpenThroughListener(*pair, 7101U);
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	SetServerSilent(*pair);

	std::size_t base = pair->clientLink.SentCount();
	uint8 byte = 6U;
	std::span<const uint8> bytes(&byte, 1U);
	bool written = pair->clientRunner.Wait(0U, [socket, bytes](ClientStack& stack) -> bool {
		return stack.SendTcp(socket, bytes).IsOk();
	});
	VHAL_CHECK(written);
	std::this_thread::sleep_for(std::chrono::milliseconds(2500));
	CheckRetransmissionAtItsTimeOut(*pair, base);
}


// The same write by a Wait whose question sends and answers false. The question may change the stack, so the Wait checks the deadline after every
// question, whatever its answer. With the runner's sleep at 30000 ms, only that check brings the retransmission on time.
void RetransmissionAfterAFalseQuestionIsOnTime() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	RtosRunnerSettings settings;
	settings.maximumSleepMs = 30000U;
	pair->Start(settings);
	TcpIp::TcpSocket socket = OpenThroughListener(*pair, 7103U);
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	SetServerSilent(*pair);

	std::size_t base = pair->clientLink.SentCount();
	uint8 byte = 8U;
	std::span<const uint8> bytes(&byte, 1U);
	bool answer = pair->clientRunner.Wait(0U, [socket, bytes](ClientStack& stack) -> bool {
		static_cast<void>(stack.SendTcp(socket, bytes));
		return false;
	});
	VHAL_CHECK(!answer);
	std::this_thread::sleep_for(std::chrono::milliseconds(2500));
	CheckRetransmissionAtItsTimeOut(*pair, base);
}


// The write is queued while the client's link is down. The first frame goes out in the pass that the link's coming up wakes, and that pass arms the
// retransmission: the runner's thread must cut its sleep to that deadline, since nothing but the pass itself is due.
void RetransmissionArmedByAPassIsOnTime() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	RtosRunnerSettings settings;
	settings.maximumSleepMs = 20000U;
	pair->Start(settings);
	TcpIp::TcpSocket socket = OpenThroughListener(*pair, 7102U);
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	SetServerSilent(*pair);

	pair->clientRunner.Call([pair](ClientStack& stack) {
		static_cast<void>(stack);
		pair->clientLink.SetUp(false);
	});
	std::size_t base = pair->clientLink.SentCount();
	uint8 byte = 7U;
	std::span<const uint8> bytes(&byte, 1U);
	Result<uint32> written = pair->clientRunner.Call([socket, bytes](ClientStack& stack) -> Result<uint32> {
		return stack.SendTcp(socket, bytes);
	});
	VHAL_CHECK(written.IsOk());
	pair->clientRunner.Call([pair](ClientStack& stack) {
		static_cast<void>(stack);
		pair->clientLink.SetUp(true);
	});
	std::this_thread::sleep_for(std::chrono::milliseconds(2500));
	CheckRetransmissionAtItsTimeOut(*pair, base);
}


// A link that holds one frame at a time and never signals it. The work function of the runner brings the next frame, as a USB device does that
// takes the frames of one block one after another.
class QuietLink : public EthernetLink {
private:
	std::array<uint8, EthernetLink::MinFrameSize> frame{};
	std::size_t length = 0U;


public:
	void BringFrame() {
		length = frame.size();
	}


	MacAddress GetMacAddress() const override {
		return macClient;
	}


	uint16 GetMtu() const override {
		return EthernetLink::DefaultMtu;
	}


	bool IsLinkUp() const override {
		return true;
	}


	ResultStatus SetLinkStateHandler(LinkStateDelegate handler) override {
		static_cast<void>(handler);
		return ResultStatus::ok;
	}


	ResultStatus SetServiceHandler(ServiceDelegate handler) override {
		static_cast<void>(handler);
		return ResultStatus::ok;
	}


	ResultStatus SendFrame(std::span<const uint8> sent) override {
		static_cast<void>(sent);
		return ResultStatus::ok;
	}


	std::span<const uint8> PeekFrame() override {
		return std::span<const uint8>(frame.data(), length);
	}


	ResultStatus ReleaseFrame(std::span<const uint8> released) override {
		static_cast<void>(released);
		length = 0U;
		return ResultStatus::ok;
	}
};


// Forty frames come one after another, and nothing signals the thread. A pass takes four rounds, so frames wait at the end of nine passes: the
// thread must go on at once. A thread that slept there would sleep for its longest sleep of 30000 ms.
void WaitingFramesNeedNoSignal() {
	constexpr uint32 frameCount = 40U;
	QuietLink *link = new QuietLink();
	ClientStack *stack = new ClientStack(*link);
	ClientRunner *runner = new ClientRunner(*stack);
	std::atomic<uint32> *brought = new std::atomic<uint32>(0U);
	runner->SetWork(Callback::Function<void()>([link, brought]() {
		if (brought->load() < frameCount) {
			link->BringFrame();
			brought->fetch_add(1U);
		}
	}));

	RtosRunnerSettings settings;
	settings.maximumSleepMs = 30000U;
	VHAL_CHECK_EQ(runner->Start(settings), ResultStatus::ok);
	for (uint32 waitedMs = 0U; waitedMs < 5000U && brought->load() < frameCount; waitedMs += 10U) {
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	}

	VHAL_CHECK_EQ(brought->load(), frameCount);
}


int main() {
	WaitingFramesNeedNoSignal();
	IdleRunnerMakesFewPasses();
	FloodMakesPassesThenTheThreadSleeps();
	LinkDownHoldsThePassesAndLinkUpWakesThem();
	KickFromAnInterruptWakesTheThread();
	LinkWithoutServiceHandlerIsPolled();
	RetransmissionWakesTheThreadAtItsDeadline();
	RetransmissionArmedInAPassWakesTheThread();
	RetransmissionAfterASilentPeerIsOnTime();
	RetransmissionAfterAZeroWaitIsOnTime();
	RetransmissionAfterAFalseQuestionIsOnTime();
	RetransmissionArmedByAPassIsOnTime();

	VhalCheck::ExitNow("TestRtosRunnerSchedule");
}
