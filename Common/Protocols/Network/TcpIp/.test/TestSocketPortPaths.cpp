#include "RtosRunnerSupport.h"
#include <Adapter/DatagramAdapter.h>
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Protocols/Network/Http/HttpServer.h>
#include <Protocols/Network/TcpIp/DatagramPort.h>
#include <Protocols/Network/TcpIp/DnsClient.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/RtosRunner.h>
#include <Protocols/Network/TcpIp/SocketListenerPort.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>


// The paths of the threaded ports that the other threaded tests do not take: an Open that ends by a refusal, by no route, by a neighbour that never
// answers its ARP request, or by a Close from another thread while it waits to connect; two threads of one DatagramPort, with a Close from a third;
// three threads that share one DnsClient, one of them with a short deadline; a busy resolver that is not asked in a spin; a resolution that a time-out
// of another port does not cancel; HttpServer in a thread with its idle and request time-outs, a deferred answer given by another thread, its wait
// limit, and a client that leaves during the wait; and a listener whose pooled connection is closed by the peer until its owner closes it in another
// thread. Every check compares a value with what the page promises. Time-outs are checked against their limit with a pause of 100 ms or more, and
// the other waits are open-ended.
using namespace std::chrono_literals;
using namespace RunnerTest;


namespace {


inline constexpr uint16 refusedPort = 7001U;
inline constexpr uint16 pathListenPort = 7100U;
inline constexpr uint32 longConnectMs = 10000U;
inline constexpr uint32 ioLimitMs = 10000U;
inline constexpr uint16 nameServerPort = 53U;
inline constexpr uint32 resolveRounds = 100U;
inline constexpr std::size_t maximumResponseBytes = 1024U;
inline constexpr uint32 callLimit = 1000U;


// The stacks of these tests have TCP, UDP, listeners and the ARP table. Both ends of the wire are built alike.
inline constexpr auto BuildPathStack() {
	return TcpIp::InterfaceBuilder().Clock<&SteadyNowMs>().Random<&ThreadSafeRandom>().Tcp(4U).TcpListeners(2U).Udp(4U).ArpPending(2U);
}


using PathStack = TcpIp::Interface<&BuildPathStack>;
using PathRunner = RtosRunner<PathStack, 512U>;
using PathPort = SocketPort<PathRunner>;
using PathListener = SocketListenerPort<PathRunner, 1U>;
using NameResolver = TcpIp::DnsClient<PathStack>;
using NamePort = SocketPort<PathRunner, NameResolver>;


// The resolver of a port, which counts the starts it is asked for, and can refuse them as a full ARP table does. The port uses it through the
// duck type that DnsClient has: Start, Poll, GetState, GetResult and Cancel.
template <typename InnerType>
class CountingResolver {
public:
	std::atomic<uint32> starts{ 0U };
	std::atomic<bool> refuse{ false };


	explicit CountingResolver(InnerType& given) : inner(given) {
	}


	ResultStatus Start(std::string_view host) {
		starts.fetch_add(1U);
		if (refuse.load()) {
			return ResultStatus::busy;
		}

		return inner.Start(host);
	}


	void Poll() {
		inner.Poll();
	}


	TcpIp::DnsState GetState() const {
		return inner.GetState();
	}


	Result<Ipv4Address> GetResult() const {
		return inner.GetResult();
	}


	void Cancel() {
		inner.Cancel();
	}


private:
	InnerType& inner;
};


using CountingPort = SocketPort<PathRunner, CountingResolver<NameResolver>>;


// Two stacks on one wire, the server at 192.168.1.10 and the client at 192.168.1.1, each with a runner and its thread.
class PathPair {
public:
	ThreadedLink serverLink;
	ThreadedLink clientLink;
	PathStack server;
	PathStack client;
	PathRunner serverRunner;
	PathRunner clientRunner;


	explicit PathPair(const RtosRunnerSettings& settings = {}) :
		serverLink(macServer, true),
		clientLink(macClient, true),
		server(serverLink),
		client(clientLink),
		serverRunner(server),
		clientRunner(client) {
		ThreadedLink::Connect(serverLink, clientLink);
		VHAL_CHECK_EQ(server.SetAddress(addressServer, netmask24, noAddress), ResultStatus::ok);
		VHAL_CHECK_EQ(client.SetAddress(addressClient, netmask24, noAddress), ResultStatus::ok);
		VHAL_CHECK_EQ(serverRunner.Start(settings), ResultStatus::ok);
		VHAL_CHECK_EQ(clientRunner.Start(settings), ResultStatus::ok);
	}


	PathPair(const PathPair&) = delete;
	PathPair& operator=(const PathPair&) = delete;
};


// A client port with the connect timeout and the I/O limit given. The port is never destroyed while a thread uses it.
PathPort *MakePathPort(PathRunner& runner, uint32 connectTimeoutMs, uint32 ioTimeoutMs) {
	PathPort *port = new PathPort(runner);
	SocketAdapter::Parameters parameters;
	parameters.connectTimeoutMs = connectTimeoutMs;
	VHAL_CHECK_EQ(port->SetParameters(parameters), ResultStatus::ok);
	port->SetIoTimeout(ioTimeoutMs);
	return port;
}


int64 ElapsedMs(int64 startUs) {
	return (MicrosecondsNow() - startUs) / 1000;
}


// Reads until the peer's end of the stream, or until a read fails, and keeps at most maximumResponseBytes. The status of the last read is returned.
ResultStatus ReadUntilClosed(SocketAdapter& port, std::string& text) {
	std::array<uint8, 128U> piece{};
	for (;;) {
		Result<uint32> received = port.ReadByteArray(piece.data(), static_cast<uint32>(piece.size()));
		if (received.IsErr()) {
			return received.Error();
		}

		if (text.size() < maximumResponseBytes) {
			text.append(reinterpret_cast<const char *>(piece.data()), received.Value());
		}
	}
}


ResultStatus WriteText(SocketAdapter& port, std::string_view text) {
	return port.WriteByteArray(reinterpret_cast<const uint8 *>(text.data()), static_cast<uint32>(text.size()));
}


// A DNS answer with one A record for a query of alpha or beta: 10.1.1.1 or 10.1.1.2. Any other name gets 10.1.1.9. The query is copied in the
// answer, so the id and the question are the query's own.
std::size_t BuildAnswer(std::span<const uint8> query, std::array<uint8, 512U>& answer) {
	constexpr std::size_t headerBytes = 12U;
	if (query.size() < headerBytes + 5U) {
		return 0U;
	}

	uint8 firstLetter = query[headerBytes + 1U];
	std::size_t position = headerBytes;
	while (position < query.size() && query[position] != 0U) {
		position = position + query[position] + 1U;
	}

	position = position + 1U;
	std::size_t questionEnd = position + 4U;
	if (questionEnd > query.size() || questionEnd + 16U > answer.size()) {
		return 0U;
	}

	answer[0] = query[0];
	answer[1] = query[1];
	answer[2] = 0x81U;
	answer[3] = 0x80U;
	answer[4] = 0x00U;
	answer[5] = 0x01U;
	answer[6] = 0x00U;
	answer[7] = 0x01U;
	answer[8] = 0x00U;
	answer[9] = 0x00U;
	answer[10] = 0x00U;
	answer[11] = 0x00U;
	std::copy(query.begin() + headerBytes, query.begin() + static_cast<std::ptrdiff_t>(questionEnd), answer.begin() + headerBytes);

	std::size_t at = questionEnd;
	answer[at] = 0xC0U;
	answer[at + 1U] = 0x0CU;
	answer[at + 2U] = 0x00U;
	answer[at + 3U] = 0x01U;
	answer[at + 4U] = 0x00U;
	answer[at + 5U] = 0x01U;
	answer[at + 6U] = 0x00U;
	answer[at + 7U] = 0x00U;
	answer[at + 8U] = 0x00U;
	answer[at + 9U] = 0x3CU;
	answer[at + 10U] = 0x00U;
	answer[at + 11U] = 0x04U;
	answer[at + 12U] = 10U;
	answer[at + 13U] = 1U;
	answer[at + 14U] = 1U;
	answer[at + 15U] = firstLetter == 'a' ? 1U : (firstLetter == 'b' ? 2U : 9U);
	return at + 16U;
}


// The name server on the server stack, on UDP port 53. It answers while serving is set, and drops the queries while it is not.
struct NameServer {
	PathRunner *runner = nullptr;
	TcpIp::UdpSocket socket{};
	std::atomic<bool> serving{ true };
};


void RunNameServer(NameServer *server) {
	std::array<uint8, 512U> query{};
	std::array<uint8, 512U> answer{};
	for (;;) {
		Result<TcpIp::UdpDatagram> received = server->runner->Call([server, &query](PathStack& stack) -> Result<TcpIp::UdpDatagram> {
			return stack.ReceiveFrom(server->socket, std::span<uint8>(query));
		});
		if (received.IsErr()) {
			std::this_thread::sleep_for(1ms);
			continue;
		}

		if (!server->serving.load()) {
			continue;
		}

		std::size_t length = BuildAnswer(std::span<const uint8>(query.data(), received.Value().size), answer);
		if (length > 0U) {
			Endpoint from = received.Value().from;
			static_cast<void>(server->runner->Call([server, &from, &answer, length](PathStack& stack) -> ResultStatus {
				return stack.SendTo(server->socket, from, std::span<const uint8>(answer.data(), length));
			}));
		}
	}
}


// Starts a name server on the server stack, and gives the client's DNS client the server's address.
NameServer *StartNameServer(PathPair& pair) {
	NameServer *server = new NameServer();
	server->runner = &pair.serverRunner;
	Result<TcpIp::UdpSocket> opened = pair.serverRunner.Call([](PathStack& stack) -> Result<TcpIp::UdpSocket> {
		return stack.OpenUdp(nameServerPort, false);
	});
	VHAL_CHECK(opened.IsOk());
	server->socket = opened.Value();
	std::thread(RunNameServer, server).detach();
	return server;
}


// One thread's resolutions: rounds of one name through its port, each answer compared with the one the name server gives. A port with a short
// deadline may time out, and then it is counted as timed out, not as wrong.
struct ResolveRun {
	NamePort *port = nullptr;
	const char *name = nullptr;
	Ipv4Address expected{};
	bool mayTimeOut = false;
	std::atomic<uint32> completed{ 0U };
	std::atomic<uint32> wrong{ 0U };
	std::atomic<uint32> timedOut{ 0U };
};


void RunResolves(ResolveRun *run) {
	for (uint32 round = 0U; round < resolveRounds; round++) {
		Result<Ipv4Address> answer = run->port->Resolve(run->name);
		if (answer.IsOk() && answer.Value() == run->expected) {
			run->completed++;
		} else if (answer.IsErr() && answer.Error() == ResultStatus::timeout && run->mayTimeOut) {
			run->timedOut++;
		} else {
			run->wrong++;
		}
	}
}


// Opens the connection to port of the server and returns the client port, which is still open.
PathPort *ConnectToServer(PathPair& pair, uint16 port, uint32 connectTimeoutMs) {
	PathPort *client = MakePathPort(pair.clientRunner, connectTimeoutMs, ioLimitMs);
	VHAL_CHECK_EQ(client->Open("192.168.1.10", port), ResultStatus::ok);
	return client;
}


// Accepts the connection that a client has opened to the listener. The accepted connection is returned, or nullptr when none came.
SocketAdapter *AcceptFrom(PathListener& listener) {
	Result<SocketAdapter *> accepted = listener.Accept();
	VHAL_CHECK(accepted.IsOk());
	return accepted.IsOk() ? accepted.Value() : nullptr;
}


// Refused: the connection to a port with no listener is ended by the peer's reset, which is noConnection, and frees the slot. The same port then
// opens the listener's port.
void OpenRefusedInThreadsFreesTheSlot() {
	PathPair& pair = *new PathPair();
	PathListener listener(pair.serverRunner);
	SocketListenerAdapter::Parameters parameters;
	parameters.port = servicePort;
	parameters.backlog = 2U;
	VHAL_CHECK_EQ(listener.SetParameters(parameters), ResultStatus::ok);

	PathPort *port = MakePathPort(pair.clientRunner, longConnectMs, ioLimitMs);
	int64 startUs = MicrosecondsNow();
	VHAL_CHECK_EQ(port->Open("192.168.1.10", refusedPort), ResultStatus::noConnection);
	VHAL_CHECK(ElapsedMs(startUs) < 5000);
	VHAL_CHECK(!port->IsOpen());

	VHAL_CHECK_EQ(port->Open("192.168.1.10", servicePort), ResultStatus::ok);
	VHAL_CHECK(AcceptFrom(listener) != nullptr);
	VHAL_CHECK_EQ(port->Close(), ResultStatus::ok);
}


// No route: a destination off the subnet with no gateway is refused at once, as noConnection, and nothing is left open.
void OpenWithoutRouteIsNoConnectionAtOnce() {
	PathPair& pair = *new PathPair();
	PathPort *port = MakePathPort(pair.clientRunner, longConnectMs, ioLimitMs);
	int64 startUs = MicrosecondsNow();
	VHAL_CHECK_EQ(port->Open("10.9.9.9", servicePort), ResultStatus::noConnection);
	VHAL_CHECK(ElapsedMs(startUs) < 1000);
	VHAL_CHECK(!port->IsOpen());
}


// A neighbour that never answers its ARP request: the SYN waits for the ARP reply, and the reply never comes. The Open ends at its connect timeout
// with timeout, and the slot is free, so the port opens the live server afterwards.
void SilentNeighbourTimesOutAndFreesTheSlot() {
	PathPair& pair = *new PathPair();
	PathListener listener(pair.serverRunner);
	SocketListenerAdapter::Parameters parameters;
	parameters.port = servicePort;
	parameters.backlog = 2U;
	VHAL_CHECK_EQ(listener.SetParameters(parameters), ResultStatus::ok);

	constexpr uint32 connectMs = 500U;
	PathPort *port = MakePathPort(pair.clientRunner, connectMs, ioLimitMs);
	int64 startUs = MicrosecondsNow();
	VHAL_CHECK_EQ(port->Open("192.168.1.77", servicePort), ResultStatus::timeout);
	int64 elapsedMs = ElapsedMs(startUs);
	VHAL_CHECK(elapsedMs >= 450);
	VHAL_CHECK(elapsedMs < connectMs + 1100);
	VHAL_CHECK(!port->IsOpen());

	VHAL_CHECK_EQ(port->Open("192.168.1.10", servicePort), ResultStatus::ok);
	VHAL_CHECK(AcceptFrom(listener) != nullptr);
	VHAL_CHECK_EQ(port->Close(), ResultStatus::ok);
}


// A Close from a second thread while the Open waits for the handshake to a silent neighbour: the Open ends at once with noConnection, not at its
// connect timeout of ten seconds, and the connection is gone.
void CloseDuringConnectEndsTheOpen() {
	PathPair& pair = *new PathPair();
	PathListener listener(pair.serverRunner);
	SocketListenerAdapter::Parameters parameters;
	parameters.port = servicePort;
	parameters.backlog = 2U;
	VHAL_CHECK_EQ(listener.SetParameters(parameters), ResultStatus::ok);

	PathPort *port = MakePathPort(pair.clientRunner, longConnectMs, ioLimitMs);
	ResultStatus outcome = ResultStatus::ok;
	int64 startUs = MicrosecondsNow();
	std::thread opener([port, &outcome]() {
		outcome = port->Open("192.168.1.77", servicePort);
	});

	int64 waitStartUs = MicrosecondsNow();
	while (!port->IsOpen() && ElapsedMs(waitStartUs) < 5000) {
		std::this_thread::sleep_for(1ms);
	}

	VHAL_CHECK(port->IsOpen());
	std::this_thread::sleep_for(100ms);
	VHAL_CHECK_EQ(port->Close(), ResultStatus::ok);
	opener.join();
	VHAL_CHECK_EQ(outcome, ResultStatus::noConnection);
	VHAL_CHECK(ElapsedMs(startUs) < 5000);
	VHAL_CHECK(!port->IsOpen());

	VHAL_CHECK_EQ(port->Open("192.168.1.10", servicePort), ResultStatus::ok);
	VHAL_CHECK(AcceptFrom(listener) != nullptr);
	VHAL_CHECK_EQ(port->Close(), ResultStatus::ok);
}


// Two threads of one DatagramPort: the sender sends, one at a time, and the receiver takes each echo. A third thread closes the port while the
// receiver waits: the receive ends with noConnection long before its ten-second time-out, and a send that follows gives noConnection too.
void DatagramSendAndReceiveEndByCloseFromAThirdThread() {
	constexpr uint8 datagrams = 8U;
	PathPair& pair = *new PathPair();
	DatagramPort<PathRunner> sender(pair.clientRunner);
	DatagramPort<PathRunner> echo(pair.serverRunner);
	DatagramAdapter::Parameters senderParameters;
	senderParameters.localPort = 9000U;
	DatagramAdapter::Parameters echoParameters;
	echoParameters.localPort = 9001U;
	VHAL_CHECK_EQ(sender.SetParameters(senderParameters), ResultStatus::ok);
	VHAL_CHECK_EQ(echo.SetParameters(echoParameters), ResultStatus::ok);
	sender.SetIoTimeout(10000U);
	echo.SetIoTimeout(10000U);

	std::atomic<uint32> echoed{ 0U };
	std::thread echoThread([&echo, &echoed]() {
		std::array<uint8, 16U> buffer{};
		for (;;) {
			Result<DatagramAdapter::Datagram> received = echo.ReceiveFrom(std::span<uint8>(buffer));
			if (received.IsErr()) {
				return;
			}

			static_cast<void>(echo.SendTo(received.Value().from, std::span<const uint8>(buffer.data(), received.Value().size)));
			echoed++;
		}
	});

	std::atomic<uint32> received{ 0U };
	std::atomic<uint32> mismatched{ 0U };
	std::atomic<int64> receiveEndedUs{ 0 };
	ResultStatus endOutcome = ResultStatus::ok;
	std::thread receiver([&sender, &received, &mismatched, &receiveEndedUs, &endOutcome]() {
		std::array<uint8, 16U> buffer{};
		for (uint8 index = 0U; index < datagrams; index++) {
			Result<DatagramAdapter::Datagram> got = sender.ReceiveFrom(std::span<uint8>(buffer));
			if (got.IsErr() || got.Value().size != 1U || buffer[0] != index) {
				mismatched++;
				return;
			}

			received++;
		}

		int64 startUs = MicrosecondsNow();
		Result<DatagramAdapter::Datagram> last = sender.ReceiveFrom(std::span<uint8>(buffer));
		endOutcome = last.IsErr() ? last.Error() : ResultStatus::ok;
		receiveEndedUs.store(MicrosecondsNow() - startUs);
	});

	uint8 sentAt = 0U;
	for (; sentAt < datagrams; sentAt++) {
		uint8 payload = sentAt;
		VHAL_CHECK_EQ(sender.SendTo(Endpoint{ Ipv4Address(192, 168, 1, 10), 9001U }, std::span<const uint8>(&payload, 1U)), ResultStatus::ok);
		int64 waitStartUs = MicrosecondsNow();
		while (received.load() <= sentAt && mismatched.load() == 0U && ElapsedMs(waitStartUs) < 10000) {
			std::this_thread::sleep_for(1ms);
		}
	}

	std::this_thread::sleep_for(100ms);
	VHAL_CHECK_EQ(sender.Close(), ResultStatus::ok);
	receiver.join();
	VHAL_CHECK_EQ(mismatched.load(), 0U);
	VHAL_CHECK_EQ(received.load(), static_cast<uint32>(datagrams));
	VHAL_CHECK_EQ(endOutcome, ResultStatus::noConnection);
	VHAL_CHECK(receiveEndedUs.load() < 5000000);

	uint8 late = 0U;
	VHAL_CHECK_EQ(sender.SendTo(Endpoint{ Ipv4Address(192, 168, 1, 10), 9001U }, std::span<const uint8>(&late, 1U)), ResultStatus::noConnection);
	VHAL_CHECK_EQ(echo.Close(), ResultStatus::ok);
	echoThread.join();
	VHAL_CHECK_EQ(echoed.load(), static_cast<uint32>(datagrams));
}


// Three threads, three ports on one DnsClient: two ports resolve their names a hundred times each, and the third, with a deadline of 2 ms, resolves
// the same two names alternately. The two must always get their own answers, and the third may time out, but never gets another name's answer.
void ThreePortsOnOneDnsClientGetTheirOwnAnswers() {
	PathPair& pair = *new PathPair();
	NameServer *server = StartNameServer(pair);
	NameResolver resolver(pair.client, ThreadSafeRandom);
	resolver.SetServers(addressServer, std::nullopt);

	SocketAdapter::Parameters longParameters;
	longParameters.connectTimeoutMs = 10000U;
	SocketAdapter::Parameters shortParameters;
	shortParameters.connectTimeoutMs = 2U;
	NamePort first(pair.clientRunner, resolver);
	NamePort second(pair.clientRunner, resolver);
	NamePort third(pair.clientRunner, resolver);
	VHAL_CHECK_EQ(first.SetParameters(longParameters), ResultStatus::ok);
	VHAL_CHECK_EQ(second.SetParameters(longParameters), ResultStatus::ok);
	VHAL_CHECK_EQ(third.SetParameters(shortParameters), ResultStatus::ok);

	ResolveRun alpha;
	alpha.port = &first;
	alpha.name = "alpha.example";
	alpha.expected = Ipv4Address(10, 1, 1, 1);
	ResolveRun beta;
	beta.port = &second;
	beta.name = "beta.example";
	beta.expected = Ipv4Address(10, 1, 1, 2);
	ResolveRun mixed;
	mixed.port = &third;
	mixed.name = "alpha.example";
	mixed.expected = Ipv4Address(10, 1, 1, 1);
	mixed.mayTimeOut = true;

	std::thread alphaThread(RunResolves, &alpha);
	std::thread betaThread(RunResolves, &beta);
	std::thread mixedThread(RunResolves, &mixed);
	alphaThread.join();
	betaThread.join();
	mixedThread.join();

	VHAL_CHECK_EQ(alpha.wrong.load(), 0U);
	VHAL_CHECK_EQ(alpha.completed.load(), resolveRounds);
	VHAL_CHECK_EQ(beta.wrong.load(), 0U);
	VHAL_CHECK_EQ(beta.completed.load(), resolveRounds);
	VHAL_CHECK_EQ(mixed.wrong.load(), 0U);
	VHAL_CHECK_EQ(mixed.completed.load() + mixed.timedOut.load(), resolveRounds);
	server->serving.store(true);
}


// A resolver that refuses every start, as a full ARP table refuses a query: the Resolve of the port waits for its turn until its deadline, and
// asks the resolver a bounded number of times. Each refusal is a question of the port, and the thread does not ask it in a spin, which would count
// thousands of starts in the half second that the port waits.
void RefusedStartDoesNotSpinUntilTheDeadline() {
	PathPair& pair = *new PathPair();
	NameResolver& resolver = *new NameResolver(pair.client, ThreadSafeRandom);
	resolver.SetServers(addressServer, std::nullopt);
	CountingResolver<NameResolver>& counting = *new CountingResolver<NameResolver>(resolver);
	counting.refuse.store(true);

	CountingPort& port = *new CountingPort(pair.clientRunner, counting);
	SocketAdapter::Parameters parameters;
	parameters.connectTimeoutMs = 400U;
	VHAL_CHECK_EQ(port.SetParameters(parameters), ResultStatus::ok);

	// The thread and its results are never destroyed, so a failing run that leaves the thread in the port is not a crash of the test.
	std::atomic<bool>& finished = *new std::atomic<bool>(false);
	Result<Ipv4Address>& outcome = *new Result<Ipv4Address>(ResultStatus::notReady);
	std::thread(
		[&port, &finished, &outcome]() {
			outcome = port.Resolve("alpha.example");
			finished.store(true);
		})
		.detach();

	int64 waitStartUs = MicrosecondsNow();
	while (!finished.load() && counting.starts.load() < callLimit && ElapsedMs(waitStartUs) < 20000) {
		std::this_thread::sleep_for(1ms);
	}

	VHAL_CHECK(finished.load());
	VHAL_CHECK(counting.starts.load() < callLimit);
	VHAL_CHECK(outcome.IsErr());
	VHAL_CHECK_EQ(outcome.Error(), ResultStatus::timeout);
}


// A resolution that another port's time-out does not cancel. The name server is silent at first, so the first port's query is dropped and it
// waits for the retransmission. The second port waits behind it with a deadline of 200 ms and times out. The first port's query is then answered
// at its retransmission, and it gets its address.
void TimeOutOfOnePortDoesNotCancelAnotherResolution() {
	PathPair& pair = *new PathPair();
	NameServer *server = StartNameServer(pair);
	server->serving.store(false);
	NameResolver resolver(pair.client, ThreadSafeRandom);
	resolver.SetServers(addressServer, std::nullopt);

	SocketAdapter::Parameters longParameters;
	longParameters.connectTimeoutMs = 5000U;
	SocketAdapter::Parameters shortParameters;
	shortParameters.connectTimeoutMs = 200U;
	NamePort first(pair.clientRunner, resolver);
	NamePort second(pair.clientRunner, resolver);
	VHAL_CHECK_EQ(first.SetParameters(longParameters), ResultStatus::ok);
	VHAL_CHECK_EQ(second.SetParameters(shortParameters), ResultStatus::ok);

	Result<Ipv4Address> firstAnswer = ResultStatus::notReady;
	std::thread firstThread([&first, &firstAnswer]() {
		firstAnswer = first.Resolve("alpha.example");
	});
	std::this_thread::sleep_for(100ms);

	Result<Ipv4Address> secondAnswer = second.Resolve("beta.example");
	VHAL_CHECK(secondAnswer.IsErr());
	VHAL_CHECK_EQ(secondAnswer.Error(), ResultStatus::timeout);

	server->serving.store(true);
	firstThread.join();
	VHAL_CHECK(firstAnswer.IsOk());
	VHAL_CHECK(firstAnswer.IsOk() && firstAnswer.Value() == Ipv4Address(10, 1, 1, 1));
}


// The HTTP server of the threaded tests: one connection at a time, so a slot that is not freed shows at once. Its handlers answer, or defer their
// answer to a step that reads a flag which the test sets from another thread.
std::atomic<bool> laterAnswerReady{ false };
std::atomic<uint32> laterAbandonedCalls{ 0U };


void HelloHandler(HttpExchange& exchange) {
	exchange.Respond(200U, "hello");
}


void LaterStep(HttpExchange& exchange) {
	if (!laterAnswerReady.load()) {
		return;
	}

	exchange.Respond(200U, "done");
}


void LaterAbandoned() {
	laterAbandonedCalls++;
}


void LaterHandler(HttpExchange& exchange) {
	exchange.RespondLater(&LaterStep, &LaterAbandoned, 10000U);
}


void LimitHandler(HttpExchange& exchange) {
	exchange.RespondLater(&LaterStep, &LaterAbandoned, 300U);
}


using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder()
		.Get("/hello", &HelloHandler)
		.Get("/later", &LaterHandler)
		.Get("/limit", &LimitHandler);
}>;


using Server = HttpServer<Routes, 1, 256, 256>;


struct ServerThread {
	Server *server = nullptr;
	PathRunner *runner = nullptr;
	std::atomic<bool> stop{ false };
	std::thread worker;
};


// The loop of the server's thread. The host's clock of System is set by the test shim, and only this thread sets it, so the server's time-outs
// run on the real time: the clock is set to the steady clock before each pass. The loop ends when its rig is destroyed, so that no two servers
// of the tests run at once, and the shim's clock has one writer at a time.
void RunServer(ServerThread *thread) {
	uint32 seen = 0U;
	while (!thread->stop.load()) {
		VhalSim::SetMs(SteadyNowMs());
		if (!thread->server->Process()) {
			seen = thread->runner->WaitForActivity(seen, 10U);
		}
	}
}


// A listener on the service port of the server, with its HttpServer in a thread of its own, and the server's time-outs as given.
struct HttpRig {
	PathPair& pair = *new PathPair();
	PathListener listener;
	Server server;


	ServerThread *thread = nullptr;


	HttpRig(uint32 idleMs, uint32 requestMs) : listener(pair.serverRunner), server(listener) {
		SocketListenerAdapter::Parameters parameters;
		parameters.port = servicePort;
		parameters.backlog = 2U;
		VHAL_CHECK_EQ(listener.SetParameters(parameters), ResultStatus::ok);
		listener.SetAcceptTimeout(0U);
		server.SetTimeouts(idleMs, requestMs);
		thread = new ServerThread();
		thread->server = &server;
		thread->runner = &pair.serverRunner;
		thread->worker = std::thread(RunServer, thread);
	}


	// The server's thread ends before the server and its listener are destroyed.
	~HttpRig() {
		thread->stop.store(true);
		thread->worker.join();
	}


	HttpRig(const HttpRig&) = delete;
	HttpRig& operator=(const HttpRig&) = delete;
};


// A request and the answer to it: sent on a fresh connection from the client, and the reply read to the end of the stream.
ResultStatus Exchange(PathPair& pair, std::string_view request, std::string& reply) {
	PathPort *client = ConnectToServer(pair, servicePort, longConnectMs);
	VHAL_CHECK_EQ(WriteText(*client, request), ResultStatus::ok);
	ResultStatus outcome = ReadUntilClosed(*client, reply);
	static_cast<void>(client->Close());
	return outcome;
}


// A client that connects and sends nothing: the server's idle time-out closes the connection, and the client reads its end of the stream after
// at least the idle limit. The slot is then free for the next client, which gets its answer.
void IdleClientIsClosedAndTheSlotIsFree() {
	constexpr uint32 idleMs = 300U;
	HttpRig rig(idleMs, idleMs);
	PathPort *silent = ConnectToServer(rig.pair, servicePort, longConnectMs);
	int64 openedUs = MicrosecondsNow();
	std::string reply;
	ResultStatus outcome = ReadUntilClosed(*silent, reply);
	VHAL_CHECK_EQ(outcome, ResultStatus::connectionClosed);
	VHAL_CHECK(ElapsedMs(openedUs) >= idleMs - 50);
	VHAL_CHECK(reply.empty());
	static_cast<void>(silent->Close());

	std::string served;
	VHAL_CHECK_EQ(Exchange(rig.pair, "GET /hello HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n", served), ResultStatus::connectionClosed);
	VHAL_CHECK(served.find("HTTP/1.1 200") == 0U);
	VHAL_CHECK(served.find("hello") != std::string::npos);
}


// A request whose head never ends: the request time-out answers 408, and the connection closes.
void StalledRequestGetsAn408AndCloses() {
	HttpRig rig(5000U, 300U);
	PathPort *stalled = ConnectToServer(rig.pair, servicePort, longConnectMs);
	VHAL_CHECK_EQ(WriteText(*stalled, "GET /hello HTTP/1.1\r\nHost: x\r\n"), ResultStatus::ok);
	std::string reply;
	VHAL_CHECK_EQ(ReadUntilClosed(*stalled, reply), ResultStatus::connectionClosed);
	VHAL_CHECK(reply.find("HTTP/1.1 408") == 0U);
	static_cast<void>(stalled->Close());
}


// A deferred answer that another thread gives: the step runs in the server's thread at each pass, and writes the answer once the flag is set.
void DeferredAnswerGivenByAnotherThread() {
	HttpRig rig(5000U, 5000U);
	laterAnswerReady.store(false);
	laterAbandonedCalls.store(0U);

	PathPort *client = ConnectToServer(rig.pair, servicePort, longConnectMs);
	VHAL_CHECK_EQ(WriteText(*client, "GET /later HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n"), ResultStatus::ok);
	std::this_thread::sleep_for(200ms);
	laterAnswerReady.store(true);

	std::string reply;
	VHAL_CHECK_EQ(ReadUntilClosed(*client, reply), ResultStatus::connectionClosed);
	VHAL_CHECK(reply.find("HTTP/1.1 200") == 0U);
	VHAL_CHECK(reply.find("done") != std::string::npos);
	VHAL_CHECK_EQ(laterAbandonedCalls.load(), 0U);
	static_cast<void>(client->Close());
}


// A deferred answer that nobody gives: at its wait limit of 300 ms the server runs the abandoned callback once, and answers 500.
void DeferredAnswerAtItsWaitLimitIsAbandonedOnce() {
	HttpRig rig(5000U, 5000U);
	laterAnswerReady.store(false);
	laterAbandonedCalls.store(0U);

	PathPort *client = ConnectToServer(rig.pair, servicePort, longConnectMs);
	int64 sentUs = MicrosecondsNow();
	VHAL_CHECK_EQ(WriteText(*client, "GET /limit HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n"), ResultStatus::ok);

	std::string reply;
	VHAL_CHECK_EQ(ReadUntilClosed(*client, reply), ResultStatus::connectionClosed);
	VHAL_CHECK(ElapsedMs(sentUs) >= 250);
	VHAL_CHECK(reply.find("HTTP/1.1 500") == 0U);
	VHAL_CHECK_EQ(laterAbandonedCalls.load(), 1U);
	static_cast<void>(client->Close());
}


// A client that leaves while its deferred answer waits: the server does not read the connection in that time, so the answer is written to a closed
// peer, and the connection closes after it. The slot is then free for the next client, which gets its answer. The step answered, so abandoned is not
// called.
void ClientLeavingDuringTheWaitFreesTheSlot() {
	HttpRig rig(5000U, 5000U);
	laterAnswerReady.store(false);
	laterAbandonedCalls.store(0U);

	PathPort *leaving = ConnectToServer(rig.pair, servicePort, longConnectMs);
	VHAL_CHECK_EQ(WriteText(*leaving, "GET /later HTTP/1.1\r\nHost: x\r\n\r\n"), ResultStatus::ok);
	std::this_thread::sleep_for(200ms);
	static_cast<void>(leaving->Close());
	std::this_thread::sleep_for(100ms);
	laterAnswerReady.store(true);

	std::string served;
	VHAL_CHECK_EQ(Exchange(rig.pair, "GET /hello HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n", served), ResultStatus::connectionClosed);
	VHAL_CHECK(served.find("HTTP/1.1 200") == 0U);
	VHAL_CHECK_EQ(laterAbandonedCalls.load(), 0U);
}


// A pooled connection that the peer closes while nobody reads it: the slot stays taken until its owner closes it, so Accept says busy and keeps the
// waiting connection in the stack. The owner, in another thread, reads the end of the stream and closes; then the accepting thread takes the slot,
// and the next connection's bytes come through it.
void PeerClosedPooledConnectionHoldsItsSlotUntilItsOwnerCloses() {
	PathPair& pair = *new PathPair();
	PathListener listener(pair.serverRunner);
	SocketListenerAdapter::Parameters parameters;
	parameters.port = pathListenPort;
	parameters.backlog = 2U;
	VHAL_CHECK_EQ(listener.SetParameters(parameters), ResultStatus::ok);
	listener.SetAcceptTimeout(5000U);

	PathPort *first = ConnectToServer(pair, pathListenPort, longConnectMs);
	SocketAdapter *pooled = AcceptFrom(listener);
	VHAL_CHECK(pooled != nullptr);
	PathPort *second = ConnectToServer(pair, pathListenPort, longConnectMs);

	static_cast<void>(first->Close());
	std::this_thread::sleep_for(100ms);
	listener.SetAcceptTimeout(0U);
	VHAL_CHECK_EQ(listener.Accept().Error(), ResultStatus::busy);

	ResultStatus readOutcome = ResultStatus::ok;
	std::thread owner([pooled, &readOutcome]() {
		std::array<uint8, 8U> buffer{};
		Result<uint32> got = pooled->ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
		readOutcome = got.IsErr() ? got.Error() : ResultStatus::ok;
		static_cast<void>(pooled->Close());
	});
	owner.join();
	VHAL_CHECK_EQ(readOutcome, ResultStatus::connectionClosed);

	listener.SetAcceptTimeout(5000U);
	SocketAdapter *reused = AcceptFrom(listener);
	VHAL_CHECK(reused == pooled);
	VHAL_CHECK_EQ(WriteText(*second, "ping"), ResultStatus::ok);
	std::array<uint8, 4U> bytes{};
	Result<uint32> got = reused->ReadByteArray(bytes.data(), 4U);
	VHAL_CHECK(got.IsOk());
	VHAL_CHECK(got.IsOk() && got.Value() == 4U);
	VHAL_CHECK(std::string(reinterpret_cast<const char *>(bytes.data()), bytes.size()) == "ping");
	static_cast<void>(reused->Close());
	static_cast<void>(second->Close());
}


// A Close() from another thread while the Open() waits for the answer of a silent name server. The Open() ends at once with noConnection, not at its
// connect timeout, and the resolver is free: the name answers for the owner's next Resolve(). The port's next Open() works.
void CloseDuringResolutionEndsTheOpen() {
	PathPair& pair = *new PathPair();
	PathListener listener(pair.serverRunner);
	SocketListenerAdapter::Parameters parameters;
	parameters.port = servicePort;
	parameters.backlog = 2U;
	VHAL_CHECK_EQ(listener.SetParameters(parameters), ResultStatus::ok);

	NameServer *server = StartNameServer(pair);
	server->serving.store(false);
	NameResolver resolver(pair.client, ThreadSafeRandom);
	resolver.SetServers(addressServer, std::nullopt);
	SocketAdapter::Parameters longParameters;
	longParameters.connectTimeoutMs = 5000U;
	NamePort port(pair.clientRunner, resolver);
	VHAL_CHECK_EQ(port.SetParameters(longParameters), ResultStatus::ok);

	ResultStatus outcome = ResultStatus::ok;
	int64 startUs = MicrosecondsNow();
	std::thread opener([&port, &outcome]() {
		outcome = port.Open("alpha.example", servicePort);
	});
	std::this_thread::sleep_for(200ms);
	VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
	opener.join();
	VHAL_CHECK_EQ(outcome, ResultStatus::noConnection);
	VHAL_CHECK(ElapsedMs(startUs) < 4000);
	VHAL_CHECK(!port.IsOpen());

	server->serving.store(true);
	Result<Ipv4Address> free = port.Resolve("beta.example");
	VHAL_CHECK(free.IsOk());
	VHAL_CHECK(free.IsOk() && free.Value() == Ipv4Address(10, 1, 1, 2));
	VHAL_CHECK_EQ(port.Open("192.168.1.10", servicePort), ResultStatus::ok);
	VHAL_CHECK(AcceptFrom(listener) != nullptr);
	VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
}


// A port waits for the resolver while another port's resolution runs, and a Close() from another thread ends that wait. The other port's
// resolution is not cancelled: its query is answered at the retransmission, and it gets its address. The resolver is then free for the next name.
void CloseWhileWaitingForAnotherPortsResolutionEndsTheOpen() {
	PathPair& pair = *new PathPair();
	PathListener listener(pair.serverRunner);
	SocketListenerAdapter::Parameters parameters;
	parameters.port = servicePort;
	parameters.backlog = 2U;
	VHAL_CHECK_EQ(listener.SetParameters(parameters), ResultStatus::ok);

	NameServer *server = StartNameServer(pair);
	server->serving.store(false);
	NameResolver resolver(pair.client, ThreadSafeRandom);
	resolver.SetServers(addressServer, std::nullopt);
	SocketAdapter::Parameters longParameters;
	longParameters.connectTimeoutMs = 5000U;
	NamePort other(pair.clientRunner, resolver);
	NamePort port(pair.clientRunner, resolver);
	VHAL_CHECK_EQ(other.SetParameters(longParameters), ResultStatus::ok);
	VHAL_CHECK_EQ(port.SetParameters(longParameters), ResultStatus::ok);

	Result<Ipv4Address> otherAnswer = ResultStatus::notReady;
	std::thread otherThread([&other, &otherAnswer]() {
		otherAnswer = other.Resolve("alpha.example");
	});
	std::this_thread::sleep_for(100ms);

	ResultStatus outcome = ResultStatus::ok;
	int64 startUs = MicrosecondsNow();
	std::thread opener([&port, &outcome]() {
		outcome = port.Open("beta.example", servicePort);
	});
	std::this_thread::sleep_for(200ms);
	VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
	opener.join();
	VHAL_CHECK_EQ(outcome, ResultStatus::noConnection);
	VHAL_CHECK(ElapsedMs(startUs) < 4000);
	VHAL_CHECK(!port.IsOpen());

	server->serving.store(true);
	otherThread.join();
	VHAL_CHECK(otherAnswer.IsOk());
	VHAL_CHECK(otherAnswer.IsOk() && otherAnswer.Value() == Ipv4Address(10, 1, 1, 1));

	Result<Ipv4Address> free = port.Resolve("beta.example");
	VHAL_CHECK(free.IsOk() && free.Value() == Ipv4Address(10, 1, 1, 2));
	VHAL_CHECK_EQ(port.Open("192.168.1.10", servicePort), ResultStatus::ok);
	VHAL_CHECK(AcceptFrom(listener) != nullptr);
	VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
}


// Closes that come before an Open() and two in a row do not end a later Open(): a Close() before the call is not counted for it. Two Close() calls
// during the connect of an Open() end it once, with noConnection, and the port opens again afterwards.
void CloseBeforeOpenDoesNotEndIt() {
	PathPair& pair = *new PathPair();
	PathListener listener(pair.serverRunner);
	SocketListenerAdapter::Parameters parameters;
	parameters.port = servicePort;
	parameters.backlog = 2U;
	VHAL_CHECK_EQ(listener.SetParameters(parameters), ResultStatus::ok);

	PathPort *port = MakePathPort(pair.clientRunner, longConnectMs, ioLimitMs);
	VHAL_CHECK_EQ(port->Close(), ResultStatus::ok);
	VHAL_CHECK_EQ(port->Close(), ResultStatus::ok);
	VHAL_CHECK_EQ(port->Open("192.168.1.10", servicePort), ResultStatus::ok);
	SocketAdapter *first = AcceptFrom(listener);
	VHAL_CHECK(first != nullptr);
	VHAL_CHECK_EQ(port->Close(), ResultStatus::ok);
	// The pool holds one connection, and the owner frees its slot by closing it.
	VHAL_CHECK_EQ(first->Close(), ResultStatus::ok);

	ResultStatus outcome = ResultStatus::ok;
	std::thread opener([port, &outcome]() {
		outcome = port->Open("192.168.1.77", servicePort);
	});
	int64 waitStartUs = MicrosecondsNow();
	while (!port->IsOpen() && ElapsedMs(waitStartUs) < 5000) {
		std::this_thread::sleep_for(1ms);
	}

	VHAL_CHECK_EQ(port->Close(), ResultStatus::ok);
	VHAL_CHECK_EQ(port->Close(), ResultStatus::ok);
	opener.join();
	VHAL_CHECK_EQ(outcome, ResultStatus::noConnection);
	VHAL_CHECK(!port->IsOpen());

	VHAL_CHECK_EQ(port->Open("192.168.1.10", servicePort), ResultStatus::ok);
	VHAL_CHECK(AcceptFrom(listener) != nullptr);
	VHAL_CHECK_EQ(port->Close(), ResultStatus::ok);
}


}


// The runner of these tests sleeps for up to 20 s between its passes, so a wait ends at once only when the Close() wakes the runner's thread.
RtosRunnerSettings LongSleepSettings() {
	RtosRunnerSettings settings;
	settings.maximumSleepMs = 20000U;
	return settings;
}


// A thread waits in Accept() with a time-out of 15 s, and the test's own thread closes the listener. The wait ends with noConnection in well
// under 5 s.
void AcceptEndsByCloseFromAnotherThread() {
	PathPair& pair = *new PathPair(LongSleepSettings());
	PathListener& listener = *new PathListener(pair.serverRunner);
	SocketListenerAdapter::Parameters parameters;
	parameters.port = servicePort;
	parameters.backlog = 2U;
	VHAL_CHECK_EQ(listener.SetParameters(parameters), ResultStatus::ok);
	listener.SetAcceptTimeout(15000U);

	ResultStatus outcome = ResultStatus::ok;
	std::thread acceptor([&listener, &outcome]() {
		Result<SocketAdapter *> accepted = listener.Accept();
		outcome = accepted.IsOk() ? ResultStatus::ok : accepted.Error();
	});
	std::this_thread::sleep_for(200ms);
	int64 closeStartUs = MicrosecondsNow();
	VHAL_CHECK_EQ(listener.Close(), ResultStatus::ok);
	acceptor.join();
	VHAL_CHECK_EQ(outcome, ResultStatus::noConnection);
	VHAL_CHECK(ElapsedMs(closeStartUs) < 5000);
}


// A thread waits in the receive of a DatagramPort with a time-out of 15 s, and the test's own thread closes the port. The receive ends with
// noConnection in well under 5 s.
void DatagramReceiveEndsByCloseFromAnotherThread() {
	PathPair& pair = *new PathPair(LongSleepSettings());
	DatagramPort<PathRunner>& port = *new DatagramPort<PathRunner>(pair.clientRunner);
	DatagramAdapter::Parameters parameters;
	parameters.localPort = 9000U;
	VHAL_CHECK_EQ(port.SetParameters(parameters), ResultStatus::ok);
	port.SetIoTimeout(15000U);

	ResultStatus outcome = ResultStatus::ok;
	std::thread receiver([&port, &outcome]() {
		std::array<uint8, 16U> buffer{};
		Result<DatagramAdapter::Datagram> received = port.ReceiveFrom(std::span<uint8>(buffer));
		outcome = received.IsOk() ? ResultStatus::ok : received.Error();
	});
	std::this_thread::sleep_for(200ms);
	int64 closeStartUs = MicrosecondsNow();
	VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
	receiver.join();
	VHAL_CHECK_EQ(outcome, ResultStatus::noConnection);
	VHAL_CHECK(ElapsedMs(closeStartUs) < 5000);
}


// A thread reads from an open connection with an I/O time-out of 15 s, and the test's own thread closes the port. The peer is silent from the
// accept on, since its frames are dropped, so nothing but the Close() can end the read in time. The read ends with connectionClosed.
void ReadEndsByCloseFromAnotherThread() {
	PathPair& pair = *new PathPair(LongSleepSettings());
	PathListener listener(pair.serverRunner);
	SocketListenerAdapter::Parameters parameters;
	parameters.port = servicePort;
	parameters.backlog = 2U;
	VHAL_CHECK_EQ(listener.SetParameters(parameters), ResultStatus::ok);

	PathPort *client = MakePathPort(pair.clientRunner, longConnectMs, 15000U);
	VHAL_CHECK_EQ(client->Open("192.168.1.10", servicePort), ResultStatus::ok);
	VHAL_CHECK(AcceptFrom(listener) != nullptr);
	pair.serverLink.DropNextSent(100000U);

	ResultStatus outcome = ResultStatus::ok;
	std::thread reader([client, &outcome]() {
		uint8 byte = 0U;
		Result<uint32> received = client->ReadByteArray(&byte, 1U);
		outcome = received.IsOk() ? ResultStatus::ok : received.Error();
	});
	std::this_thread::sleep_for(200ms);
	int64 closeStartUs = MicrosecondsNow();
	VHAL_CHECK_EQ(client->Close(), ResultStatus::ok);
	reader.join();
	VHAL_CHECK_EQ(outcome, ResultStatus::connectionClosed);
	VHAL_CHECK(ElapsedMs(closeStartUs) < 5000);
}


// A thread opens a port by a name whose name server never answers, with a connect time-out of 15 s. The resolver sends its query at 0, 1, 3 and
// 7 s, and gives up at 11 s with timeout. The test's own thread closes the port at 8 s, after the last send and before that give-up, so no
// resolver timer is due before the Close: the Open must end with noConnection in well under 5 s, and not with the resolver's timeout.
void OpenByNameEndsByCloseFromAnotherThread() {
	PathPair& pair = *new PathPair(LongSleepSettings());
	NameServer *server = StartNameServer(pair);
	server->serving.store(false);
	NameResolver resolver(pair.client, ThreadSafeRandom);
	resolver.SetServers(addressServer, std::nullopt);
	SocketAdapter::Parameters longParameters;
	longParameters.connectTimeoutMs = 15000U;
	NamePort& port = *new NamePort(pair.clientRunner, resolver);
	VHAL_CHECK_EQ(port.SetParameters(longParameters), ResultStatus::ok);

	ResultStatus outcome = ResultStatus::ok;
	std::thread opener([&port, &outcome]() {
		outcome = port.Open("alpha.example", servicePort);
	});
	std::this_thread::sleep_for(8000ms);
	int64 closeStartUs = MicrosecondsNow();
	VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
	opener.join();
	VHAL_CHECK_EQ(outcome, ResultStatus::noConnection);
	VHAL_CHECK(ElapsedMs(closeStartUs) < 5000);
	VHAL_CHECK(!port.IsOpen());
}


// The accepting thread listens again in each round and accepts, while the test's own thread closes the listener and opens and closes a client
// port on it. The listener is closed from another thread in the middle of the accepts, so each Accept() ends with a connection, noConnection or
// timeout, and the next round listens again. No round fails, and the listener is left closed.
void ListenerClosedFromAnotherThreadListensAgain() {
	constexpr uint32 rounds = 40U;
	PathPair& pair = *new PathPair(LongSleepSettings());
	PathListener& listener = *new PathListener(pair.serverRunner);
	listener.SetAcceptTimeout(200U);
	SocketListenerAdapter::Parameters parameters;
	parameters.port = servicePort;
	parameters.backlog = 2U;

	std::atomic<uint32> listenFailures{ 0U };
	std::atomic<uint32> unexpected{ 0U };
	std::atomic<uint32> accepted{ 0U };
	std::thread acceptor([&listener, &parameters, &listenFailures, &unexpected, &accepted]() {
		for (uint32 round = 0U; round < rounds; round++) {
			if (listener.SetParameters(parameters) != ResultStatus::ok) {
				listenFailures++;
			}

			Result<SocketAdapter *> connection = listener.Accept();
			if (connection.IsOk()) {
				accepted++;
				static_cast<void>(connection.Value()->Close());
			} else if (connection.Error() != ResultStatus::noConnection && connection.Error() != ResultStatus::timeout && connection.Error() != ResultStatus::busy) {
				unexpected++;
			}
		}
	});

	PathPort *client = MakePathPort(pair.clientRunner, 2000U, 2000U);
	for (uint32 round = 0U; round < rounds; round++) {
		static_cast<void>(client->Open("192.168.1.10", servicePort));
		static_cast<void>(client->Close());
		static_cast<void>(listener.Close());
	}

	acceptor.join();
	VHAL_CHECK_EQ(listenFailures.load(), 0U);
	VHAL_CHECK_EQ(unexpected.load(), 0U);
	VHAL_CHECK_EQ(listener.Close(), ResultStatus::ok);
}


int main() {
	AcceptEndsByCloseFromAnotherThread();
	DatagramReceiveEndsByCloseFromAnotherThread();
	ReadEndsByCloseFromAnotherThread();
	OpenByNameEndsByCloseFromAnotherThread();
	ListenerClosedFromAnotherThreadListensAgain();
	OpenRefusedInThreadsFreesTheSlot();
	OpenWithoutRouteIsNoConnectionAtOnce();
	SilentNeighbourTimesOutAndFreesTheSlot();
	CloseDuringConnectEndsTheOpen();
	DatagramSendAndReceiveEndByCloseFromAThirdThread();
	ThreePortsOnOneDnsClientGetTheirOwnAnswers();
	RefusedStartDoesNotSpinUntilTheDeadline();
	TimeOutOfOnePortDoesNotCancelAnotherResolution();
	IdleClientIsClosedAndTheSlotIsFree();
	StalledRequestGetsAn408AndCloses();
	DeferredAnswerGivenByAnotherThread();
	DeferredAnswerAtItsWaitLimitIsAbandonedOnce();
	ClientLeavingDuringTheWaitFreesTheSlot();
	PeerClosedPooledConnectionHoldsItsSlotUntilItsOwnerCloses();
	CloseDuringResolutionEndsTheOpen();
	CloseWhileWaitingForAnotherPortsResolutionEndsTheOpen();
	CloseBeforeOpenDoesNotEndIt();
	VhalCheck::ExitNow("TestSocketPortPaths");
}
