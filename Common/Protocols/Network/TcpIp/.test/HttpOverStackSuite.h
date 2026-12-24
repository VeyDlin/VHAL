#pragma once
// The HTTP client and server run over two of our stacks on one wire: the server stack has a SocketListenerPort and the HttpServer over it, and the
// client stack has a SocketPort under each HttpClient. Each side's blocking call polls the other side (PairRunner.h), so the protocol code runs
// unchanged. The exchanges are those of TestHttpServer.cpp and TestSocketPortHttp.cpp. The clean run and the run with 1 % loss (OverStackWire.h)
// use this one suite. Each exchange prints the simulated time it took, for the check of stalls.
#include "InterfaceTestSupport.h"
#include "OverStackWire.h"
#include "PairRunner.h"
#include "TcpInterfaceTestSupport.h"
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/Http/HttpClient.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Protocols/Network/Http/HttpServer.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/SocketListenerPort.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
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


using namespace InterfaceTest;


namespace {


inline constexpr uint16 httpPort = 80U;
inline constexpr std::size_t uploadBytes = 20480U;
inline constexpr std::size_t partialUploadBytes = 1000U;
inline constexpr uint32 heapBytes = 65536U;


inline constexpr auto BuildServerStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U).TcpListeners(2U).Statistics().ArpPending(2U);
}


inline constexpr auto BuildClientStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U).ArpPending(2U);
}


using ServerStack = TcpIp::Interface<&BuildServerStack>;
using ClientStack = TcpIp::Interface<&BuildClientStack>;
using ServerRunner = PairRunner<ServerStack>;
using ClientRunner = PairRunner<ClientStack>;
using Listener = SocketListenerPort<ServerRunner, 2>;
using ClientPort = SocketPort<ClientRunner>;


std::span<const uint8> Bytes(std::string_view text) {
	return std::span<const uint8>(reinterpret_cast<const uint8 *>(text.data()), text.size());
}


// The pattern of the upload: byte i has the value (7 * i + 3) mod 256.
std::span<const uint8> UploadPayload() {
	static std::array<uint8, uploadBytes> payload{};
	static bool filled = false;
	if (!filled) {
		for (std::size_t index = 0U; index < uploadBytes; index++) {
			payload[index] = static_cast<uint8>(index * 7U + 3U);
		}

		filled = true;
	}

	return std::span<const uint8>(payload);
}


// The body that the server received in its last upload.
std::string uploaded;
uint32 uploadAnswers = 0U;


void HelloHandler(HttpExchange& exchange) {
	exchange.Respond(200U, "hello");
}


void ChunkedHandler(HttpExchange& exchange) {
	exchange.Begin(200U);
	exchange.StartChunked();
	exchange.WriteBody(Bytes("hello"));
	exchange.WriteBody(Bytes(" "));
	exchange.WriteBody(Bytes("world"));
	exchange.FinishBody();
}


void CollectUpload(std::span<const uint8> piece) {
	uploaded.append(reinterpret_cast<const char *>(piece.data()), piece.size());
}


// The answer waits for the whole body, so the server has every byte of the upload before it answers.
void UploadStep(HttpExchange& exchange) {
	uploadAnswers++;
	exchange.Respond(200U, "ok");
}


void UploadHandler(HttpExchange& exchange) {
	uploaded.clear();
	exchange.ReceiveBody(&CollectUpload);
	exchange.RespondLater(&UploadStep);
}


using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder()
		.Get("/hello", &HelloHandler)
		.Get("/chunked", &ChunkedHandler)
		.Post("/upload", &UploadHandler);
}>;


using Server = HttpServer<Routes, 2, 256, 256>;


// The step of the client side: the clock moves, the links release what they hold, and the client stack polls. The server's step follows.
struct ClientSideStep {
	ClientStack& stack;
	OverStackWire& wire;


	void operator()() const {
		simulatedNowMs = simulatedNowMs + 1U;
		wire.PollLinks();
		stack.Poll();
	}
};


// The step of the server side: the clock moves, the server stack polls, and the HTTP server takes its turn.
struct ServerSideStep {
	ServerStack& stack;
	Server& app;


	void operator()() const {
		simulatedNowMs = simulatedNowMs + 1U;
		stack.Poll();
		app.Process();
	}
};


// The two stacks, their runners, the listener of the server and the HTTP server over it. The addresses are the server's 192.168.1.10 and the
// client's 192.168.1.1.
class HttpPair {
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


	explicit HttpPair(bool lossy)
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
		VHAL_CHECK_EQ(server.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
		VHAL_CHECK_EQ(client.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);
		SocketListenerAdapter::Parameters parameters;
		parameters.port = httpPort;
		parameters.backlog = 2U;
		VHAL_CHECK_EQ(listener.SetParameters(parameters), ResultStatus::ok);
	}


	HttpPair(const HttpPair&) = delete;
	HttpPair& operator=(const HttpPair&) = delete;
};


struct Reply {
	uint16 status = 0U;
	std::string body;
};


// The client port set to its defaults, which the HttpClient connects with.
void PrepareClientPort(ClientPort& port) {
	VHAL_CHECK_EQ(port.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
}


// Reads the body of the response that the client has sent the request for, whole. The time that the exchange took on the simulated clock is printed.
Reply Finish(HttpClient& client, const char *name, uint32 started) {
	Reply reply;
	reply.status = client.GetStatusCode();
	ResultStatus read = client.ReadBody([&reply](std::span<const uint8> piece) -> ResultStatus {
		reply.body.append(reinterpret_cast<const char *>(piece.data()), piece.size());
		return ResultStatus::ok;
	});
	VHAL_CHECK_EQ(read, ResultStatus::ok);
	std::printf("exchange %s: %u ms\n", name, static_cast<unsigned>(simulatedNowMs - started));
	return reply;
}


// One request over client, with its body read whole.
Reply Fetch(HttpClient& client, const char *name, const HttpClient::Request& request) {
	uint32 started = simulatedNowMs;
	VHAL_CHECK_EQ(client.Send(request), ResultStatus::ok);
	return Finish(client, name, started);
}


bool SameBytes(const std::string& text, std::span<const uint8> bytes) {
	if (text.size() != bytes.size()) {
		return false;
	}

	return std::equal(text.begin(), text.end(), bytes.begin(), [](char left, uint8 right) -> bool {
		return static_cast<uint8>(left) == right;
	});
}


void GetReturnsTheBody(bool lossy) {
	HttpPair pair(lossy);
	ClientPort port(pair.clientRunner);
	PrepareClientPort(port);
	Memory::Heap<> heap(heapBytes);
	Memory::AllocatorOf<Memory::Heap<>> memory(heap);
	HttpClient client(port, memory);

	HttpClient::Request request;
	request.url = "http://192.168.1.10/hello";
	Reply reply = Fetch(client, "GET /hello", request);
	VHAL_CHECK_EQ(reply.status, 200U);
	VHAL_CHECK(reply.body == "hello");
	VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
	pair.listener.Deinitialization();
}


// A 20 KB body goes up in one request, and the server has every byte of it when it answers.
void PostBodyOf20KbIsReceivedWhole(bool lossy) {
	HttpPair pair(lossy);
	ClientPort port(pair.clientRunner);
	PrepareClientPort(port);
	Memory::Heap<> heap(heapBytes);
	Memory::AllocatorOf<Memory::Heap<>> memory(heap);
	HttpClient client(port, memory);

	HttpClient::Request request;
	request.method = HttpClient::Method::Post;
	request.url = "http://192.168.1.10/upload";
	request.body = UploadPayload();
	Reply reply = Fetch(client, "POST 20 KB", request);
	VHAL_CHECK_EQ(reply.status, 200U);
	VHAL_CHECK(reply.body == "ok");
	VHAL_CHECK_EQ(uploadAnswers, 1U);
	VHAL_CHECK(SameBytes(uploaded, UploadPayload()));
	VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
	pair.listener.Deinitialization();
}


// A chunked answer is read whole, its chunks joined.
void ChunkedAnswerIsReadWhole(bool lossy) {
	HttpPair pair(lossy);
	ClientPort port(pair.clientRunner);
	PrepareClientPort(port);
	Memory::Heap<> heap(heapBytes);
	Memory::AllocatorOf<Memory::Heap<>> memory(heap);
	HttpClient client(port, memory);

	HttpClient::Request request;
	request.url = "http://192.168.1.10/chunked";
	Reply reply = Fetch(client, "GET /chunked", request);
	VHAL_CHECK_EQ(reply.status, 200U);
	VHAL_CHECK(reply.body == "hello world");
	VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
	pair.listener.Deinitialization();
}


// Three requests over one HttpClient use one connection: the server accepts it once.
void KeepAliveServesRequestsOnOneConnection(bool lossy) {
	HttpPair pair(lossy);
	ClientPort port(pair.clientRunner);
	PrepareClientPort(port);
	Memory::Heap<> heap(heapBytes);
	Memory::AllocatorOf<Memory::Heap<>> memory(heap);
	HttpClient client(port, memory);

	HttpClient::Request request;
	request.url = "http://192.168.1.10/hello";
	uint32 acceptedBefore = pair.server.GetTcpStatistics().connectionsAccepted;
	for (uint32 index = 0U; index < 3U; index++) {
		Reply reply = Fetch(client, "GET /hello (keep-alive)", request);
		VHAL_CHECK_EQ(reply.status, 200U);
		VHAL_CHECK(reply.body == "hello");
	}

	VHAL_CHECK_EQ(pair.server.GetTcpStatistics().connectionsAccepted - acceptedBefore, 1U);
	VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
	pair.listener.Deinitialization();
}


// Two clients keep their connections open at once: both requests are sent, then both answers are read.
void TwoClientsAtOnceAreBothServed(bool lossy) {
	HttpPair pair(lossy);
	ClientPort firstPort(pair.clientRunner);
	ClientPort secondPort(pair.clientRunner);
	PrepareClientPort(firstPort);
	PrepareClientPort(secondPort);
	Memory::Heap<> heap(heapBytes);
	Memory::AllocatorOf<Memory::Heap<>> memory(heap);
	HttpClient first(firstPort, memory);
	HttpClient second(secondPort, memory);

	HttpClient::Request request;
	request.url = "http://192.168.1.10/hello";
	uint32 acceptedBefore = pair.server.GetTcpStatistics().connectionsAccepted;
	uint32 started = simulatedNowMs;
	VHAL_CHECK_EQ(first.Send(request), ResultStatus::ok);
	VHAL_CHECK_EQ(second.Send(request), ResultStatus::ok);
	Reply firstReply = Finish(first, "two clients, first answer", started);
	Reply secondReply = Finish(second, "two clients, second answer", started);
	VHAL_CHECK_EQ(firstReply.status, 200U);
	VHAL_CHECK_EQ(secondReply.status, 200U);
	VHAL_CHECK(firstReply.body == "hello");
	VHAL_CHECK(secondReply.body == "hello");
	VHAL_CHECK_EQ(pair.server.GetTcpStatistics().connectionsAccepted - acceptedBefore, 2U);
	VHAL_CHECK_EQ(firstPort.Close(), ResultStatus::ok);
	VHAL_CHECK_EQ(secondPort.Close(), ResultStatus::ok);
	pair.listener.Deinitialization();
}


// A client that sends the head and part of a 20 KB body, then closes, ends its connection. The server gives the slot back, and two clients
// that come after it are both served with the two slots of the server.
void ClientThatClosesInTheMiddleFreesItsSlot(bool lossy) {
	HttpPair pair(lossy);
	ClientPort abandoned(pair.clientRunner);
	PrepareClientPort(abandoned);
	VHAL_CHECK_EQ(abandoned.Open("192.168.1.10", httpPort), ResultStatus::ok);
	std::string head = "POST /upload HTTP/1.1\r\nHost: 192.168.1.10\r\nContent-Length: 20480\r\n\r\n";
	VHAL_CHECK_EQ(abandoned.WriteString(head.c_str()), ResultStatus::ok);
	std::span<const uint8> part = UploadPayload().first(partialUploadBytes);
	VHAL_CHECK_EQ(abandoned.WriteByteArray(part.data(), static_cast<uint32>(part.size())), ResultStatus::ok);
	VHAL_CHECK_EQ(abandoned.Close(), ResultStatus::ok);

	ClientPort firstPort(pair.clientRunner);
	ClientPort secondPort(pair.clientRunner);
	PrepareClientPort(firstPort);
	PrepareClientPort(secondPort);
	Memory::Heap<> heap(heapBytes);
	Memory::AllocatorOf<Memory::Heap<>> memory(heap);
	HttpClient first(firstPort, memory);
	HttpClient second(secondPort, memory);

	HttpClient::Request request;
	request.url = "http://192.168.1.10/hello";
	uint32 started = simulatedNowMs;
	VHAL_CHECK_EQ(first.Send(request), ResultStatus::ok);
	VHAL_CHECK_EQ(second.Send(request), ResultStatus::ok);
	Reply firstReply = Finish(first, "after the abandoned client, first", started);
	Reply secondReply = Finish(second, "after the abandoned client, second", started);
	VHAL_CHECK_EQ(firstReply.status, 200U);
	VHAL_CHECK_EQ(secondReply.status, 200U);
	VHAL_CHECK_EQ(firstPort.Close(), ResultStatus::ok);
	VHAL_CHECK_EQ(secondPort.Close(), ResultStatus::ok);
	pair.listener.Deinitialization();
}


inline int RunSuite(bool lossy) {
	GetReturnsTheBody(lossy);
	PostBodyOf20KbIsReceivedWhole(lossy);
	ChunkedAnswerIsReadWhole(lossy);
	KeepAliveServesRequestsOnOneConnection(lossy);
	TwoClientsAtOnceAreBothServed(lossy);
	ClientThatClosesInTheMiddleFreesItsSlot(lossy);
	return VhalCheck::Finish(lossy ? "TestHttpOverStackLoss" : "TestHttpOverStack");
}


}
