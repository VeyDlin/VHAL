#include <Protocols/Network/TcpIp/RtosRunner.h>
#include "ThreadedLink.h"
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/DnsClient.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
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
#include <mutex>
#include <optional>
#include <span>
#include <thread>


// The socket ports with real threads. Each stack has its own RtosRunner: a lock and a thread of its own that polls the stack, and the
// links are ThreadedLink, so the frames cross between the threads. The scenarios are: a listener thread and three worker threads that take, serve
// and close the pooled connections, for three client threads with a socket each; two threads that resolve two names through one DnsClient; one
// port read by one thread while another writes, both ways, with 200 KB; and a Close from another thread that ends a read and a write that wait.
// Every byte is checked. The thread sanitizer runs this program (sanitize-tcp.sh, and the copy in the log folder of the worktree).
using namespace std::chrono_literals;


namespace {


inline constexpr uint16 listenPort = 8080U;
inline constexpr uint32 clientCount = 3U;
inline constexpr uint32 roundsPerClient = 120U;
inline constexpr uint32 requestBytes = 32U;
inline constexpr uint32 nameRoundsPerThread = 200U;
inline constexpr std::size_t bulkBytes = 200U * 1024U;
inline constexpr std::size_t chunkBytes = 4096U;


inline constexpr MacAddress macServer{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x51 } };
inline constexpr MacAddress macClient{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x52 } };
inline constexpr MacAddress macResolver{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x53 } };
inline constexpr MacAddress macNames{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x54 } };
inline constexpr Ipv4Address addressServer(192, 168, 1, 10);
inline constexpr Ipv4Address addressClient(192, 168, 1, 1);
inline constexpr Ipv4Address addressNames(192, 168, 1, 53);
inline constexpr Ipv4Address netmask24(255, 255, 255, 0);
inline constexpr Ipv4Address noAddress{};


// The clock of the stacks: the real one, which is safe to read from any thread.
uint32 RealNowMs() {
	return static_cast<uint32>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}


uint32 XorShift(uint32& state) {
	if (state == 0U) {
		state = 1U;
	}

	state ^= state << 13U;
	state ^= state >> 17U;
	state ^= state << 5U;
	return state;
}


// Each stack has a generator of its own: a stack calls its generator only under its own lock.
uint32 RandomServer() {
	static uint32 state = 0x2545F491U;
	return XorShift(state);
}


uint32 RandomClient() {
	static uint32 state = 0x9E3779B9U;
	return XorShift(state);
}


uint32 RandomResolver() {
	static uint32 state = 0x7F4A7C15U;
	return XorShift(state);
}


inline constexpr auto BuildServerStack() {
	return TcpIp::InterfaceBuilder().Clock<&RealNowMs>().Random<&RandomServer>().Tcp(4U).TcpListeners(4U).ArpPending(2U);
}


inline constexpr auto BuildClientStack() {
	return TcpIp::InterfaceBuilder().Clock<&RealNowMs>().Random<&RandomClient>().Tcp(4U).ArpPending(2U);
}


inline constexpr auto BuildResolverStack() {
	return TcpIp::InterfaceBuilder().Clock<&RealNowMs>().Random<&RandomResolver>().Tcp(1U).Udp(4U).ArpPending(2U);
}


inline constexpr auto BuildNameStack() {
	return TcpIp::InterfaceBuilder().Clock<&RealNowMs>().Random<&RandomServer>().Udp(2U).ArpPending(2U);
}


using ServerStack = TcpIp::Interface<&BuildServerStack>;
using ClientStack = TcpIp::Interface<&BuildClientStack>;
using ResolverStack = TcpIp::Interface<&BuildResolverStack>;
using NameStack = TcpIp::Interface<&BuildNameStack>;
using ServerRunner = RtosRunner<ServerStack, 512U>;
using ClientRunner = RtosRunner<ClientStack, 512U>;
using ResolverRunner = RtosRunner<ResolverStack, 512U>;
using NameRunner = RtosRunner<NameStack, 512U>;
using Listener = SocketListenerPort<ServerRunner, 3U>;
using ClientPort = SocketPort<ClientRunner>;
using NameResolver = TcpIp::DnsClient<ResolverStack>;
using NamePort = SocketPort<ResolverRunner, NameResolver>;


// The bytes of a request: the client and the round are in the first two bytes, and the rest is a function of them, so a wrong byte shows.
uint8 RequestByte(uint32 client, uint32 round, uint32 index) {
	return static_cast<uint8>((client * 131U + round * 17U + index * 7U + 3U) & 0xFFU);
}


void FillRequest(std::array<uint8, requestBytes>& request, uint32 client, uint32 round) {
	uint32 roundByte = round & 0xFFU;
	for (uint32 index = 0U; index < requestBytes; index++) {
		request[index] = RequestByte(client, roundByte, index);
	}

	request[0] = static_cast<uint8>(client);
	request[1] = static_cast<uint8>(roundByte);
}


// The accepted connections, from the listener thread to the workers. A fixed queue behind a mutex.
class HandOff {
private:
	std::mutex guard;
	std::array<SocketAdapter *, 8U> slots{};
	std::size_t head = 0U;
	std::size_t count = 0U;


public:
	bool Push(SocketAdapter *connection) {
		std::lock_guard<std::mutex> lock(guard);
		if (count == slots.size()) {
			return false;
		}

		slots[(head + count) % slots.size()] = connection;
		count++;
		return true;
	}


	SocketAdapter *Pop() {
		std::lock_guard<std::mutex> lock(guard);
		if (count == 0U) {
			return nullptr;
		}

		SocketAdapter *connection = slots[head];
		head = (head + 1U) % slots.size();
		count--;
		return connection;
	}
};


void ListenLoop(Listener& listener, HandOff& handOff, std::atomic<bool>& stop, std::atomic<uint32>& accepted) {
	while (!stop.load()) {
		Result<SocketAdapter *> connection = listener.Accept();
		if (connection.IsOk()) {
			static_cast<void>(handOff.Push(connection.Value()));
			accepted++;
		} else if (connection.Error() == ResultStatus::busy) {
			std::this_thread::sleep_for(1ms);
		}
	}
}


void ServeLoop(HandOff& handOff, std::atomic<bool>& drained, std::atomic<uint32>& served, std::atomic<uint32>& failures) {
	for (;;) {
		SocketAdapter *connection = handOff.Pop();
		if (connection == nullptr) {
			if (drained.load()) {
				return;
			}

			std::this_thread::sleep_for(1ms);
			continue;
		}

		std::array<uint8, requestBytes> request{};
		ResultStatus read = connection->ReadExact(request.data(), requestBytes);
		std::array<uint8, requestBytes> expected{};
		FillRequest(expected, request[0], request[1]);
		if (read != ResultStatus::ok || request != expected) {
			failures++;
		}

		if (connection->WriteByteArray(request.data(), requestBytes) != ResultStatus::ok) {
			failures++;
		}

		static_cast<void>(connection->Close());
		served++;
	}
}


void ClientLoop(ClientPort& port, uint32 client, std::atomic<uint32>& completed, std::atomic<uint32>& failures) {
	for (uint32 round = 0U; round < roundsPerClient; round++) {
		std::array<uint8, requestBytes> request{};
		FillRequest(request, client, round);

		ResultStatus opened = ResultStatus::busy;
		while (opened == ResultStatus::busy) {
			opened = port.Open("192.168.1.10", listenPort);
			if (opened == ResultStatus::busy) {
				std::this_thread::sleep_for(1ms);
			}
		}

		if (opened != ResultStatus::ok || port.WriteByteArray(request.data(), requestBytes) != ResultStatus::ok) {
			failures++;
			return;
		}

		std::array<uint8, requestBytes> reply{};
		if (port.ReadExact(reply.data(), requestBytes) != ResultStatus::ok || reply != request) {
			failures++;
			return;
		}

		static_cast<void>(port.Close());
		completed++;
	}
}


// Answers one query of the test's name server. The name's first letter selects the address: a gives 10.1.1.1, b gives 10.1.1.2, and any other
// letter gives 10.1.1.9. The answer's name is a pointer to the question, and the question is copied as it came. Returns the bytes of the answer,
// or 0 for a query that is too short or has no question.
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


void NameLoop(NameRunner& runner, Result<TcpIp::UdpSocket> socket, std::atomic<bool>& stop) {
	std::array<uint8, 512U> query{};
	std::array<uint8, 512U> answer{};
	while (!stop.load()) {
		Result<TcpIp::UdpDatagram> received = runner.Call([&socket, &query](NameStack& stack) -> Result<TcpIp::UdpDatagram> {
			return stack.ReceiveFrom(socket.Value(), std::span<uint8>(query));
		});
		if (received.IsErr()) {
			std::this_thread::sleep_for(1ms);
			continue;
		}

		std::size_t length = BuildAnswer(std::span<const uint8>(query.data(), received.Value().size), answer);
		if (length > 0U) {
			Endpoint from = received.Value().from;
			static_cast<void>(runner.Call([&socket, &from, &answer, length](NameStack& stack) -> ResultStatus {
				return stack.SendTo(socket.Value(), from, std::span<const uint8>(answer.data(), length));
			}));
		}
	}
}


void ResolveLoop(NamePort& port, Ipv4Address expected, std::atomic<uint32>& completed, std::atomic<uint32>& failures) {
	for (uint32 round = 0U; round < nameRoundsPerThread; round++) {
		Result<Ipv4Address> answer = port.Resolve(expected == Ipv4Address(10, 1, 1, 1) ? "alpha.example" : "beta.example");
		if (answer.IsErr() || !(answer.Value() == expected)) {
			failures++;
			return;
		}

		completed++;
	}
}


// Reads size bytes of port into destination, in chunks, and ends with the status of the first failure.
void ReadAll(SocketAdapter& port, uint8 *destination, std::size_t size, ResultStatus& outcome) {
	std::size_t received = 0U;
	while (received < size) {
		std::size_t want = std::min(chunkBytes, size - received);
		Result<uint32> got = port.ReadByteArray(destination + received, static_cast<uint32>(want));
		if (got.IsErr()) {
			outcome = got.Error();
			return;
		}

		received = received + got.Value();
	}

	outcome = ResultStatus::ok;
}


void WriteAll(SocketAdapter& port, const uint8 *source, std::size_t size, ResultStatus& outcome) {
	outcome = port.WriteByteArray(source, static_cast<uint32>(size));
}


std::array<uint8, bulkBytes> sentByClient{};
std::array<uint8, bulkBytes> sentByServer{};
std::array<uint8, bulkBytes> receivedByClient{};
std::array<uint8, bulkBytes> receivedByServer{};


void FillBulk(std::array<uint8, bulkBytes>& bytes, uint32 seed) {
	for (std::size_t index = 0U; index < bytes.size(); index++) {
		bytes[index] = static_cast<uint8>((index * seed + (index >> 8U)) & 0xFFU);
	}
}


}


// A listener thread and three worker threads take, serve and close the pooled connections. Three client threads each make rounds of one
// connection: open, write, read the echo, close. Each request is checked on the server and each echo on the client.
static void PooledConnectionsServeManyRoundsAcrossThreads() {
	ThreadedLink& serverLink = *new ThreadedLink(macServer);
	ThreadedLink& clientLink = *new ThreadedLink(macClient);
	ThreadedLink::Connect(serverLink, clientLink);
	ServerStack& server = *new ServerStack(serverLink);
	ClientStack& client = *new ClientStack(clientLink);
	VHAL_CHECK_EQ(server.SetAddress(addressServer, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(client.SetAddress(addressClient, netmask24, noAddress), ResultStatus::ok);
	ServerRunner& serverRunner = *new ServerRunner(server);
	VHAL_CHECK_EQ(serverRunner.Start(), ResultStatus::ok);
	ClientRunner& clientRunner = *new ClientRunner(client);
	VHAL_CHECK_EQ(clientRunner.Start(), ResultStatus::ok);

	Listener listener(serverRunner);
	SocketListenerAdapter::Parameters listenParameters;
	listenParameters.port = listenPort;
	listenParameters.backlog = 4U;
	VHAL_CHECK_EQ(listener.SetParameters(listenParameters), ResultStatus::ok);
	listener.SetAcceptTimeout(5U);

	ClientPort first(clientRunner);
	ClientPort second(clientRunner);
	ClientPort third(clientRunner);
	ClientPort *ports[clientCount] = { &first, &second, &third };
	for (ClientPort *port : ports) {
		VHAL_CHECK_EQ(port->SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
	}

	HandOff handOff;
	std::atomic<bool> listenerStop{ false };
	std::atomic<bool> drained{ false };
	std::atomic<uint32> accepted{ 0U };
	std::atomic<uint32> served{ 0U };
	std::atomic<uint32> serverFailures{ 0U };
	std::atomic<uint32> completed{ 0U };
	std::atomic<uint32> clientFailures{ 0U };

	std::thread listenerThread([&]() {
		ListenLoop(listener, handOff, listenerStop, accepted);
	});
	std::thread workerOne([&]() {
		ServeLoop(handOff, drained, served, serverFailures);
	});
	std::thread workerTwo([&]() {
		ServeLoop(handOff, drained, served, serverFailures);
	});
	std::thread workerThree([&]() {
		ServeLoop(handOff, drained, served, serverFailures);
	});
	std::thread clientOne([&]() {
		ClientLoop(first, 0U, completed, clientFailures);
	});
	std::thread clientTwo([&]() {
		ClientLoop(second, 1U, completed, clientFailures);
	});
	std::thread clientThree([&]() {
		ClientLoop(third, 2U, completed, clientFailures);
	});

	clientOne.join();
	clientTwo.join();
	clientThree.join();
	listenerStop.store(true);
	listenerThread.join();
	drained.store(true);
	workerOne.join();
	workerTwo.join();
	workerThree.join();

	VHAL_CHECK_EQ(clientFailures.load(), 0U);
	VHAL_CHECK_EQ(serverFailures.load(), 0U);
	VHAL_CHECK_EQ(completed.load(), clientCount * roundsPerClient);
	VHAL_CHECK_EQ(accepted.load(), clientCount * roundsPerClient);
	VHAL_CHECK_EQ(served.load(), clientCount * roundsPerClient);
}


// Two threads resolve two names through one DnsClient, each through a port of its own. The name server thread answers from the second stack.
// Both threads get every answer, and the resolver never runs two names at once.
static void TwoNamesResolveThroughOneClientAcrossThreads() {
	ThreadedLink& resolverLink = *new ThreadedLink(macResolver);
	ThreadedLink& nameLink = *new ThreadedLink(macNames);
	ThreadedLink::Connect(resolverLink, nameLink);
	ResolverStack& resolverStack = *new ResolverStack(resolverLink);
	NameStack& nameStack = *new NameStack(nameLink);
	VHAL_CHECK_EQ(resolverStack.SetAddress(addressClient, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(nameStack.SetAddress(addressNames, netmask24, noAddress), ResultStatus::ok);
	ResolverRunner& resolverRunner = *new ResolverRunner(resolverStack);
	NameRunner& nameRunner = *new NameRunner(nameStack);
	VHAL_CHECK_EQ(resolverRunner.Start(), ResultStatus::ok);
	VHAL_CHECK_EQ(nameRunner.Start(), ResultStatus::ok);

	NameResolver resolver(resolverStack, RandomResolver);
	resolver.SetServers(addressNames, std::nullopt);
	Result<TcpIp::UdpSocket> nameSocket = nameRunner.Call([](NameStack& stack) -> Result<TcpIp::UdpSocket> {
		return stack.OpenUdp(53U, false);
	});
	VHAL_CHECK(nameSocket.IsOk());

	NamePort firstPort(resolverRunner, resolver);
	NamePort secondPort(resolverRunner, resolver);
	VHAL_CHECK_EQ(firstPort.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
	VHAL_CHECK_EQ(secondPort.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);

	std::atomic<bool> nameStop{ false };
	std::atomic<uint32> completed{ 0U };
	std::atomic<uint32> failures{ 0U };
	std::thread nameThread([&]() {
		NameLoop(nameRunner, nameSocket, nameStop);
	});
	std::thread firstThread([&]() {
		ResolveLoop(firstPort, Ipv4Address(10, 1, 1, 1), completed, failures);
	});
	std::thread secondThread([&]() {
		ResolveLoop(secondPort, Ipv4Address(10, 1, 1, 2), completed, failures);
	});

	firstThread.join();
	secondThread.join();
	nameStop.store(true);
	nameThread.join();

	VHAL_CHECK_EQ(failures.load(), 0U);
	VHAL_CHECK_EQ(completed.load(), 2U * nameRoundsPerThread);
}


// One port is read by one thread while another thread writes it, and the same on the other side of the connection: 200 KB each way, so the
// read and the write of a port share it at the same time.
static void OnePortReadsAndWritesFromTwoThreads() {
	FillBulk(sentByClient, 7U);
	FillBulk(sentByServer, 13U);
	ThreadedLink& serverLink = *new ThreadedLink(macServer);
	ThreadedLink& clientLink = *new ThreadedLink(macClient);
	ThreadedLink::Connect(serverLink, clientLink);
	ServerStack& server = *new ServerStack(serverLink);
	ClientStack& client = *new ClientStack(clientLink);
	VHAL_CHECK_EQ(server.SetAddress(addressServer, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(client.SetAddress(addressClient, netmask24, noAddress), ResultStatus::ok);
	ServerRunner& serverRunner = *new ServerRunner(server);
	VHAL_CHECK_EQ(serverRunner.Start(), ResultStatus::ok);
	ClientRunner& clientRunner = *new ClientRunner(client);
	VHAL_CHECK_EQ(clientRunner.Start(), ResultStatus::ok);

	Listener listener(serverRunner);
	SocketListenerAdapter::Parameters listenParameters;
	listenParameters.port = listenPort;
	listenParameters.backlog = 2U;
	VHAL_CHECK_EQ(listener.SetParameters(listenParameters), ResultStatus::ok);
	listener.SetAcceptTimeout(2000U);

	ClientPort clientPort(clientRunner);
	VHAL_CHECK_EQ(clientPort.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
	VHAL_CHECK_EQ(clientPort.Open("192.168.1.10", listenPort), ResultStatus::ok);
	Result<SocketAdapter *> accepted = listener.Accept();
	VHAL_CHECK(accepted.IsOk());
	SocketAdapter& serverPort = *accepted.Value();

	ResultStatus clientWrite = ResultStatus::notReady;
	ResultStatus clientRead = ResultStatus::notReady;
	ResultStatus serverWrite = ResultStatus::notReady;
	ResultStatus serverRead = ResultStatus::notReady;
	std::thread clientWriter([&]() {
		WriteAll(clientPort, sentByClient.data(), bulkBytes, clientWrite);
	});
	std::thread clientReader([&]() {
		ReadAll(clientPort, receivedByClient.data(), bulkBytes, clientRead);
	});
	std::thread serverWriter([&]() {
		WriteAll(serverPort, sentByServer.data(), bulkBytes, serverWrite);
	});
	std::thread serverReader([&]() {
		ReadAll(serverPort, receivedByServer.data(), bulkBytes, serverRead);
	});

	clientWriter.join();
	clientReader.join();
	serverWriter.join();
	serverReader.join();

	VHAL_CHECK_EQ(clientWrite, ResultStatus::ok);
	VHAL_CHECK_EQ(clientRead, ResultStatus::ok);
	VHAL_CHECK_EQ(serverWrite, ResultStatus::ok);
	VHAL_CHECK_EQ(serverRead, ResultStatus::ok);
	VHAL_CHECK(receivedByServer == sentByClient);
	VHAL_CHECK(receivedByClient == sentByServer);
}


// A read and a write that wait are ended by a Close from another thread: the read returns connectionClosed and the write returns writeError. The peer of
// the write does not read, so the write waits for room in the send ring until the Close.
static void CloseFromAnotherThreadEndsAWaitingReadAndWrite() {
	ThreadedLink& serverLink = *new ThreadedLink(macServer);
	ThreadedLink& clientLink = *new ThreadedLink(macClient);
	ThreadedLink::Connect(serverLink, clientLink);
	ServerStack& server = *new ServerStack(serverLink);
	ClientStack& client = *new ClientStack(clientLink);
	VHAL_CHECK_EQ(server.SetAddress(addressServer, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(client.SetAddress(addressClient, netmask24, noAddress), ResultStatus::ok);
	ServerRunner& serverRunner = *new ServerRunner(server);
	VHAL_CHECK_EQ(serverRunner.Start(), ResultStatus::ok);
	ClientRunner& clientRunner = *new ClientRunner(client);
	VHAL_CHECK_EQ(clientRunner.Start(), ResultStatus::ok);

	Listener listener(serverRunner);
	SocketListenerAdapter::Parameters listenParameters;
	listenParameters.port = listenPort;
	listenParameters.backlog = 2U;
	VHAL_CHECK_EQ(listener.SetParameters(listenParameters), ResultStatus::ok);
	listener.SetAcceptTimeout(2000U);

	ClientPort readPort(clientRunner);
	ClientPort writePort(clientRunner);
	VHAL_CHECK_EQ(readPort.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
	VHAL_CHECK_EQ(writePort.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
	readPort.SetIoTimeout(10000U);
	writePort.SetIoTimeout(10000U);
	VHAL_CHECK_EQ(readPort.Open("192.168.1.10", listenPort), ResultStatus::ok);
	VHAL_CHECK_EQ(writePort.Open("192.168.1.10", listenPort), ResultStatus::ok);
	Result<SocketAdapter *> first = listener.Accept();
	Result<SocketAdapter *> second = listener.Accept();
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK(second.IsOk());

	ResultStatus readOutcome = ResultStatus::ok;
	std::thread reader([&]() {
		std::array<uint8, 16U> buffer{};
		Result<uint32> got = readPort.ReadByteArray(buffer.data(), 16U);
		readOutcome = got.IsErr() ? got.Error() : ResultStatus::ok;
	});
	std::this_thread::sleep_for(50ms);
	VHAL_CHECK_EQ(readPort.Close(), ResultStatus::ok);
	reader.join();
	VHAL_CHECK_EQ(readOutcome, ResultStatus::connectionClosed);

	FillBulk(sentByClient, 5U);
	ResultStatus writeOutcome = ResultStatus::ok;
	std::thread writer([&]() {
		writeOutcome = writePort.WriteByteArray(sentByClient.data(), static_cast<uint32>(sentByClient.size()));
	});
	std::this_thread::sleep_for(100ms);
	VHAL_CHECK_EQ(writePort.Close(), ResultStatus::ok);
	writer.join();
	VHAL_CHECK_EQ(writeOutcome, ResultStatus::writeError);
}


int main() {
	PooledConnectionsServeManyRoundsAcrossThreads();
	TwoNamesResolveThroughOneClientAcrossThreads();
	OnePortReadsAndWritesFromTwoThreads();
	CloseFromAnotherThreadEndsAWaitingReadAndWrite();
	VhalCheck::ExitNow("TestSocketPortThreads");
}
