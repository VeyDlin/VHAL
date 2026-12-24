#pragma once
// The WebSocket client runs over two of our stacks against the WebSocket route of HttpServer. The server stack has a SocketListenerPort, the
// HttpServer over it with the route, and the session pool. The client stack has a SocketPort under the WebSocketClient. The exchanges are the
// upgrade, text and binary messages both ways (one of 10 KB), a ping, and the close from each side. The clean run and the run with 1 % loss
// (OverStackWire.h) use this suite. Each exchange prints the simulated time it took.
#include "InterfaceTestSupport.h"
#include "OverStackWire.h"
#include "PairRunner.h"
#include "TcpInterfaceTestSupport.h"
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Protocols/Network/Http/HttpServer.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/SocketListenerPort.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Protocols/Network/WebSocket/WebSocketClient.h>
#include <Protocols/Network/WebSocket/WebSocketRoute.h>
#include <Protocols/Network/WebSocket/WebSocketServer.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/IAllocator.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>


using namespace InterfaceTest;


namespace {


inline constexpr uint16 webSocketPort = 80U;
inline constexpr std::size_t binaryBytes = 10240U;
inline constexpr std::size_t messageLimitBytes = 16384U;
inline constexpr uint8 sessionSlots = 1U;
inline constexpr uint32 heapBytes = 65536U;
inline constexpr uint32 maximumRounds = 500U;
inline constexpr uint32 drainRounds = 5000U;
inline constexpr uint32 closeTimeoutMs = 5000U;
inline constexpr uint32 writeTimeoutMs = 5000U;


inline constexpr auto BuildServerStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U).TcpListeners(2U).ArpPending(2U);
}


// The client's receive ring holds a whole 10 KB message. In a pair on one thread the client application reads only in its own calls, so a
// server write that is larger than the client's window would wait for its write time-out while nothing reads.
inline constexpr auto BuildClientStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U, 2048U, 16384U).ArpPending(2U);
}


using ServerStack = TcpIp::Interface<&BuildServerStack>;
using ClientStack = TcpIp::Interface<&BuildClientStack>;
using ServerRunner = PairRunner<ServerStack>;
using ClientRunner = PairRunner<ClientStack>;
using Listener = SocketListenerPort<ServerRunner, 2>;
using ClientPort = SocketPort<ClientRunner>;


// The session pool of the route. The route takes its storage from a named object, so the pool is a global.
WebSocketServer<sessionSlots, messageLimitBytes> chatServer;


using Routes = HttpRouteSet<+[]() {
	return KeepWebSocketHandshakeHeaders(HttpRouteBuilder().Get("/ws", &WebSocketUpgrade<chatServer>));
}>;


using Server = HttpServer<Routes, 2, 256, 256>;


// What the callbacks of the two ends recorded.
std::size_t serverOpens = 0U;
WebSocketSessionId openedSession;
std::string serverMessage;
bool serverMessageIsText = false;
uint16 serverCloseCode = 0U;
std::size_t serverCloses = 0U;
std::vector<std::string> clientTexts;
std::vector<uint8> clientBinary;
uint16 clientCloseCode = 0U;
bool clientClosed = false;


void OnServerOpen(WebSocketSessionId id, std::string_view protocol) {
	static_cast<void>(protocol);
	serverOpens++;
	openedSession = id;
}


// Collects one message and echoes it whole, as text or as binary, to the session that sent it.
void OnServerMessage(WebSocketSessionId id, std::span<const uint8> piece, bool text, bool first, bool last) {
	if (first) {
		serverMessage.clear();
		serverMessageIsText = text;
	}

	serverMessage.append(reinterpret_cast<const char *>(piece.data()), piece.size());
	if (!last) {
		return;
	}

	if (serverMessageIsText) {
		static_cast<void>(chatServer.SendText(id, serverMessage));
		return;
	}

	static_cast<void>(chatServer.SendBinary(id, std::span<const uint8>(reinterpret_cast<const uint8 *>(serverMessage.data()), serverMessage.size())));
}


void OnServerClose(WebSocketSessionId id, uint16 code) {
	static_cast<void>(id);
	serverCloses++;
	serverCloseCode = code;
}


void OnClientText(std::string_view text) {
	clientTexts.emplace_back(text);
}


void OnClientBinary(std::span<const uint8> data) {
	clientBinary.assign(data.begin(), data.end());
}


void OnClientClose(uint16 code, std::string_view reason) {
	static_cast<void>(reason);
	clientCloseCode = code;
	clientClosed = true;
}


// The step of the client side: the clock moves, the links release what they hold, and the client stack polls.
struct ClientSideStep {
	ClientStack& stack;
	OverStackWire& wire;


	void operator()() const {
		simulatedNowMs = simulatedNowMs + 1U;
		wire.PollLinks();
		stack.Poll();
	}
};


// The step of the server side: the clock moves, the stack polls, the HTTP server takes its turn, and the sessions take theirs.
struct ServerSideStep {
	ServerStack& stack;
	Server& app;


	void operator()() const {
		simulatedNowMs = simulatedNowMs + 1U;
		stack.Poll();
		app.Process();
		chatServer.Process();
	}
};


class WebSocketPair {
public:
	OverStackWire wire;
	ServerStack server;
	ClientStack client;
	ClientSideStep clientStep;
	ServerRunner serverRunner;
	Listener listener;
	Server httpServer;
	ServerSideStep serverStep;
	ClientRunner clientRunner;


	explicit WebSocketPair(bool lossy)
		: wire(lossy),
		  server(wire.ServerSide()),
		  client(wire.ClientSide()),
		  clientStep{ client, wire },
		  serverRunner(server, clientStep),
		  listener(serverRunner),
		  httpServer(listener),
		  serverStep{ server, httpServer },
		  clientRunner(client, serverStep) {
		simulatedNowMs = 1000U;
		serverOpens = 0U;
		serverCloses = 0U;
		serverMessage.clear();
		clientTexts.clear();
		clientBinary.clear();
		clientClosed = false;
		chatServer.onOpen = &OnServerOpen;
		chatServer.onMessage = &OnServerMessage;
		chatServer.onClose = &OnServerClose;
		// The default write time-out is 1 s. A 10 KB echo through the 2 KB send ring takes about 1 s, since the client's stack delays the ACK of
		// the short second segment of each window (RFC 1122 section 4.2.3.2 allows it), so the time-out is raised for this pair.
		chatServer.SetTimeouts(closeTimeoutMs, writeTimeoutMs);
		VHAL_CHECK_EQ(server.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
		VHAL_CHECK_EQ(client.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);
		SocketListenerAdapter::Parameters parameters;
		parameters.port = webSocketPort;
		parameters.backlog = 2U;
		VHAL_CHECK_EQ(listener.SetParameters(parameters), ResultStatus::ok);
	}


	// A session that the test left open holds the socket of this pair, so the session ends here, while that socket still exists. The route's
	// pool is global, and a session that outlived its pair would close a socket that is gone.
	~WebSocketPair() {
		for (uint32 round = 0U; round < drainRounds && !chatServer.HasFreeSession(); round++) {
			clientStep();
			serverStep();
		}
	}


	WebSocketPair(const WebSocketPair&) = delete;
	WebSocketPair& operator=(const WebSocketPair&) = delete;
};


std::span<const uint8> Pattern(std::size_t size) {
	static std::array<uint8, binaryBytes> pattern{};
	for (std::size_t index = 0U; index < binaryBytes; index++) {
		pattern[index] = static_cast<uint8>(index * 11U + 5U);
	}

	return std::span<const uint8>(pattern.data(), size);
}


// Polls the client until the condition holds, at most maximumRounds times. Each poll gives the server a turn through the pair.
template <typename Condition>
bool PollUntil(WebSocketClient& client, Condition condition) {
	for (uint32 round = 0U; round < maximumRounds; round++) {
		static_cast<void>(client.Poll(10U));
		if (condition()) {
			return true;
		}
	}

	return false;
}


// The client options of the tests: the simulated clock and the test random source.
WebSocketClient::ConnectOptions ClientOptions() {
	WebSocketClient::ConnectOptions options;
	options.randomSource = &TcpTestRandom;
	options.clockMs = &SimulatedNowMs;
	options.connectTimeoutMs = 5000U;
	options.handshakeTimeoutMs = 5000U;
	options.closeTimeoutMs = 2000U;
	options.writeTimeoutMs = 2000U;
	options.maxMessageSize = 65536U;
	return options;
}


void PrintExchange(const char *name, uint32 started) {
	std::printf("exchange %s: %u ms\n", name, static_cast<unsigned>(simulatedNowMs - started));
}


// The upgrade, a text message to the server and its echo, and a text from the server to the client.
void UpgradeAndTextBothWays(bool lossy) {
	WebSocketPair pair(lossy);
	ClientPort port(pair.clientRunner);
	VHAL_CHECK_EQ(port.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
	Memory::Heap<> heap(heapBytes);
	Memory::AllocatorOf<Memory::Heap<>> memory(heap);
	WebSocketClient ws(port, memory);
	ws.onText = &OnClientText;

	uint32 started = simulatedNowMs;
	VHAL_CHECK_EQ(ws.Connect("ws://192.168.1.10/ws", ClientOptions()), ResultStatus::ok);
	PrintExchange("WebSocket upgrade", started);
	VHAL_CHECK_EQ(serverOpens, 1U);
	VHAL_CHECK_EQ(ws.GetHandshakeStatus(), 101U);

	started = simulatedNowMs;
	VHAL_CHECK_EQ(ws.SendText("hello"), ResultStatus::ok);
	VHAL_CHECK(PollUntil(ws, []() -> bool {
		return clientTexts.size() == 1U;
	}));
	PrintExchange("WebSocket text echo", started);
	VHAL_CHECK(clientTexts.size() == 1U && clientTexts[0] == "hello");
	VHAL_CHECK(serverMessageIsText);

	static_cast<void>(chatServer.Broadcast("tick"));
	VHAL_CHECK(PollUntil(ws, []() -> bool {
		return clientTexts.size() == 2U;
	}));
	VHAL_CHECK(clientTexts[1] == "tick");
	VHAL_CHECK_EQ(ws.Close(1000U, "done"), ResultStatus::ok);
	VHAL_CHECK(PollUntil(ws, []() -> bool {
		return !chatServer.IsOpen(openedSession);
	}));
}


// A binary message of 10 KB goes to the server, and the server sends it back whole.
void BinaryOf10KbBothWays(bool lossy) {
	WebSocketPair pair(lossy);
	ClientPort port(pair.clientRunner);
	VHAL_CHECK_EQ(port.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
	Memory::Heap<> heap(heapBytes);
	Memory::AllocatorOf<Memory::Heap<>> memory(heap);
	WebSocketClient ws(port, memory);
	ws.onBinary = &OnClientBinary;
	VHAL_CHECK_EQ(ws.Connect("ws://192.168.1.10/ws", ClientOptions()), ResultStatus::ok);

	uint32 started = simulatedNowMs;
	VHAL_CHECK_EQ(ws.SendBinary(Pattern(binaryBytes)), ResultStatus::ok);
	VHAL_CHECK(PollUntil(ws, []() -> bool {
		return clientBinary.size() == binaryBytes;
	}));
	PrintExchange("WebSocket binary 10 KB echo", started);
	VHAL_CHECK(std::equal(clientBinary.begin(), clientBinary.end(), Pattern(binaryBytes).begin()));
	VHAL_CHECK(!serverMessageIsText);
	VHAL_CHECK_EQ(ws.Close(1000U, std::string_view()), ResultStatus::ok);
	VHAL_CHECK(PollUntil(ws, []() -> bool {
		return !chatServer.IsOpen(openedSession);
	}));
}


// A ping goes out, and the session still answers a text message after it.
void PingKeepsTheSessionOpen(bool lossy) {
	WebSocketPair pair(lossy);
	ClientPort port(pair.clientRunner);
	VHAL_CHECK_EQ(port.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
	Memory::Heap<> heap(heapBytes);
	Memory::AllocatorOf<Memory::Heap<>> memory(heap);
	WebSocketClient ws(port, memory);
	ws.onText = &OnClientText;
	VHAL_CHECK_EQ(ws.Connect("ws://192.168.1.10/ws", ClientOptions()), ResultStatus::ok);

	uint32 started = simulatedNowMs;
	std::array<uint8, 4> payload = { 'p', 'i', 'n', 'g' };
	VHAL_CHECK_EQ(ws.SendPing(payload), ResultStatus::ok);
	for (uint32 round = 0U; round < 20U; round++) {
		static_cast<void>(ws.Poll(10U));
	}

	VHAL_CHECK(ws.IsOpen());
	VHAL_CHECK(chatServer.IsOpen(openedSession));
	VHAL_CHECK_EQ(ws.SendText("after"), ResultStatus::ok);
	VHAL_CHECK(PollUntil(ws, []() -> bool {
		return clientTexts.size() == 1U;
	}));
	PrintExchange("WebSocket ping and text", started);
	VHAL_CHECK(clientTexts[0] == "after");
	VHAL_CHECK_EQ(ws.Close(1000U, std::string_view()), ResultStatus::ok);
	VHAL_CHECK(PollUntil(ws, []() -> bool {
		return !chatServer.IsOpen(openedSession);
	}));
}


// The client closes with 1000 and a reason: the server's onClose gets the code, and the client is closed.
void CloseFromTheClient(bool lossy) {
	WebSocketPair pair(lossy);
	ClientPort port(pair.clientRunner);
	VHAL_CHECK_EQ(port.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
	Memory::Heap<> heap(heapBytes);
	Memory::AllocatorOf<Memory::Heap<>> memory(heap);
	WebSocketClient ws(port, memory);
	VHAL_CHECK_EQ(ws.Connect("ws://192.168.1.10/ws", ClientOptions()), ResultStatus::ok);

	uint32 started = simulatedNowMs;
	VHAL_CHECK_EQ(ws.Close(1000U, "bye"), ResultStatus::ok);
	PrintExchange("WebSocket close from client", started);
	VHAL_CHECK(PollUntil(ws, []() -> bool {
		return serverCloses == 1U;
	}));
	VHAL_CHECK_EQ(serverCloseCode, 1000U);
	VHAL_CHECK(!ws.IsOpen());
	VHAL_CHECK(!chatServer.IsOpen(openedSession));
}


// The server closes with 1001: the client's onClose gets the code, and the client is closed.
void CloseFromTheServer(bool lossy) {
	WebSocketPair pair(lossy);
	ClientPort port(pair.clientRunner);
	VHAL_CHECK_EQ(port.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
	Memory::Heap<> heap(heapBytes);
	Memory::AllocatorOf<Memory::Heap<>> memory(heap);
	WebSocketClient ws(port, memory);
	ws.onClose = &OnClientClose;
	VHAL_CHECK_EQ(ws.Connect("ws://192.168.1.10/ws", ClientOptions()), ResultStatus::ok);

	uint32 started = simulatedNowMs;
	VHAL_CHECK_EQ(chatServer.Close(openedSession, 1001U), ResultStatus::ok);
	VHAL_CHECK(PollUntil(ws, []() -> bool {
		return clientClosed;
	}));
	PrintExchange("WebSocket close from server", started);
	VHAL_CHECK_EQ(clientCloseCode, 1001U);
	VHAL_CHECK(!ws.IsOpen());
}


inline int RunSuite(bool lossy) {
	UpgradeAndTextBothWays(lossy);
	BinaryOf10KbBothWays(lossy);
	PingKeepsTheSessionOpen(lossy);
	CloseFromTheClient(lossy);
	CloseFromTheServer(lossy);
	return VhalCheck::Finish(lossy ? "TestWebSocketOverStackLoss" : "TestWebSocketOverStack");
}


}
