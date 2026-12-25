#pragma once
// The objects of the self-test: two stacks on one wire with a runner each, a third stack and runner for the gate cases, and the ports and
// listeners that the cases use. They live as long as the program, since a runner's thread never ends.
//
// The two stacks are the server at 192.168.1.10 and the client at 192.168.1.1. The server listens on the echo port, 7000, for the echo and
// transfer cases, and on port 80 for the HTTP server. The client's ports make every connection of the cases, one at a time or four at once.
#include "NetworkLoopLink.h"
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <NetworkLoopBoard.h>
#include <Protocols/Network/Http/HttpClient.h>
#include <Protocols/Network/TcpIp/DatagramPort.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/RtosRunner.h>
#include <Protocols/Network/TcpIp/SocketListenerPort.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/IAllocator.h>
#include <atomic>
#include <cstddef>


namespace NetworkLoop {


inline constexpr MacAddress macServer{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A } };
inline constexpr MacAddress macClient{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0B } };
inline constexpr MacAddress macGate{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0C } };
inline constexpr Ipv4Address addressServer(192, 168, 1, 10);
inline constexpr Ipv4Address addressClient(192, 168, 1, 1);
inline constexpr Ipv4Address netmask24(255, 255, 255, 0);
inline constexpr Ipv4Address noAddress{};
inline constexpr const char* serverHost = "192.168.1.10";
inline constexpr uint16 echoServicePort = 7000U;
inline constexpr uint16 httpServicePort = 80U;
inline constexpr uint16 datagramLocalPort = 5000U;
inline constexpr uint32 runnerWaiters = 8U;
// Four connections are the most that any case has at once, the four lanes of the four-connection case. The rings take a share of the internal
// RAM each, so the count is not higher.
inline constexpr std::size_t tcpConnections = 4U;
inline constexpr std::size_t tcpRingBytes = 1024U;
inline constexpr std::size_t datagramSockets = 1U;
inline constexpr uint32 pieceBytes = 256U;
inline constexpr std::size_t laneCount = 4U;
inline constexpr const char* serverRunnerName = "tcpip-server";
inline constexpr const char* clientRunnerName = "tcpip-client";
inline constexpr const char* gateRunnerName = "tcpip-gate";
inline constexpr const char* httpThreadName = "http-server";


inline constexpr auto BuildServerStack() {
	return TcpIp::InterfaceBuilder().Clock<&NetworkLoopBoard::NowMs>().Random<&NetworkLoopBoard::RandomWord>().Tcp(tcpConnections, tcpRingBytes, tcpRingBytes).TcpListeners(2U).ArpPending(2U);
}


inline constexpr auto BuildClientStack() {
	return TcpIp::InterfaceBuilder().Clock<&NetworkLoopBoard::NowMs>().Random<&NetworkLoopBoard::RandomWord>().Udp(datagramSockets).Tcp(tcpConnections, tcpRingBytes, tcpRingBytes).ArpPending(2U);
}


inline constexpr auto BuildGateStack() {
	return TcpIp::InterfaceBuilder().Clock<&NetworkLoopBoard::NowMs>().Random<&NetworkLoopBoard::RandomWord>();
}


using ServerStack = TcpIp::Interface<&BuildServerStack>;
using ClientStack = TcpIp::Interface<&BuildClientStack>;
using GateStack = TcpIp::Interface<&BuildGateStack>;


// A runner that counts the calls of the stack and the rounds of its thread, so that a case can report both.
template <typename InterfaceType>
class CountingRunner : public RtosRunner<InterfaceType, NetworkLoopBoard::runnerStackWords, runnerWaiters> {
	using Base = RtosRunner<InterfaceType, NetworkLoopBoard::runnerStackWords, runnerWaiters>;


private:
	std::atomic<uint32> calls{ 0U };
	std::atomic<uint32> rounds{ 0U };


public:
	explicit CountingRunner(InterfaceType& given) : Base(given) {
		this->SetWork(Callback::Function<void()>([this]() -> void {
			rounds.fetch_add(1U);
		}));
	}


	// Runs function with the stack held, as the base does, and counts the call.
	template <typename Function>
	auto Call(Function function) {
		calls.fetch_add(1U);
		return Base::Call(function);
	}


	uint32 CallCount() const {
		return calls.load();
	}


	uint32 RoundCount() const {
		return rounds.load();
	}
};


using ServerRunner = CountingRunner<ServerStack>;
using ClientRunner = CountingRunner<ClientStack>;
using GateRunner = RtosRunner<GateStack, NetworkLoopBoard::runnerStackWords, runnerWaiters>;
using ClientPort = SocketPort<ClientRunner>;
using EchoListener = SocketListenerPort<ServerRunner, 4U>;
using HttpListener = SocketListenerPort<ServerRunner, 2U>;
using DatagramClient = DatagramPort<ClientRunner>;


// One client connection of the four-lane case: its port, its buffers, the answer to its Open(), and whether its bytes came back as they went out.
class Lane {
public:
	explicit Lane(ClientRunner& runner) : port(runner) {
	}


	ClientPort port;
	uint8 writeBuffer[pieceBytes]{};
	uint8 readBuffer[pieceBytes]{};
	uint32 seed = 0U;
	std::atomic<ResultStatus> opened{ ResultStatus::noInit };
	std::atomic<bool> matched{ false };
};


// The objects of the self-test. The members are in the order of their use: the links, the stacks, the runners, then the ports and the listeners.
class Rig {
public:
	Link serverLink{ macServer };
	Link clientLink{ macClient };
	Link gateLink{ macGate };
	ServerStack serverStack{ serverLink };
	ClientStack clientStack{ clientLink };
	GateStack gateStack{ gateLink };
	ServerRunner serverRunner{ serverStack };
	ClientRunner clientRunner{ clientStack };
	GateRunner gateRunner{ gateStack };
	EchoListener echoListener{ serverRunner };
	HttpListener httpListener{ serverRunner };
	DatagramClient datagram{ clientRunner };
	ClientPort echoPort{ clientRunner };
	ClientPort httpPort{ clientRunner };
	ClientPort closePort{ clientRunner };
	Lane lanes[laneCount]{ Lane(clientRunner), Lane(clientRunner), Lane(clientRunner), Lane(clientRunner) };
	uint8 httpMemory[4096U]{};
	Memory::Heap<> heap{ httpMemory };
	Memory::AllocatorOf<Memory::Heap<>> memory{ heap };
	HttpClient client{ httpPort, memory };
};


inline Rig rig;


}
