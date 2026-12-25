#include <VHAL.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>
#include <zephyr/ztest.h>

#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/Http/HttpClient.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Protocols/Network/Http/HttpServer.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/RtosRunner.h>
#include <Protocols/Network/TcpIp/SocketListenerPort.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/IAllocator.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>


// The threaded runner of the TCP/IP stack on the Zephyr kernel, under native_sim. Two stacks sit on one simulated wire, each with a runner that
// has a thread of its own. The tests run sockets, a listener and an HTTP server in threads of their own.
//
// Simulated time. The kernel's clock is the time of this suite. It moves only when no thread is ready to run, so a thread that computes holds it
// still, and a sleep returns at its exact millisecond. The first test measures both: a sleep of 1000 ms costs the host far less than a second, and
// a sleep of 10 ms beside a job that computes for 200 ms of host time still lasts exactly 10 ms of simulated time. The times in the tests are
// simulated milliseconds, and the assertions compare them with exact values.
//
// Waits and sleeps on this port. Zephyr's relative time-out is "at least N ticks": kernel/timeout.c:216-218 adds one tick when the call is not
// made on a tick edge. So k_msleep(1000) lasts 1001 ms, and a time-out of N ticks ends after N + 1. The runner's OS::Rtos::WaitRoundedUp adds
// one more tick (a wait of t ms is WaitRoundedUp(t) = t + 1 ms at 1000 Hz), so a runner's wait of t ms ends after t + 2 ms: a 1 ms time-out
// at 3 ms, one of 200 ms at 202 ms, a retransmission timer of 1000 ms fires at 1002 ms. An idle runner with maximumSleepMs of 1000 makes one pass
// per 1002 ms, a link without a service handler is polled every 4 ms (pollIntervalMs of 2), and a waiter with no free bit asks again after 4 ms.
// On FreeRTOS, where the time-out is not extended, the same waits end one tick earlier; the extra tick is a platform difference (see the report
// of the port), and the assertions here are the values measured on this port.
//
// Stack sizes. The runners' threads, the HTTP server's thread and the job threads have 1024 words. The last test prints the stack in use of each
// named thread. These numbers come from native_sim, a 64-bit host, where pointers take 8 bytes; on a 32-bit target the same code uses less stack,
// so the numbers here are an upper bound for the target, and the target measures its own.
//
// The wire. WireLink is a class of this suite with the semantics of the host helper ThreadedLink. Its queue is guarded by an OS mutex, and a
// service handler is called outside that mutex. Under native_sim one thread runs at a time and switches only inside a kernel call, so the
// stacks' random source is a plain counter.
namespace {


// The addresses and the constants of the tests.
constexpr MacAddress macServer{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A } };
constexpr MacAddress macClient{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0B } };
constexpr Ipv4Address addressServer(192, 168, 1, 10);
constexpr Ipv4Address addressClient(192, 168, 1, 1);
constexpr Ipv4Address netmask24(255, 255, 255, 0);
constexpr Ipv4Address noAddress{};
constexpr uint16 servicePort = 7000U;
constexpr uint32 ioTimeoutMs = 2000U;
constexpr std::size_t runnerStackDepth = 1024U;
constexpr std::size_t jobStackDepth = 1024U;
constexpr std::size_t jobCount = 32U;
constexpr std::size_t maximumRounds = 300U;
constexpr std::size_t laneBytes = 4096U;
constexpr std::size_t pieceBytes = 256U;
constexpr std::size_t httpClientCount = 3U;
constexpr std::size_t httpHeapBytes = 65536U;


// The random source of both stacks.
uint32 randomCalls = 0U;


uint32 StackRandom() {
	randomCalls = randomCalls + 1U;
	return randomCalls * 2654435761U + 0x1234567U;
}


constexpr auto BuildClientStack() {
	return TcpIp::InterfaceBuilder().Clock<&System::GetTick32>().Random<&StackRandom>().Tcp(8U).ArpPending(2U);
}


constexpr auto BuildServerStack() {
	return TcpIp::InterfaceBuilder().Clock<&System::GetTick32>().Random<&StackRandom>().Tcp(8U).TcpListeners(2U).ArpPending(2U);
}


using ClientStack = TcpIp::Interface<&BuildClientStack>;
using ServerStack = TcpIp::Interface<&BuildServerStack>;
using ServerRunner = RtosRunner<ServerStack, runnerStackDepth>;


template <std::size_t Waiters>
using ClientRunnerOf = RtosRunner<ClientStack, runnerStackDepth, Waiters>;


template <std::size_t Waiters>
using PortOf = SocketPort<ClientRunnerOf<Waiters>>;


using ClientPort = PortOf<8U>;
using ServerListener = SocketListenerPort<ServerRunner, 4U>;


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* what) {
	zassert_equal(static_cast<int>(actual), static_cast<int>(expected), "%s", what);
}


int64 NowMs() {
	return k_uptime_get();
}


// A link of the suite. A frame that one end sends is queued at the other end, and that end's service handler runs after the frame is queued:
// the handler only signals its runner's thread. The queue, the drop count and the log of send times are guarded by an OS mutex, which is never
// held while the other end or a handler runs. A link built without service refuses SetServiceHandler(), so its runner polls it.
class WireLink : public EthernetLink {
public:
	static constexpr std::size_t queueDepth = 16U;
	static constexpr std::size_t sentLogDepth = 32U;


private:
	struct Slot {
		std::array<uint8, EthernetLink::MaxFrameSize> bytes{};
		std::size_t length = 0U;
	};


	mutable OS::Mutex guard;
	MacAddress mac{};
	bool withService = true;
	bool up = true;
	std::size_t dropsLeft = 0U;
	WireLink* peer = nullptr;
	std::array<Slot, queueDepth> queue{};
	std::size_t queueHead = 0U;
	std::size_t queueCount = 0U;
	LinkStateDelegate stateHandler{};
	ServiceDelegate serviceHandler{};
	std::array<int64, sentLogDepth> sentLog{};
	std::size_t sentCount = 0U;


public:
	explicit WireLink(MacAddress address, bool serviceGiven) : mac(address), withService(serviceGiven) {
	}


	WireLink(const WireLink&) = delete;
	WireLink& operator=(const WireLink&) = delete;


	// Wires two ends together. Each one sends to the other.
	static void Connect(WireLink& first, WireLink& second) {
		first.peer = &second;
		second.peer = &first;
	}


	// The next count frames that this end sends vanish on the wire, and SendFrame still returns ok.
	void DropNextSent(std::size_t count) {
		guard.Lock(OS::Mutex::waitForEver);
		dropsLeft = count;
		guard.UnLock();
	}


	// Queues a frame at this end, as the wire does, without calling the service handler: the frame waits until RaiseService() is called.
	ResultStatus Enqueue(std::span<const uint8> frame) {
		guard.Lock(OS::Mutex::waitForEver);
		if (queueCount == queueDepth) {
			guard.UnLock();
			return ResultStatus::busy;
		}

		Slot& slot = queue[(queueHead + queueCount) % queueDepth];
		std::copy(frame.begin(), frame.end(), slot.bytes.begin());
		slot.length = frame.size();
		queueCount++;
		guard.UnLock();
		return ResultStatus::ok;
	}


	// Calls the service handler, as a link does from an interrupt. The handler is the runner's, and it only signals the runner's thread.
	void RaiseService() {
		if (serviceHandler) {
			serviceHandler();
		}
	}


	std::size_t SentCount() {
		guard.Lock(OS::Mutex::waitForEver);
		std::size_t count = sentCount;
		guard.UnLock();
		return count;
	}


	// The simulated time at which the frame with the index left, in milliseconds, for the first sentLogDepth frames; -1 beyond them.
	int64 SentAtMs(std::size_t index) {
		guard.Lock(OS::Mutex::waitForEver);
		int64 when = index < sentLog.size() ? sentLog[index] : -1;
		guard.UnLock();
		return when;
	}


	MacAddress GetMacAddress() const override {
		return mac;
	}


	uint16 GetMtu() const override {
		return EthernetLink::DefaultMtu;
	}


	bool IsLinkUp() const override {
		guard.Lock(OS::Mutex::waitForEver);
		bool state = up;
		guard.UnLock();
		return state;
	}


	ResultStatus SetLinkStateHandler(LinkStateDelegate handler) override {
		stateHandler = handler;
		return ResultStatus::ok;
	}


	ResultStatus SetServiceHandler(ServiceDelegate handler) override {
		if (!withService) {
			return ResultStatus::notSupported;
		}

		serviceHandler = handler;
		return ResultStatus::ok;
	}


	ResultStatus SendFrame(std::span<const uint8> frame) override {
		guard.Lock(OS::Mutex::waitForEver);
		if (!up) {
			guard.UnLock();
			return ResultStatus::notReady;
		}

		if (sentCount < sentLog.size()) {
			sentLog[sentCount] = NowMs();
		}

		sentCount++;
		if (dropsLeft > 0U) {
			dropsLeft--;
			guard.UnLock();
			return ResultStatus::ok;
		}

		guard.UnLock();
		if (frame.size() < MinFrameSize || frame.size() > MaxFrameSize) {
			return ResultStatus::invalidParameter;
		}

		if (peer == nullptr) {
			return ResultStatus::ok;
		}

		ResultStatus queued = peer->Enqueue(frame);
		if (queued == ResultStatus::ok) {
			peer->RaiseService();
		}

		return queued;
	}


	// The head of the receive queue. The span stays valid until ReleaseFrame, since Enqueue writes only behind the head.
	std::span<const uint8> PeekFrame() override {
		guard.Lock(OS::Mutex::waitForEver);
		if (queueCount == 0U) {
			guard.UnLock();
			return {};
		}

		const Slot& head = queue[queueHead];
		std::span<const uint8> frame(head.bytes.data(), head.length);
		guard.UnLock();
		return frame;
	}


	ResultStatus ReleaseFrame(std::span<const uint8> frame) override {
		guard.Lock(OS::Mutex::waitForEver);
		if (queueCount == 0U) {
			guard.UnLock();
			return ResultStatus::notFound;
		}

		const Slot& head = queue[queueHead];
		if (frame.data() != head.bytes.data() || frame.size() != head.length) {
			guard.UnLock();
			return ResultStatus::invalidParameter;
		}

		queueHead = (queueHead + 1U) % queueDepth;
		queueCount--;
		guard.UnLock();
		return ResultStatus::ok;
	}
};


// Two stacks on one wire, the server at 192.168.1.10 and the client at 192.168.1.1, each with its runner. A pair is a static object: its runners'
// threads run until the program ends, so a pair is never destroyed, and each test takes a pair of its own.
template <std::size_t ClientWaiters = 8U>
class Pair {
public:
	WireLink serverLink;
	WireLink clientLink;
	ServerStack server;
	ClientStack client;
	ServerRunner serverRunner;
	ClientRunnerOf<ClientWaiters> clientRunner;
	ServerListener listener;


	Pair(bool serverServices, bool clientServices) :
		serverLink(macServer, serverServices),
		clientLink(macClient, clientServices),
		server(serverLink),
		client(clientLink),
		serverRunner(server),
		clientRunner(client),
		listener(serverRunner) {
		WireLink::Connect(serverLink, clientLink);
	}


	Pair(const Pair&) = delete;
	Pair& operator=(const Pair&) = delete;


	// Sets the addresses of both stacks, then starts both runners with the settings given. The threads are named tcpip-server and tcpip-client.
	void Start(const RtosRunnerSettings& settings) {
		ExpectStatus(serverRunner.Call([](ServerStack& stack) -> ResultStatus {
			return stack.SetAddress(addressServer, netmask24, noAddress);
		}), ResultStatus::ok, "the server address");
		ExpectStatus(clientRunner.Call([](ClientStack& stack) -> ResultStatus {
			return stack.SetAddress(addressClient, netmask24, noAddress);
		}), ResultStatus::ok, "the client address");

		RtosRunnerSettings serverSettings = settings;
		serverSettings.name = "tcpip-server";
		ExpectStatus(serverRunner.Start(serverSettings), ResultStatus::ok, "the server runner");

		RtosRunnerSettings clientSettings = settings;
		clientSettings.name = "tcpip-client";
		ExpectStatus(clientRunner.Start(clientSettings), ResultStatus::ok, "the client runner");
	}


	// Listens on servicePort with a pool of four connections.
	void Listen() {
		SocketListenerAdapter::Parameters parameters;
		parameters.port = servicePort;
		parameters.backlog = 4U;
		ExpectStatus(listener.SetParameters(parameters), ResultStatus::ok, "the listener");
	}
};


// The threads of the suite. A job runs one function with its argument, once, and gives jobsFinished when the function returns. A function that
// never returns, the HTTP server's loop, never gives it.
K_SEM_DEFINE(jobsFinished, 0, 64);
K_SEM_DEFINE(readerRound, 0, 1024);


class JobThread : public OS::ThreadStatic<jobStackDepth> {
public:
	void (*function)(void*) = nullptr;
	void* argument = nullptr;


	void Execute() override {
		function(argument);
		k_sem_give(&jobsFinished);
	}
};


JobThread jobs[jobCount];


std::size_t jobsStarted = 0U;


void StartJob(void (*function)(void*), void* argument, OS::ThreadPriority priority = OS::ThreadPriority::normal) {
	zassert_true(jobsStarted < jobCount, "the job pool is empty");
	JobThread& job = jobs[jobsStarted];
	jobsStarted = jobsStarted + 1U;
	job.function = function;
	job.argument = argument;
	OS::Rtos::CreateThread(job, priority, "job");
}


// Waits until count jobs have ended, within timeoutMs of simulated time. True when they all ended in time.
bool WaitForJobs(std::size_t count, uint32 timeoutMs) {
	int64 deadline = NowMs() + timeoutMs;
	for (std::size_t index = 0U; index < count; index++) {
		int64 left = deadline - NowMs();
		if (left < 0) {
			left = 0;
		}

		if (k_sem_take(&jobsFinished, K_MSEC(left)) != 0) {
			return false;
		}
	}

	return true;
}


// The byte of a stream at an index: each stream has its own pattern.
uint8 PatternByte(std::size_t stream, std::size_t index) {
	return static_cast<uint8>(stream * 37U + index * 7U);
}


template <std::size_t Waiters>
void PrepareClientPort(PortOf<Waiters>& port, uint32 timeoutMs) {
	ExpectStatus(port.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok, "the port parameters");
	port.SetIoTimeout(timeoutMs);
}


template <std::size_t Waiters>
void OpenClientPort(PortOf<Waiters>& port, uint32 timeoutMs) {
	PrepareClientPort(port, timeoutMs);
	ExpectStatus(port.Open("192.168.1.10", servicePort), ResultStatus::ok, "the connection");
}


SocketAdapter* AcceptOne(ServerListener& listener) {
	Result<SocketAdapter *> accepted = listener.Accept();
	zassert_true(accepted.IsOk(), "the listener accepted no connection");
	return accepted.IsOk() ? accepted.Value() : nullptr;
}


// The echo of the first test: it reads one byte and writes it back, for bytes bytes.
struct EchoArgument {
	SocketAdapter* connection = nullptr;
	std::size_t bytes = 0U;
	bool failed = false;
};


void EchoBytes(void* argument) {
	EchoArgument* echo = static_cast<EchoArgument*>(argument);
	for (std::size_t index = 0U; index < echo->bytes; index++) {
		uint8 byte = 0U;
		Result<uint32> got = echo->connection->ReadByteArray(&byte, 1U);
		if (got.IsErr() || got.Value() != 1U || echo->connection->WriteByteArray(&byte, 1U) != ResultStatus::ok) {
			echo->failed = true;
			return;
		}
	}
}


// A client of the four-socket test: it writes laneBytes, reads them back, and compares them.
struct LaneArgument {
	ClientPort* port = nullptr;
	std::size_t index = 0U;
	bool matched = false;
	std::array<uint8, laneBytes> sent{};
	std::array<uint8, laneBytes> echoed{};
};


void RunLane(void* argument) {
	LaneArgument* lane = static_cast<LaneArgument*>(argument);
	for (std::size_t index = 0U; index < laneBytes; index++) {
		lane->sent[index] = PatternByte(lane->index, index);
	}

	bool ok = lane->port->Open("192.168.1.10", servicePort) == ResultStatus::ok;
	ok = ok && lane->port->WriteByteArray(lane->sent.data(), static_cast<uint32>(laneBytes)) == ResultStatus::ok;

	std::size_t received = 0U;
	while (ok && received < laneBytes) {
		Result<uint32> got = lane->port->ReadByteArray(lane->echoed.data() + received, static_cast<uint32>(laneBytes - received));
		if (got.IsErr() || got.Value() == 0U) {
			ok = false;
			break;
		}

		received = received + got.Value();
	}

	lane->matched = ok && received == laneBytes && lane->sent == lane->echoed;
	static_cast<void>(lane->port->Close());
}


// The listener's thread of the four-socket test: it accepts the lanes one after the other, and echoes each in pieces.
struct ListenerArgument {
	ServerListener* listener = nullptr;
	std::size_t lanes = 0U;
	bool failed = false;
};


void RunEchoListener(void* argument) {
	ListenerArgument* echo = static_cast<ListenerArgument*>(argument);
	std::array<uint8, pieceBytes> piece{};
	for (std::size_t lane = 0U; lane < echo->lanes; lane++) {
		SocketAdapter* connection = AcceptOne(*echo->listener);
		if (connection == nullptr) {
			echo->failed = true;
			return;
		}

		std::size_t total = 0U;
		while (total < laneBytes) {
			uint32 want = static_cast<uint32>(std::min(pieceBytes, laneBytes - total));
			Result<uint32> got = connection->ReadByteArray(piece.data(), want);
			if (got.IsErr() || got.Value() == 0U || connection->WriteByteArray(piece.data(), got.Value()) != ResultStatus::ok) {
				echo->failed = true;
				return;
			}

			total = total + got.Value();
		}
	}
}


// A reader of the wait tests: it reads one byte per round and checks that it is the round's value. It stores the simulated time of each wake,
// and gives readerRound after each read.
struct ReaderArgument {
	SocketAdapter* connection = nullptr;
	std::size_t rounds = 0U;
	std::size_t completed = 0U;
	bool failed = false;
	bool reportRounds = false;
	std::array<int64, maximumRounds> wokeMs{};
};


void ResetReader(ReaderArgument& reader, SocketAdapter* connection, std::size_t rounds) {
	reader.connection = connection;
	reader.rounds = rounds;
	reader.completed = 0U;
	reader.failed = false;
	reader.reportRounds = false;
}


void ReadRounds(void* argument) {
	ReaderArgument* reader = static_cast<ReaderArgument*>(argument);
	for (std::size_t round = 0U; round < reader->rounds; round++) {
		uint8 byte = 0U;
		Result<uint32> got = reader->connection->ReadByteArray(&byte, 1U);
		reader->wokeMs[round] = NowMs();
		if (got.IsErr() || got.Value() != 1U || byte != static_cast<uint8>(round)) {
			reader->failed = true;
			return;
		}

		reader->completed = round + 1U;
		if (reader->reportRounds) {
			k_sem_give(&readerRound);
		}
	}
}


// The counters of the schedule tests. Each one is used by one runner only.
uint32 workPasses = 0U;
uint32 idlePasses = 0U;
uint32 polledPasses = 0U;


void CountWorkPass() {
	workPasses = workPasses + 1U;
}


void CountIdlePass() {
	idlePasses = idlePasses + 1U;
}


void CountPolledPass() {
	polledPasses = polledPasses + 1U;
}


// The ARP request of the timer test: from the client to the server's address, padded to the minimum frame size. The server answers it.
constexpr std::array<uint8, 60> arpRequest{
	0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
	0x02, 0x00, 0x00, 0x00, 0x00, 0x0B,
	0x08, 0x06,
	0x00, 0x01, 0x08, 0x00, 0x06, 0x04, 0x00, 0x01,
	0x02, 0x00, 0x00, 0x00, 0x00, 0x0B,
	0xC0, 0xA8, 0x01, 0x01,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0xC0, 0xA8, 0x01, 0x0A,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};


// A pair of objects of the timer test. The expiry runs in interrupt context: it calls the service handler of the server's link, and records what
// it saw. It does not touch the link's queue, which is guarded by a mutex that an interrupt may not take.
Pair<> pairKick(true, true);
std::optional<ClientPort> kickClient;
volatile bool kickRaised = false;
volatile bool kickInterrupt = false;
volatile int64 kickMs = 0;


void KickExpiry([[maybe_unused]] struct k_timer* timer) {
	kickInterrupt = System::IsInterrupt();
	kickMs = NowMs();
	kickRaised = true;
	pairKick.serverLink.RaiseService();
}


K_TIMER_DEFINE(kickTimer, KickExpiry, nullptr);


// A job that computes without sleeping, for the time model test.
struct ComputeArgument {
	std::chrono::milliseconds duration{ 200 };
};


ComputeArgument computeArgument;


void ComputeForHostTime(void* argument) {
	ComputeArgument* compute = static_cast<ComputeArgument*>(argument);
	std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
	volatile uint32 spin = 0U;
	while (std::chrono::steady_clock::now() - start < compute->duration) {
		spin = spin + 1U;
	}
}


// The caller of the lock tests: it calls the runner in a loop, and counts the calls that returned.
struct CallerArgument {
	ServerRunner* runner = nullptr;
	std::size_t calls = 0U;
	std::size_t completed = 0U;
};


void CallInLoop(void* argument) {
	CallerArgument* caller = static_cast<CallerArgument*>(argument);
	for (std::size_t index = 0U; index < caller->calls; index++) {
		static_cast<void>(caller->runner->Call([](ServerStack& stack) -> uint32 {
			return stack.Now();
		}));
		caller->completed = index + 1U;
	}
}


// The sink of the flood test: it reads the bytes of the stream and checks each one against its pattern.
struct DrainArgument {
	SocketAdapter* connection = nullptr;
	std::size_t bytes = 0U;
	std::size_t received = 0U;
	bool failed = false;
};


void DrainBytes(void* argument) {
	DrainArgument* drain = static_cast<DrainArgument*>(argument);
	std::array<uint8, pieceBytes> piece{};
	while (drain->received < drain->bytes) {
		uint32 want = static_cast<uint32>(std::min(pieceBytes, drain->bytes - drain->received));
		Result<uint32> got = drain->connection->ReadByteArray(piece.data(), want);
		if (got.IsErr() || got.Value() == 0U) {
			drain->failed = true;
			return;
		}

		for (uint32 index = 0U; index < got.Value(); index++) {
			if (piece[index] != PatternByte(0U, drain->received + index)) {
				drain->failed = true;
			}
		}

		drain->received = drain->received + got.Value();
	}
}


// The HTTP server of the last test, with the loop of its thread: the server takes what has come, then the thread waits for the next activity.
void HelloHandler(HttpExchange& exchange) {
	exchange.Respond(200U, "hello");
}


void ChunkedHandler(HttpExchange& exchange) {
	exchange.Begin(200U);
	exchange.StartChunked();
	exchange.WriteBody(std::span<const uint8>(reinterpret_cast<const uint8 *>("hello"), 5U));
	exchange.WriteBody(std::span<const uint8>(reinterpret_cast<const uint8 *>(" "), 1U));
	exchange.WriteBody(std::span<const uint8>(reinterpret_cast<const uint8 *>("world"), 5U));
	exchange.FinishBody();
}


using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder()
		.Get("/hello", &HelloHandler)
		.Get("/chunked", &ChunkedHandler);
}>;


using HttpServerType = HttpServer<Routes, 4, 256, 256>;


struct HttpServerLoop {
	HttpServerType* server = nullptr;
	ServerRunner* runner = nullptr;
};


void RunHttpServer(void* argument) {
	HttpServerLoop* loop = static_cast<HttpServerLoop*>(argument);
	uint32 seen = 0U;
	for (;;) {
		loop->server->Process();
		seen = loop->runner->WaitForActivity(seen, 100U);
	}
}


// The body of a response, read whole into a fixed buffer. Bytes beyond the buffer are counted, not kept.
struct BodyText {
	std::array<char, 64> bytes{};
	std::size_t length = 0U;
};


struct HttpClientArgument {
	ClientPort* port = nullptr;
	std::array<uint8, httpHeapBytes> heapBytes{};
	std::size_t exchanges = 0U;
	bool matched = false;
};


bool ReadBodyText(HttpClient& http, BodyText& body) {
	ResultStatus read = http.ReadBody([&body](std::span<const uint8> piece) -> ResultStatus {
		for (uint8 value : piece) {
			if (body.length < body.bytes.size()) {
				body.bytes[body.length] = static_cast<char>(value);
			}

			body.length = body.length + 1U;
		}

		return ResultStatus::ok;
	});
	return read == ResultStatus::ok;
}


// One request over the client, whose status and body are compared with the expected ones.
bool Exchange(HttpClient& http, const char* url, uint16 expectedStatus, std::string_view expectedBody, HttpClientArgument& client) {
	HttpClient::Request request;
	request.url = url;
	if (http.Send(request) != ResultStatus::ok) {
		return false;
	}

	BodyText body;
	bool read = ReadBodyText(http, body);
	std::string_view received(body.bytes.data(), std::min(body.length, body.bytes.size()));
	bool same = read && http.GetStatusCode() == expectedStatus && body.length == expectedBody.size() && received == expectedBody;
	if (same) {
		client.exchanges = client.exchanges + 1U;
	}

	return same;
}


void RunHttpClient(void* argument) {
	HttpClientArgument* client = static_cast<HttpClientArgument*>(argument);
	Memory::Heap<> heap(client->heapBytes.data(), client->heapBytes.size());
	Memory::AllocatorOf<Memory::Heap<>> memory(heap);
	HttpClient http(*client->port, memory);

	bool ok = Exchange(http, "http://192.168.1.10:7000/hello", 200U, "hello", *client);
	ok = ok && Exchange(http, "http://192.168.1.10:7000/hello", 200U, "hello", *client);
	ok = ok && Exchange(http, "http://192.168.1.10:7000/chunked", 200U, "hello world", *client);
	client->matched = ok;
	static_cast<void>(client->port->Close());
}


void PrintStackUse(const struct k_thread* thread, [[maybe_unused]] void* userData) {
	struct k_thread* handle = const_cast<struct k_thread*>(thread);
	const char* name = k_thread_name_get(handle);
	size_t unused = 0U;
	if (k_thread_stack_space_get(handle, &unused) != 0) {
		return;
	}

	size_t size = handle->stack_info.size;
	printk("stack %s: %u bytes, used %u, unused %u\n", name != nullptr ? name : "(unnamed)", static_cast<unsigned int>(size),
		static_cast<unsigned int>(size - unused), static_cast<unsigned int>(unused));
}


}


// The pairs of the tests, and the objects that the tests use with them. Each test has a pair of its own.
Pair<> pairStartTwice(true, true);
Pair<> pairStart(true, true);
Pair<> pairEcho(true, true);
Pair<> pairLanes(true, true);
Pair<> pairEvent(true, true);
Pair<> pairTimeouts(true, true);
Pair<2U> pairBits(true, true);
Pair<> pairRetransmit(true, true);
Pair<> pairLost(true, true);
Pair<> pairPolled(false, true);
Pair<> pairWork(true, true);
Pair<> pairActivity(true, true);
Pair<> pairIdle(true, true);
Pair<> pairHttp(true, true);
Pair<> pairFlood(true, true);
Pair<> pairTight(true, true);

std::optional<ClientPort> echoClient;
std::optional<ClientPort> retransmitClient;
std::optional<ClientPort> activityClient;
std::optional<ClientPort> idleClient;
std::optional<ClientPort> polledClient;
std::array<std::optional<ClientPort>, 4> lanePorts;
std::array<std::optional<PortOf<2U>>, 4> narrowPorts;
std::array<std::optional<ClientPort>, 2> readerPorts;
std::array<std::optional<ClientPort>, httpClientCount> httpPorts;
std::array<SocketAdapter*, 4> narrowServerSides{};
std::array<SocketAdapter*, 2> readerServerSides{};

EchoArgument echoArgument;
LaneArgument laneArguments[4];
ListenerArgument listenerArgument;
ReaderArgument readerArguments[4];
HttpServerType httpServer(pairHttp.listener);
HttpServerLoop httpLoop;
HttpClientArgument httpClients[httpClientCount];


// The suite's setup, run once before the first test. A VHAL application calls System::Init from Bsp::Init, and the stacks need the same start.
void* SuiteSetup() {
	System::Init();
	return nullptr;
}


ZTEST_SUITE(vhal_net, nullptr, SuiteSetup, nullptr, nullptr, nullptr);


// The simulated time model: a sleep moves the time on exactly and costs the host little, and a thread that computes holds the time still.
ZTEST(vhal_net, test_simulated_time_model) {
	std::chrono::steady_clock::time_point hostStart = std::chrono::steady_clock::now();
	int64 simStart = NowMs();
	k_msleep(1000);
	int64 simulatedMs = NowMs() - simStart;
	int64 hostMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - hostStart).count();
	printk("time model: a sleep of 1000 ms took %lld ms simulated and %lld ms host\n", simulatedMs, hostMs);
	zassert_equal(static_cast<int>(simulatedMs), 1001, "a sleep of 1000 ms lasted %d ms of simulated time", static_cast<int>(simulatedMs));
	zassert_true(hostMs < 500, "a sleep of 1000 ms waited %lld ms of host time", hostMs);

	StartJob(ComputeForHostTime, &computeArgument);
	hostStart = std::chrono::steady_clock::now();
	simStart = NowMs();
	k_msleep(10);
	simulatedMs = NowMs() - simStart;
	hostMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - hostStart).count();
	printk("time model: a sleep of 10 ms beside a computing job took %lld ms simulated and %lld ms host\n", simulatedMs, hostMs);
	zassert_equal(static_cast<int>(simulatedMs), 11, "a sleep of 10 ms beside a computing job lasted %d ms of simulated time", static_cast<int>(simulatedMs));
	zassert_true(WaitForJobs(1U, 5000U), "the computing job did not end");
}


ZTEST(vhal_net, test_runner_start_rejects_zero_poll_interval) {
	RtosRunnerSettings zeroPoll;
	zeroPoll.pollIntervalMs = 0U;
	ExpectStatus(pairStart.serverRunner.Start(zeroPoll), ResultStatus::invalidParameter, "a zero poll interval");

	RtosRunnerSettings zeroSleep;
	zeroSleep.maximumSleepMs = 0U;
	ExpectStatus(pairStart.serverRunner.Start(zeroSleep), ResultStatus::invalidParameter, "a zero maximum sleep");

	pairStart.Start(RtosRunnerSettings());
}


ZTEST(vhal_net, test_runner_start_refuses_second_start) {
	pairStartTwice.Start(RtosRunnerSettings());
	ExpectStatus(pairStartTwice.serverRunner.Start(), ResultStatus::busy, "a second start of the server runner");
	ExpectStatus(pairStartTwice.clientRunner.Start(), ResultStatus::busy, "a second start of the client runner");
}


ZTEST(vhal_net, test_echo_round_trip_two_runners) {
	pairEcho.Start(RtosRunnerSettings());
	pairEcho.Listen();
	echoClient.emplace(pairEcho.clientRunner);
	OpenClientPort(*echoClient, ioTimeoutMs);
	SocketAdapter* serverSide = AcceptOne(pairEcho.listener);

	echoArgument.connection = serverSide;
	echoArgument.bytes = 64U;
	echoArgument.failed = false;
	StartJob(EchoBytes, &echoArgument);

	for (std::size_t index = 0U; index < 64U; index++) {
		uint8 sent = PatternByte(7U, index);
		uint8 received = 0U;
		ExpectStatus(echoClient->WriteByteArray(&sent, 1U), ResultStatus::ok, "the write");
		Result<uint32> got = echoClient->ReadByteArray(&received, 1U);
		zassert_true(got.IsOk() && got.Value() == 1U, "the echo of byte %u is missing", static_cast<unsigned int>(index));
		zassert_equal(static_cast<int>(received), static_cast<int>(sent), "byte %u came back changed", static_cast<unsigned int>(index));
	}

	zassert_true(WaitForJobs(1U, 5000U), "the echo thread did not end");
	zassert_false(echoArgument.failed, "the echo thread failed");
}


ZTEST(vhal_net, test_four_sockets_in_four_threads) {
	pairLanes.Start(RtosRunnerSettings());
	pairLanes.Listen();

	listenerArgument.listener = &pairLanes.listener;
	listenerArgument.lanes = 4U;
	listenerArgument.failed = false;
	StartJob(RunEchoListener, &listenerArgument);

	for (std::size_t index = 0U; index < 4U; index++) {
		lanePorts[index].emplace(pairLanes.clientRunner);
		PrepareClientPort(*lanePorts[index], ioTimeoutMs);
		laneArguments[index].port = &*lanePorts[index];
		laneArguments[index].index = index;
		laneArguments[index].matched = false;
		StartJob(RunLane, &laneArguments[index]);
	}

	zassert_true(WaitForJobs(5U, 20000U), "a thread of the four lanes did not end");
	zassert_false(listenerArgument.failed, "the listener failed");
	for (std::size_t index = 0U; index < 4U; index++) {
		zassert_true(laneArguments[index].matched, "lane %u did not come back whole", static_cast<unsigned int>(index));
	}
}


// A reader waits for a byte, and the byte comes from the other end after a sleep of 50 ms. The wait must end at the event, not at its time-out
// of 2000 ms: the wake is at the same simulated millisecond as the write.
ZTEST(vhal_net, test_wait_ends_by_event_not_timeout) {
	pairEvent.Start(RtosRunnerSettings());
	pairEvent.Listen();
	readerPorts[0].emplace(pairEvent.clientRunner);
	OpenClientPort(*readerPorts[0], ioTimeoutMs);
	SocketAdapter* serverSide = AcceptOne(pairEvent.listener);

	ResetReader(readerArguments[0], &*readerPorts[0], 1U);
	StartJob(ReadRounds, &readerArguments[0]);

	k_msleep(50);
	uint8 byte = 0U;
	int64 eventMs = NowMs();
	ExpectStatus(serverSide->WriteByteArray(&byte, 1U), ResultStatus::ok, "the write");
	zassert_true(WaitForJobs(1U, 5000U), "the reader did not end");
	zassert_false(readerArguments[0].failed, "the reader failed");

	int64 latency = readerArguments[0].wokeMs[0] - eventMs;
	printk("event to wake: %lld ms simulated\n", latency);
	zassert_equal(static_cast<int>(latency), 0, "the wait ended %d ms after its event", static_cast<int>(latency));
}


// A zero time-out asks once and does not wait. A time-out of 1 ms ends at 3 ms. A time-out of 200 ms ends after 200 ms, and no later than 202 ms: the
// runner's passes signal the waiter during the wait, so its last wait is cut to what is left.
ZTEST(vhal_net, test_wait_timeouts_zero_one_two_hundred) {
	pairTimeouts.Start(RtosRunnerSettings());

	uint32 asked = 0U;
	int64 start = NowMs();
	bool zero = pairTimeouts.clientRunner.Wait(0U, [&asked](ClientStack& stack) -> bool {
		static_cast<void>(stack);
		asked = asked + 1U;
		return false;
	});
	int64 zeroMs = NowMs() - start;
	zassert_false(zero, "a zero time-out found the condition true");
	zassert_equal(static_cast<int>(asked), 1, "a zero time-out asked %u times", static_cast<unsigned int>(asked));
	zassert_equal(static_cast<int>(zeroMs), 0, "a zero time-out lasted %d ms", static_cast<int>(zeroMs));

	start = NowMs();
	bool one = pairTimeouts.clientRunner.Wait(1U, [](ClientStack& stack) -> bool {
		static_cast<void>(stack);
		return false;
	});
	int64 oneMs = NowMs() - start;
	zassert_false(one, "a 1 ms time-out found the condition true");
	zassert_equal(static_cast<int>(oneMs), 3, "a 1 ms time-out lasted %d ms", static_cast<int>(oneMs));

	start = NowMs();
	bool two = pairTimeouts.clientRunner.Wait(200U, [](ClientStack& stack) -> bool {
		static_cast<void>(stack);
		return false;
	});
	int64 twoMs = NowMs() - start;
	zassert_false(two, "a 200 ms time-out found the condition true");
	printk("time-out of 200 ms: %lld ms simulated\n", twoMs);
	zassert_true(twoMs >= 200 && twoMs <= 202, "a 200 ms time-out lasted %lld ms", twoMs);
}


// Four readers wait on a runner with two waiter bits. The two readers with no bit ask again every WaitRoundedUp(2 ms) = 3 ms, so each wake is
// at most 3 ms after its event, and none ends by its time-out.
ZTEST(vhal_net, test_more_waiters_than_bits) {
	pairBits.Start(RtosRunnerSettings());
	pairBits.Listen();

	for (std::size_t index = 0U; index < 4U; index++) {
		narrowPorts[index].emplace(pairBits.clientRunner);
		OpenClientPort(*narrowPorts[index], ioTimeoutMs);
		narrowServerSides[index] = AcceptOne(pairBits.listener);
		ResetReader(readerArguments[index], &*narrowPorts[index], 1U);
		StartJob(ReadRounds, &readerArguments[index]);
	}

	k_msleep(100);
	int64 eventMs = NowMs();
	for (std::size_t index = 0U; index < 4U; index++) {
		uint8 byte = 0U;
		ExpectStatus(narrowServerSides[index]->WriteByteArray(&byte, 1U), ResultStatus::ok, "the write");
	}

	zassert_true(WaitForJobs(4U, 5000U), "a reader did not end");
	for (std::size_t index = 0U; index < 4U; index++) {
		int64 latency = readerArguments[index].wokeMs[0] - eventMs;
		printk("reader %u woke %lld ms after its event\n", static_cast<unsigned int>(index), latency);
		zassert_false(readerArguments[index].failed, "reader %u failed", static_cast<unsigned int>(index));
		zassert_true(latency >= 0 && latency <= 4, "reader %u woke %lld ms after its event", static_cast<unsigned int>(index), latency);
	}
}


// The first copy of a data frame is lost. The retransmission must leave at the stack's time-out, one second after the first copy, and not at
// the longest sleep of the runner, which is 3000 ms here: the call that sent the copy must have woken the thread at its deadline.
ZTEST(vhal_net, test_retransmission_wakes_runner_at_deadline) {
	RtosRunnerSettings settings;
	settings.maximumSleepMs = 3000U;
	pairRetransmit.Start(settings);
	pairRetransmit.Listen();
	retransmitClient.emplace(pairRetransmit.clientRunner);
	OpenClientPort(*retransmitClient, ioTimeoutMs);
	SocketAdapter* serverSide = AcceptOne(pairRetransmit.listener);
	k_msleep(100);

	std::size_t before = pairRetransmit.clientLink.SentCount();
	pairRetransmit.clientLink.DropNextSent(1U);
	uint8 byte = 0x5AU;
	ExpectStatus(retransmitClient->WriteByteArray(&byte, 1U), ResultStatus::ok, "the write");

	uint8 received = 0U;
	Result<uint32> got = serverSide->ReadByteArray(&received, 1U);
	zassert_true(got.IsOk() && got.Value() == 1U && received == byte, "the retransmitted byte did not arrive");

	int64 firstMs = pairRetransmit.clientLink.SentAtMs(before);
	int64 secondMs = pairRetransmit.clientLink.SentAtMs(before + 1U);
	std::size_t copies = pairRetransmit.clientLink.SentCount() - before;
	printk("retransmission: first copy at %lld ms, second at %lld ms, %u frames\n", firstMs, secondMs, static_cast<unsigned int>(copies));
	zassert_equal(static_cast<int>(copies), 2, "the client sent %u frames for one byte", static_cast<unsigned int>(copies));
	zassert_equal(static_cast<int>(secondMs - firstMs), 1002, "the retransmission left %lld ms after the first copy", secondMs - firstMs);
}


// 300 rounds of two waiters on one runner. The server writes one byte to each connection in the same millisecond, so both events come together.
// A lost wake-up would end a read at its time-out of 2000 ms, and the round would not finish in time.
ZTEST(vhal_net, test_lost_wakeup_two_waiters_300_rounds) {
	pairLost.Start(RtosRunnerSettings());
	pairLost.Listen();
	for (std::size_t index = 0U; index < 2U; index++) {
		readerPorts[index].emplace(pairLost.clientRunner);
		OpenClientPort(*readerPorts[index], ioTimeoutMs);
		readerServerSides[index] = AcceptOne(pairLost.listener);
		ResetReader(readerArguments[index], &*readerPorts[index], maximumRounds);
		readerArguments[index].reportRounds = true;
		StartJob(ReadRounds, &readerArguments[index]);
	}

	int64 worstMs = 0;
	for (std::size_t round = 0U; round < maximumRounds; round++) {
		uint8 byte = static_cast<uint8>(round);
		int64 eventMs = NowMs();
		for (std::size_t index = 0U; index < 2U; index++) {
			ExpectStatus(readerServerSides[index]->WriteByteArray(&byte, 1U), ResultStatus::ok, "the write");
		}

		for (std::size_t index = 0U; index < 2U; index++) {
			zassert_true(k_sem_take(&readerRound, K_MSEC(ioTimeoutMs)) == 0, "round %u did not end in time", static_cast<unsigned int>(round));
		}

		for (std::size_t index = 0U; index < 2U; index++) {
			int64 latency = readerArguments[index].wokeMs[round] - eventMs;
			if (latency > worstMs) {
				worstMs = latency;
			}
		}
	}

	printk("lost wake-up: %u rounds, worst wake %lld ms after its event\n", static_cast<unsigned int>(maximumRounds), worstMs);
	zassert_true(WaitForJobs(2U, ioTimeoutMs), "a reader did not end after its last round");
	zassert_false(readerArguments[0].failed || readerArguments[1].failed, "a reader failed");
	zassert_equal(static_cast<int>(worstMs), 0, "a wake came %lld ms after its event", worstMs);
}


// A link without a service handler: the server runner polls it. Over 1000 ms of idle time the runner makes one pass per poll; the poll of 2 ms
// sleeps WaitRoundedUp(2 ms) = 3 ms. A frame from the client still arrives, within one poll.
ZTEST(vhal_net, test_link_without_service_polled_each_interval) {
	pairPolled.serverRunner.SetWork(Callback::Function<void()>(&CountPolledPass));
	pairPolled.Start(RtosRunnerSettings());
	pairPolled.Listen();
	polledClient.emplace(pairPolled.clientRunner);
	OpenClientPort(*polledClient, ioTimeoutMs);
	SocketAdapter* serverSide = AcceptOne(pairPolled.listener);

	k_msleep(100);
	uint32 before = polledPasses;
	k_msleep(1000);
	uint32 passes = polledPasses - before;
	printk("polled link: %u passes in 1000 ms\n", static_cast<unsigned int>(passes));
	zassert_equal(static_cast<int>(passes), 250, "the polled server made %u passes in 1000 ms", static_cast<unsigned int>(passes));

	uint8 byte = 0x33U;
	int64 writtenMs = NowMs();
	ExpectStatus(polledClient->WriteByteArray(&byte, 1U), ResultStatus::ok, "the write");
	uint8 received = 0U;
	Result<uint32> got = serverSide->ReadByteArray(&received, 1U);
	int64 arrivedMs = NowMs();
	zassert_true(got.IsOk() && got.Value() == 1U && received == byte, "the byte did not arrive");
	printk("polled link: the byte arrived %lld ms after the write\n", arrivedMs - writtenMs);
	zassert_true(arrivedMs - writtenMs <= 3, "the byte arrived %lld ms after the write", arrivedMs - writtenMs);
}


// The work function runs in each pass of the runner: an idle runner with maximumSleepMs of 100 makes one pass per WaitRoundedUp(100) = 101 ms.
ZTEST(vhal_net, test_work_function_runs_each_pass) {
	pairWork.clientRunner.SetWork(Callback::Function<void()>(&CountWorkPass));
	pairWork.Start(RtosRunnerSettings());

	k_msleep(100);
	uint32 before = workPasses;
	k_msleep(1000);
	uint32 passes = workPasses - before;
	printk("work function: %u passes in 1000 ms\n", static_cast<unsigned int>(passes));
	zassert_equal(static_cast<int>(passes), 10, "the work function ran %u times in 1000 ms", static_cast<unsigned int>(passes));
}


// WaitForActivity returns at once when the count moved between two calls. The write happens between the two calls, and the second call does
// not miss it: the change is seen in the same simulated millisecond.
ZTEST(vhal_net, test_wait_for_activity_sees_activity_between_calls) {
	pairActivity.Start(RtosRunnerSettings());
	pairActivity.Listen();
	activityClient.emplace(pairActivity.clientRunner);
	OpenClientPort(*activityClient, ioTimeoutMs);
	SocketAdapter* serverSide = AcceptOne(pairActivity.listener);

	uint32 seen = pairActivity.serverRunner.WaitForActivity(0U, 0U);

	uint8 byte = 42U;
	ExpectStatus(activityClient->WriteByteArray(&byte, 1U), ResultStatus::ok, "the write");

	int64 start = NowMs();
	uint32 changed = pairActivity.serverRunner.WaitForActivity(seen, 1000U);
	int64 waitedMs = NowMs() - start;
	zassert_true(changed != seen, "the activity count did not change");
	zassert_equal(static_cast<int>(waitedMs), 0, "WaitForActivity waited %d ms for a change it had", static_cast<int>(waitedMs));

	uint8 received = 0U;
	Result<uint32> read = serverSide->ReadByteArray(&received, 1U);
	zassert_true(read.IsOk() && read.Value() == 1U && received == byte, "the byte did not arrive");

	start = NowMs();
	uint32 again = pairActivity.serverRunner.WaitForActivity(seen, 1000U);
	zassert_equal(static_cast<int>(again), static_cast<int>(changed), "the count changed again");
	zassert_equal(static_cast<int>(NowMs() - start), 0, "the second call waited");
}


// An idle connection with a runner whose maximumSleepMs is 1000: the runner makes one pass per WaitRoundedUp(1000) = 1001 ms, and nothing
// sends it more work.
ZTEST(vhal_net, test_idle_runner_passes_bounded) {
	pairIdle.clientRunner.SetWork(Callback::Function<void()>(&CountIdlePass));
	RtosRunnerSettings settings;
	settings.maximumSleepMs = 1000U;
	pairIdle.Start(settings);
	pairIdle.Listen();
	idleClient.emplace(pairIdle.clientRunner);
	OpenClientPort(*idleClient, ioTimeoutMs);
	static_cast<void>(AcceptOne(pairIdle.listener));

	k_msleep(300);
	uint32 before = idlePasses;
	k_msleep(2000);
	uint32 passes = idlePasses - before;
	printk("idle runner: %u passes in 2000 ms\n", static_cast<unsigned int>(passes));
	zassert_equal(static_cast<int>(passes), 2, "the idle runner made %u passes in 2000 ms", static_cast<unsigned int>(passes));
}


// The service handler of a link called from a timer expiry. The server runner sleeps for 1000 ms. A frame waits on its link, and the expiry
// at 40 ms only calls the handler: the runner answers the frame at that millisecond, and the expiry runs in interrupt context.
ZTEST(vhal_net, test_service_handler_from_timer_expiry) {
	RtosRunnerSettings settings;
	settings.maximumSleepMs = 1000U;
	pairKick.Start(settings);

	k_msleep(100);
	std::size_t before = pairKick.serverLink.SentCount();
	int64 queuedMs = NowMs();
	ExpectStatus(pairKick.serverLink.Enqueue(std::span<const uint8>(arpRequest.data(), arpRequest.size())), ResultStatus::ok, "the queue");
	kickRaised = false;
	k_timer_start(&kickTimer, K_MSEC(40), K_NO_WAIT);

	k_msleep(100);
	zassert_true(kickRaised, "the expiry did not run");
	zassert_true(kickInterrupt, "the expiry did not run in interrupt context");
	zassert_equal(static_cast<int>(kickMs - queuedMs), 41, "the expiry ran %lld ms after the frame was queued", kickMs - queuedMs);
	zassert_equal(static_cast<int>(pairKick.serverLink.SentCount() - before), 1, "the server did not answer the frame once");
	zassert_equal(static_cast<int>(pairKick.serverLink.SentAtMs(before) - kickMs), 0, "the answer left at another time than the expiry");
}


// HttpServer in one thread, on the listener of the server stack, with the loop of the runner's thread. Three HttpClients run in threads of their
// own, each over its own connection, and each makes two requests of /hello and one of /chunked. Every body is read whole and compared.
ZTEST(vhal_net, test_http_server_three_clients) {
	pairHttp.Start(RtosRunnerSettings());
	pairHttp.Listen();

	httpLoop.server = &httpServer;
	httpLoop.runner = &pairHttp.serverRunner;
	StartJob(RunHttpServer, &httpLoop);

	for (std::size_t index = 0U; index < httpClientCount; index++) {
		httpPorts[index].emplace(pairHttp.clientRunner);
		PrepareClientPort(*httpPorts[index], 5000U);
		httpClients[index].port = &*httpPorts[index];
		httpClients[index].exchanges = 0U;
		httpClients[index].matched = false;
		StartJob(RunHttpClient, &httpClients[index]);
	}

	zassert_true(WaitForJobs(httpClientCount, 20000U), "an HTTP client did not end");
	for (std::size_t index = 0U; index < httpClientCount; index++) {
		zassert_true(httpClients[index].matched, "HTTP client %u had a body or a status that is not the route's", static_cast<unsigned int>(index));
		zassert_equal(static_cast<int>(httpClients[index].exchanges), 3, "HTTP client %u made %u exchanges", static_cast<unsigned int>(index),
			static_cast<unsigned int>(httpClients[index].exchanges));
	}
}


std::optional<ClientPort> floodClient;
std::optional<ClientPort> tightClient;
DrainArgument drainArgument;
CallerArgument callerArgument;


// A caller of a lower priority than the runner's thread gets the lock while a flood keeps the thread busy. The flood is 4000 bytes, one write
// for each byte; the caller calls the runner 50 times during it. Both must end, and the stream must come through whole.
ZTEST(vhal_net, test_low_priority_caller_gets_lock_during_flood) {
	pairFlood.Start(RtosRunnerSettings());
	pairFlood.Listen();
	floodClient.emplace(pairFlood.clientRunner);
	OpenClientPort(*floodClient, ioTimeoutMs);
	SocketAdapter* serverSide = AcceptOne(pairFlood.listener);

	drainArgument.connection = serverSide;
	drainArgument.bytes = 4000U;
	drainArgument.received = 0U;
	drainArgument.failed = false;
	StartJob(DrainBytes, &drainArgument);

	callerArgument.runner = &pairFlood.serverRunner;
	callerArgument.calls = 50U;
	callerArgument.completed = 0U;
	StartJob(CallInLoop, &callerArgument, OS::ThreadPriority::low);

	for (std::size_t index = 0U; index < 4000U; index++) {
		uint8 byte = PatternByte(0U, index);
		ExpectStatus(floodClient->WriteByteArray(&byte, 1U), ResultStatus::ok, "the write of the flood");
	}

	zassert_true(WaitForJobs(2U, 20000U), "the flood or the low-priority caller did not end");
	zassert_false(drainArgument.failed, "the stream came through changed or ended");
	zassert_equal(static_cast<int>(drainArgument.received), 4000, "the sink received %u bytes", static_cast<unsigned int>(drainArgument.received));
	zassert_equal(static_cast<int>(callerArgument.completed), 50, "the low-priority caller completed %u of 50 calls",
		static_cast<unsigned int>(callerArgument.completed));
}


// A caller in a tight loop, which calls the runner 2000 times in zero simulated time, does not keep the runner's thread from its passes: an echo
// of 64 bytes over the same runner still comes back whole, and the loop still ends.
ZTEST(vhal_net, test_tight_loop_caller_keeps_passes) {
	pairTight.Start(RtosRunnerSettings());
	pairTight.Listen();
	tightClient.emplace(pairTight.clientRunner);
	OpenClientPort(*tightClient, ioTimeoutMs);
	SocketAdapter* serverSide = AcceptOne(pairTight.listener);

	echoArgument.connection = serverSide;
	echoArgument.bytes = 64U;
	echoArgument.failed = false;
	StartJob(EchoBytes, &echoArgument);

	callerArgument.runner = &pairTight.serverRunner;
	callerArgument.calls = 2000U;
	callerArgument.completed = 0U;
	StartJob(CallInLoop, &callerArgument);

	for (std::size_t index = 0U; index < 64U; index++) {
		uint8 sent = PatternByte(3U, index);
		uint8 received = 0U;
		ExpectStatus(tightClient->WriteByteArray(&sent, 1U), ResultStatus::ok, "the write");
		Result<uint32> got = tightClient->ReadByteArray(&received, 1U);
		zassert_true(got.IsOk() && got.Value() == 1U, "the echo of byte %u is missing", static_cast<unsigned int>(index));
		zassert_equal(static_cast<int>(received), static_cast<int>(sent), "byte %u came back changed", static_cast<unsigned int>(index));
	}

	zassert_true(WaitForJobs(2U, 5000U), "the echo or the tight loop did not end");
	zassert_false(echoArgument.failed, "the echo failed");
	zassert_equal(static_cast<int>(callerArgument.completed), 2000, "the tight loop completed %u of 2000 calls",
		static_cast<unsigned int>(callerArgument.completed));
}


// The stack figures of each thread, from the kernel, after all the tests above. They are printed, and they are not a measure of the stack's use:
// the POSIX arch of native_sim runs each Zephyr thread on a host pthread (arch/posix/core/thread.c:59-72), so the figures show the host's
// stack, not the one the code of the runner uses. The depth is measured on a target instead.
ZTEST(vhal_net, test_stack_use_of_threads) {
	k_thread_foreach(PrintStackUse, nullptr);
}


