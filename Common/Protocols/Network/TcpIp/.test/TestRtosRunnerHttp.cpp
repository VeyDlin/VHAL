#include "RtosRunnerSupport.h"
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/Http/HttpClient.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Protocols/Network/Http/HttpServer.h>
#include <Protocols/Network/TcpIp/RtosRunner.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/IAllocator.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <thread>


// HttpServer in one thread, on the listener of the server stack, with the loop of the runner's thread: Process(), then WaitForActivity() when the
// pass did nothing. Three HttpClients run in three threads, each over its own connection, and each makes two requests of /hello and one of
// /chunked on it. Every body is read whole and compared with what the route sends. Each request is longer than one read of the server, and the
// server's wait is longer than the client's time-out: a server thread that slept with a part of a request in the socket would fail the exchange.
// The threads record their results in atomics, and the test's own thread makes the checks.
using namespace RunnerTest;


namespace {


constexpr std::size_t clientCount = 3U;
constexpr uint32 ioTimeoutMs = 5000U;
constexpr uint32 heapBytes = 65536U;
constexpr int64 limitUs = 20000000;
// Longer than ioTimeoutMs, so that only activity wakes the server's thread in time.
constexpr uint32 serverWaitMs = 60000U;


std::span<const uint8> Bytes(std::string_view text) {
	return std::span<const uint8>(reinterpret_cast<const uint8 *>(text.data()), text.size());
}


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


using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder()
		.Get("/hello", &HelloHandler)
		.Get("/chunked", &ChunkedHandler);
}>;


using Server = HttpServer<Routes, 4, 256, 256>;


struct ServerThread {
	Server *server = nullptr;
	ServerRunner *runner = nullptr;
};


// The loop of the server's thread: the server takes what has come, and the thread waits for the next activity of the stack once nothing is left.
void RunServer(ServerThread *thread) {
	uint32 seen = 0U;
	for (;;) {
		if (!thread->server->Process()) {
			seen = thread->runner->WaitForActivity(seen, serverWaitMs);
		}
	}
}


struct Client {
	ClientPort *port = nullptr;
	std::atomic<bool> finished{ false };
	std::atomic<bool> matched{ false };
	std::atomic<uint32> exchanges{ 0U };
};


// The body of a response, read whole into a string. ok when the body was read to its end.
bool ReadWhole(HttpClient& client, std::string& body) {
	ResultStatus read = client.ReadBody([&body](std::span<const uint8> piece) -> ResultStatus {
		body.append(reinterpret_cast<const char *>(piece.data()), piece.size());
		return ResultStatus::ok;
	});
	return read == ResultStatus::ok;
}


// One request over the client, whose status and body are compared with the expected ones.
bool Exchange(HttpClient& client, const char *url, uint16 expectedStatus, const std::string& expectedBody, Client *state) {
	const std::array<HttpClient::Header, 3U> headers{ {
		{ "X-First", "01234567890123456789012345678901234567890123456789" },
		{ "X-Second", "01234567890123456789012345678901234567890123456789" },
		{ "X-Third", "01234567890123456789012345678901234567890123456789" },
	} };
	if (client.Send({ .url = url, .headers = headers }) != ResultStatus::ok) {
		return false;
	}

	std::string body;
	bool read = ReadWhole(client, body);
	bool same = read && client.GetStatusCode() == expectedStatus && body == expectedBody;
	if (same) {
		state->exchanges.fetch_add(1U);
	}

	return same;
}


void RunClient(Client *state) {
	Memory::Heap<> *heap = new Memory::Heap<>(heapBytes);
	Memory::AllocatorOf<Memory::Heap<>> memory(*heap);
	HttpClient client(*state->port, memory);

	bool ok = Exchange(client, "http://192.168.1.10:7000/hello", 200U, "hello", state);
	ok = ok && Exchange(client, "http://192.168.1.10:7000/hello", 200U, "hello", state);
	ok = ok && Exchange(client, "http://192.168.1.10:7000/chunked", 200U, "hello world", state);

	state->matched.store(ok);
	static_cast<void>(state->port->Close());
	state->finished.store(true);
}


void ThreeClientsOverOneHttpServer() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	pair->Start();

	ServerListener *listener = ListenOnServicePort(pair->serverRunner);
	Server *server = new Server(*listener);

	ServerThread *serverThread = new ServerThread();
	serverThread->server = server;
	serverThread->runner = &pair->serverRunner;
	std::thread(RunServer, serverThread).detach();

	std::array<Client *, clientCount> clients{};
	for (std::size_t index = 0U; index < clientCount; index++) {
		clients[index] = new Client();
		clients[index]->port = MakeClientPort(pair->clientRunner, ioTimeoutMs);
		std::thread(RunClient, clients[index]).detach();
	}

	int64 startUs = MicrosecondsNow();
	bool allFinished = false;
	while (!allFinished && MicrosecondsNow() - startUs < limitUs) {
		allFinished = true;
		for (std::size_t index = 0U; index < clientCount; index++) {
			allFinished = allFinished && clients[index]->finished.load();
		}

		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}

	VHAL_CHECK(allFinished);
	for (std::size_t index = 0U; index < clientCount; index++) {
		VHAL_CHECK(clients[index]->matched.load());
		VHAL_CHECK_EQ(clients[index]->exchanges.load(), 3U);
	}
}


}


int main() {
	ThreeClientsOverOneHttpServer();

	VhalCheck::ExitNow("TestRtosRunnerHttp");
}
