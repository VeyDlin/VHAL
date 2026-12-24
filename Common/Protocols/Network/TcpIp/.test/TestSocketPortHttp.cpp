#include "ScriptedPeerLink.h"
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/Http/HttpClient.h>
#include <Protocols/Network/TcpIp/CooperativeRunner.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/IAllocator.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>


// HttpClient over the socket port, with the scripted peer as the server: one GET, the response in three pieces, and the body read by ReadBody.
// The protocol code runs unchanged over our stack, which is the point of the port.
using namespace InterfaceTest;


namespace {


uint32 httpTickingNowMs = 0U;


uint32 HttpTickingNowMs() {
	httpTickingNowMs = httpTickingNowMs + 1U;
	return httpTickingNowMs;
}


inline constexpr auto BuildHttpStack() {
	return TcpIp::InterfaceBuilder().Clock<&HttpTickingNowMs>().Random<&TcpTestRandom>().Tcp(1U).ArpPending(2U);
}


using HttpStack = TcpIp::Interface<&BuildHttpStack>;
using HttpPort = SocketPort<CooperativeRunner<HttpStack>>;


// The request the peer received, and the response it sends in three pieces, after the request's blank line.
std::string receivedRequest;
constexpr std::string_view responseHead = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n";
constexpr std::string_view responseBlankLine = "\r\n";
constexpr std::string_view responseBody = "hello";


void AnswerSynAndServeRequest(ScriptedPeerLink& peer, const TcpIp::TcpSegment& seen) {
	if (seen.flags == tcpSyn) {
		peer.Reply(tcpSyn | tcpAck, {});
		return;
	}

	if (seen.data.empty()) {
		return;
	}

	receivedRequest.append(reinterpret_cast<const char *>(seen.data.data()), seen.data.size());
	if (receivedRequest.find("\r\n\r\n") == std::string::npos) {
		return;
	}

	peer.Reply(tcpAck | tcpPsh, std::span<const uint8>(reinterpret_cast<const uint8 *>(responseHead.data()), responseHead.size()));
	peer.Reply(tcpAck | tcpPsh, std::span<const uint8>(reinterpret_cast<const uint8 *>(responseBlankLine.data()), responseBlankLine.size()));
	peer.Reply(tcpAck | tcpPsh, std::span<const uint8>(reinterpret_cast<const uint8 *>(responseBody.data()), responseBody.size()));
}


}


// One GET over the port: the request line and the Host header are on the wire, the status and the body come back, and the body is 5 bytes.
static void GetOverThePortReadsTheBody() {
	httpTickingNowMs = 1000U;
	receivedRequest.clear();
	ScriptedPeerLink link(macA);
	HttpStack stack(link);
	VHAL_CHECK_EQ(stack.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	link.SetTcpRule(AnswerSynAndServeRequest);
	CooperativeRunner<HttpStack> runner(stack);
	HttpPort port(runner);
	VHAL_CHECK_EQ(port.SetParameters([]() {
		SocketAdapter::Parameters parameters;
		parameters.connectTimeoutMs = 5000U;
		return parameters;
	}()), ResultStatus::ok);

	Memory::Heap<> heap(65536);
	Memory::AllocatorOf<Memory::Heap<>> memory(heap);
	HttpClient client(port, memory);
	std::string url = "http://192.168.1.1/hello";
	HttpClient::Request request;
	request.url = url;
	VHAL_CHECK_EQ(client.Send(request), ResultStatus::ok);
	VHAL_CHECK_EQ(client.GetStatusCode(), 200U);

	std::string body;
	ResultStatus bodyStatus = client.ReadBody([&body](std::span<const uint8> piece) -> ResultStatus {
		body.append(reinterpret_cast<const char *>(piece.data()), piece.size());
		return ResultStatus::ok;
	});
	VHAL_CHECK_EQ(bodyStatus, ResultStatus::ok);
	VHAL_CHECK(body == "hello");
	VHAL_CHECK(receivedRequest.find("GET /hello HTTP/1.1\r\n") == 0U);
	VHAL_CHECK(receivedRequest.find("Host: 192.168.1.1\r\n") != std::string::npos);
}


int main() {
	GetOverThePortReadsTheBody();
	return VhalCheck::Finish("TestSocketPortHttp");
}
