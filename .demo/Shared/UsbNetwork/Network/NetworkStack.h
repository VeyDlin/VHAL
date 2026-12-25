#pragma once
#include <Board.h>
#include <OS/Thread.h>
#include <Protocols/Network/TcpIp/DhcpServer.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/RtosRunner.h>
#include <Protocols/Network/TcpIp/SocketListenerPort.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Protocols/Usb/Class/Cdc/NcmFunction.h>
#include <Protocols/Usb/Device/UsbDevice.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <span>


// The TCP/IP stack of the demo over the NCM function. The device's address is 192.168.7.1 on a /24, and the DHCP server leases from
// 192.168.7.100 on. The lease has no router and no DNS server, so the PC keeps the default route and the DNS of its own network: the
// device is a second network on the PC, not a gateway for it.
namespace DemoUsbNetwork {
	// The clock of the stack in milliseconds, and the random words of its TCP module.
	uint32 StackNowMs();
	uint32 StackRandomWord();


	// UDP for the DHCP server, TCP with the board's connections and rings each way, 4 TCP listeners (the HTTP server and the three stream
	// services) and the statistics of the stack for the status page.
	inline constexpr auto BuildStack() {
		return TcpIp::InterfaceBuilder()
			.Clock<&StackNowMs>()
			.Random<&StackRandomWord>()
			.Udp(1U)
			.DhcpServer()
			.Tcp(Board::TcpConnections, Board::TcpRingBytes, Board::TcpRingBytes)
			.TcpListeners(4U)
			.Statistics();
	}


	using Stack = TcpIp::Interface<&BuildStack>;
	// The runner's thread has the board's stack depth, in words; it is measured on the board.
	using Runner = RtosRunner<Stack, Board::RunnerStackWords>;
	using WebListener = SocketListenerPort<Runner, 2U>;
	using StreamListener = SocketListenerPort<Runner, 1U>;
	using DhcpServerType = TcpIp::DhcpServer<Stack, 4U>;
	using NetworkNcm = NcmFunction<Board::NcmInNtbBytes, Board::NcmOutNtbBytes, Board::NcmTxFrames, Board::NcmRxFrames>;


	// A thread of the demo and its name, for the status page, which reads its unused stack.
	struct ThreadEntry {
		const char* name;
		const OS::IThread* thread;
	};


	// The objects of the demo, owned by DemoUsbNetwork.cpp: the runner of the stack, the NCM function and the list of the threads.
	Runner& GetRunner();
	NetworkNcm& GetNetwork();
	std::span<const ThreadEntry> GetThreads();
}
