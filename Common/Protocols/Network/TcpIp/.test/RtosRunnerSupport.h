#pragma once
// Support of the threaded tests of RtosRunner. Two stacks sit on one wire (ThreadedLink), and each has a runner of its own with its own thread.
// The clock of the stacks is the steady clock in whole milliseconds, and their random source is an atomic counter, because two threads draw from
// it. The threads are detached, so a test allocates its stacks and runners with new and never destroys them: a runner's thread uses them until
// the program ends with VhalCheck::ExitNow. VhalCheck counts without a lock, so a thread records its results in atomics and the test's own thread
// makes the checks.
#include "ThreadedLink.h"
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/RtosRunner.h>
#include <Protocols/Network/TcpIp/SocketListenerPort.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <vector>


namespace RunnerTest {


using HostClock = std::chrono::steady_clock;


inline constexpr MacAddress macServer{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A } };
inline constexpr MacAddress macClient{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0B } };
inline constexpr Ipv4Address addressServer(192, 168, 1, 10);
inline constexpr Ipv4Address addressClient(192, 168, 1, 1);
inline constexpr Ipv4Address netmask24(255, 255, 255, 0);
inline constexpr Ipv4Address noAddress{};
inline constexpr uint16 servicePort = 7000U;


// The clock of the stacks: the steady clock in whole milliseconds, which wraps at 32 bits as the stacks expect.
inline uint32 SteadyNowMs() {
	return static_cast<uint32>(std::chrono::duration_cast<std::chrono::milliseconds>(HostClock::now().time_since_epoch()).count());
}


// The random source of the stacks, safe for two threads.
inline std::atomic<uint32> randomCalls{ 0U };


inline uint32 ThreadSafeRandom() {
	return randomCalls.fetch_add(1U, std::memory_order_relaxed) * 2654435761U + 0x1234567U;
}


// The time since the test started, in microseconds, on the steady clock.
inline int64 MicrosecondsNow() {
	return std::chrono::duration_cast<std::chrono::microseconds>(HostClock::now().time_since_epoch()).count();
}


inline constexpr auto BuildClientStack() {
	return TcpIp::InterfaceBuilder().Clock<&SteadyNowMs>().Random<&ThreadSafeRandom>().Tcp(8U).ArpPending(2U);
}


inline constexpr auto BuildServerStack() {
	return TcpIp::InterfaceBuilder().Clock<&SteadyNowMs>().Random<&ThreadSafeRandom>().Tcp(8U).TcpListeners(2U).ArpPending(2U);
}


using ClientStack = TcpIp::Interface<&BuildClientStack>;
using ServerStack = TcpIp::Interface<&BuildServerStack>;
using ServerRunner = RtosRunner<ServerStack, 512U>;


template <std::size_t Waiters>
using ClientRunnerOf = RtosRunner<ClientStack, 512U, Waiters>;


using ClientRunner = ClientRunnerOf<8U>;
using ClientPort = SocketPort<ClientRunner>;
using ServerListener = SocketListenerPort<ServerRunner, 4U>;


// Two stacks on one wire, the server at 192.168.1.10 and the client at 192.168.1.1, each with its runner. A link built without service gives its
// runner no service handler, so that runner polls its link every pollIntervalMs. The objects are never destroyed (see the top of this file).
template <std::size_t ClientWaiters = 8U>
class RunnerPair {
public:
	ThreadedLink serverLink;
	ThreadedLink clientLink;
	ServerStack server;
	ClientStack client;
	ServerRunner serverRunner;
	ClientRunnerOf<ClientWaiters> clientRunner;


	RunnerPair(bool serverServices, bool clientServices) :
		serverLink(macServer, serverServices),
		clientLink(macClient, clientServices),
		server(serverLink),
		client(clientLink),
		serverRunner(server),
		clientRunner(client) {
		ThreadedLink::Connect(serverLink, clientLink);
		VHAL_CHECK_EQ(server.SetAddress(addressServer, netmask24, noAddress), ResultStatus::ok);
		VHAL_CHECK_EQ(client.SetAddress(addressClient, netmask24, noAddress), ResultStatus::ok);
	}


	RunnerPair(const RunnerPair&) = delete;
	RunnerPair& operator=(const RunnerPair&) = delete;


	// Starts both threads with the settings given.
	void Start(const RtosRunnerSettings& settings = {}) {
		VHAL_CHECK_EQ(serverRunner.Start(settings), ResultStatus::ok);
		VHAL_CHECK_EQ(clientRunner.Start(settings), ResultStatus::ok);
	}
};


// Listens on servicePort with a pool of four connections, and starts it.
inline ServerListener *ListenOnServicePort(ServerRunner& runner) {
	ServerListener *listener = new ServerListener(runner);
	SocketListenerAdapter::Parameters parameters;
	parameters.port = servicePort;
	parameters.backlog = 4U;
	VHAL_CHECK_EQ(listener->SetParameters(parameters), ResultStatus::ok);
	return listener;
}


// A client port with the default parameters, and the I/O limit given.
inline ClientPort *MakeClientPort(ClientRunner& runner, uint32 ioTimeoutMs) {
	ClientPort *port = new ClientPort(runner);
	VHAL_CHECK_EQ(port->SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
	port->SetIoTimeout(ioTimeoutMs);
	return port;
}


// Both ends of one connection: the client's port and the server's connection, which the listener has accepted.
struct Connected {
	ClientPort *client = nullptr;
	SocketAdapter *server = nullptr;
};


// Opens a client port of the pair to the listener, and accepts the connection on the server side. The test's own thread does both.
inline Connected ConnectPair(RunnerPair<>& pair, ServerListener& listener, uint32 ioTimeoutMs) {
	Connected connected;
	connected.client = MakeClientPort(pair.clientRunner, ioTimeoutMs);
	VHAL_CHECK_EQ(connected.client->Open("192.168.1.10", servicePort), ResultStatus::ok);
	Result<SocketAdapter *> accepted = listener.Accept();
	VHAL_CHECK(accepted.IsOk());
	connected.server = accepted.IsOk() ? accepted.Value() : nullptr;
	return connected;
}


// The echo side of a round trip, on an accepted connection. Its thread, for each of rounds bytes, reads one byte, stores the time, and writes the
// byte back. The time is stored before the write, so it is in place when the write sends the byte and the reader's wake sees it.
struct Echo {
	SocketAdapter *connection = nullptr;
	std::size_t rounds = 0U;
	std::atomic<int64> writeStartUs{ 0 };
	std::atomic<bool> finished{ false };
	std::atomic<bool> failed{ false };


	Echo(SocketAdapter *given, std::size_t roundCount) : connection(given), rounds(roundCount) {
	}
};


inline void RunEcho(Echo *echo) {
	for (std::size_t round = 0U; round < echo->rounds; round++) {
		uint8 byte = 0U;
		Result<uint32> received = echo->connection->ReadByteArray(&byte, 1U);
		if (received.IsErr() || received.Value() != 1U) {
			echo->failed.store(true);
			break;
		}

		echo->writeStartUs.store(MicrosecondsNow());
		if (echo->connection->WriteByteArray(&byte, 1U) != ResultStatus::ok) {
			echo->failed.store(true);
			break;
		}
	}

	echo->finished.store(true);
}


// The round trip of rounds bytes between the client's port and an echo thread on the server's accepted connection. Each latency is taken from the
// echo's write to the client's wake, in microseconds. The echo thread is started here and ends with the rounds.
inline std::vector<int64> PingPongLatencies(ClientPort& port, SocketAdapter *connection, std::size_t rounds) {
	Echo *echo = new Echo(connection, rounds);
	std::thread(RunEcho, echo).detach();

	std::vector<int64> latencies;
	latencies.reserve(rounds);
	for (std::size_t round = 0U; round < rounds; round++) {
		uint8 byte = static_cast<uint8>(round);
		VHAL_CHECK_EQ(port.WriteByteArray(&byte, 1U), ResultStatus::ok);
		uint8 reply = 0U;
		Result<uint32> received = port.ReadByteArray(&reply, 1U);
		int64 wokeUs = MicrosecondsNow();
		if (received.IsErr() || received.Value() != 1U || reply != byte) {
			break;
		}

		latencies.push_back(wokeUs - echo->writeStartUs.load());
	}

	VHAL_CHECK_EQ(latencies.size(), rounds);
	VHAL_CHECK(!echo->failed.load());
	return latencies;
}


// Prints the median and the largest of the samples, in milliseconds, under the label, and returns the median, or 1e9 when there are no samples.
inline double PrintLatencies(const char *label, std::vector<int64> samplesUs) {
	if (samplesUs.empty()) {
		std::printf("%s: no events\n", label);
		return 1.0e9;
	}

	std::sort(samplesUs.begin(), samplesUs.end());
	double median = static_cast<double>(samplesUs[samplesUs.size() / 2U]) / 1000.0;
	double largest = static_cast<double>(samplesUs.back()) / 1000.0;
	std::printf("%s: median %.3f ms, largest %.3f ms over %zu events\n", label, median, largest, samplesUs.size());
	return median;
}


}
