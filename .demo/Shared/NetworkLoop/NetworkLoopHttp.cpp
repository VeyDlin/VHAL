#include "NetworkLoopCases.h"
#include "NetworkLoopCommon.h"
#include "NetworkLoopJobs.h"
#include "NetworkLoopRig.h"
#include <NetworkLoopBoard.h>
#include <Protocols/Network/Http/HttpClient.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Protocols/Network/Http/HttpServer.h>
#include <span>
#include <string_view>


namespace NetworkLoop {
namespace {


constexpr uint32 httpRequests = 100U;
constexpr uint32 httpLimitMs = 120000U;
constexpr uint32 okStatus = 200U;
constexpr uint32 serverIdleMs = 5000U;
constexpr uint32 serverRequestMs = 5000U;
constexpr uint32 activityWaitMs = 100U;
constexpr std::string_view helloBody = "hello";
constexpr const char* httpCaseName = "http server and client, 100 requests";
constexpr std::size_t httpClientWorker = 0U;


// GET /hello answers 200 with the text "hello".
void Hello(HttpExchange& exchange) {
	exchange.Respond(200U, "hello");
}


using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder().Get("/hello", &Hello);
}>;


using HttpServerType = HttpServer<Routes, 2, 256, 128>;


// The server of the self-test. It is built on first use, which is the set-up, before any thread uses it.
HttpServerType& Server() {
	static HttpServerType server(rig.httpListener);
	return server;
}


// The counts of the client's job: the requests that came back as 200 with the body "hello", and the time of all of them.
struct HttpRun {
	uint32 answered = 0U;
	uint32 totalMs = 0U;
};


HttpRun httpRun;


// Sends the GET request of /hello, one after another, and checks each answer.
void HttpClientJob(void* argument) {
	HttpRun* run = static_cast<HttpRun*>(argument);
	uint32 started = NetworkLoopBoard::NowMs();
	for (uint32 request = 0U; request < httpRequests; request++) {
		HttpClient::Request httpRequest;
		httpRequest.url = "http://192.168.1.10/hello";
		if (rig.client.Send(httpRequest) != ResultStatus::ok) {
			continue;
		}

		uint32 length = 0U;
		bool same = true;
		ResultStatus read = rig.client.ReadBody([&length, &same](std::span<const uint8> piece) -> ResultStatus {
			for (uint8 byte : piece) {
				if (length >= helloBody.size() || byte != static_cast<uint8>(helloBody[length])) {
					same = false;
				}

				length++;
			}

			return ResultStatus::ok;
		});
		if (read == ResultStatus::ok && rig.client.GetStatusCode() == okStatus && same && length == helloBody.size()) {
			run->answered++;
		}
	}

	run->totalMs = NetworkLoopBoard::NowMs() - started;
}


}


void HttpServerThread::Execute() {
	uint32 seen = 0U;
	for (;;) {
		if (!Server().Process()) {
			seen = rig.serverRunner.WaitForActivity(seen, activityWaitMs);
		}
	}
}


void ConfigureHttpServer() {
	Server().SetTimeouts(serverIdleMs, serverRequestMs);
}


void RunHttpCase() {
	if (!PrepareClient(rig.httpPort)) {
		Fail(httpCaseName, "the client port did not start");
		return;
	}

	httpRun.answered = 0U;
	httpRun.totalMs = 0U;
	if (!StartJobOn(httpClientWorker, HttpClientJob, &httpRun)) {
		Fail(httpCaseName, "no free worker");
		return;
	}

	bool finished = WaitForJob(httpClientWorker, httpLimitMs);
	// The client keeps its connection for the next request. It is one of the connections of the client's stack, and the next round needs them all.
	static_cast<void>(rig.httpPort.Close());
	Out() << "  " << httpRun.answered << " of " << httpRequests << " answered 200 with hello, " << httpRun.totalMs << " ms in all" << Console::endl;
	if (!finished) {
		Fail(httpCaseName, "the client did not finish its requests");
		return;
	}

	if (httpRun.answered != httpRequests) {
		Fail(httpCaseName, "a request was not answered as expected");
		return;
	}

	Pass(httpCaseName);
}


}
