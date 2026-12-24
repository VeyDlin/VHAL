#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/CooperativeRunner.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/IPinnedAllocator.h>
#include <Utilities/Memory/ManagedHeap.h>
#include <Utilities/Memory/PoolAllocator.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <vector>


// The rings of the TCP connections from an allocator (TcpBuffersFromAllocator, SetTcpAllocator). A connection takes two pinned blocks when it is
// claimed and gives them back when its slot is free. Each test ends with the allocator's live blocks counted: a block that is not given back, or
// given back twice, shows there. The allocator of most tests gives each block from malloc and frees it at once, so AddressSanitizer sees a pointer
// that is kept after its block's release.
using namespace InterfaceTest;


inline constexpr uint16 serverPort = 7000U;
inline constexpr Ipv4Address movedAddress(192, 168, 1, 2);


// A manager of 512 cells of 64 bytes for a ManagedHeap: a flag marks each used cell, and a block is a run of cells, aligned to a cell.
class CellArena {
private:
	static constexpr std::size_t cellSize = 64U;
	static constexpr std::size_t cellCount = 512U;

	alignas(cellSize) std::uint8_t storage[cellSize * cellCount] = {};
	std::array<bool, cellCount> used{};


public:
	void* Take(std::size_t size, std::size_t alignment) {
		if (alignment > cellSize || size == 0U || size > cellSize * cellCount) {
			return nullptr;
		}

		std::size_t cells = (size + cellSize - 1U) / cellSize;
		std::size_t run = 0U;
		for (std::size_t cell = 0U; cell < cellCount; cell++) {
			run = used[cell] ? 0U : run + 1U;
			if (run == cells) {
				std::size_t first = cell + 1U - cells;
				for (std::size_t mark = first; mark <= cell; mark++) {
					used[mark] = true;
				}

				return &storage[first * cellSize];
			}
		}

		return nullptr;
	}


	void Give(void* data, std::size_t size) {
		std::size_t first = static_cast<std::size_t>(static_cast<std::uint8_t*>(data) - storage) / cellSize;
		std::size_t cells = (size + cellSize - 1U) / cellSize;
		for (std::size_t mark = first; mark < first + cells; mark++) {
			used[mark] = false;
		}
	}
};


inline constexpr auto BuildMemoryClient() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U).TcpBuffersFromAllocator().Statistics();
}


inline constexpr auto BuildMemoryServer() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(2U).TcpListeners(1U).TcpBuffersFromAllocator().Statistics();
}


inline constexpr auto BuildMemoryOne() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U).TcpBuffersFromAllocator();
}


using MemoryClient = TcpIp::Interface<&BuildMemoryClient>;
using MemoryServer = TcpIp::Interface<&BuildMemoryServer>;
using MemoryOne = TcpIp::Interface<&BuildMemoryOne>;
using MemoryPortRunner = CooperativeRunner<MemoryClient>;


// Two interfaces on one simulated wire. The client a has addressA, and the server b has addressB and listens on serverPort. Each one has its own
// allocator, given before its first connection.
struct MemoryPair {
	SimulatedLink linkA;
	SimulatedLink linkB;
	CountingPinnedAllocator memoryA;
	CountingPinnedAllocator memoryB;
	MemoryClient a;
	MemoryServer b;
	TcpIp::TcpListener listener;


	MemoryPair() : linkA(macA), linkB(macB), memoryA(), memoryB(), a(linkA), b(linkB) {
		SimulatedLink::Connect(linkA, linkB);
		VHAL_CHECK_EQ(a.SetTcpAllocator(memoryA), ResultStatus::ok);
		VHAL_CHECK_EQ(b.SetTcpAllocator(memoryB), ResultStatus::ok);
		VHAL_CHECK_EQ(a.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
		VHAL_CHECK_EQ(b.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);
		Result<TcpIp::TcpListener> opened = b.ListenTcp(serverPort);
		VHAL_CHECK(opened.IsOk());
		listener = opened.Value();
	}
};


// One step of both interfaces: the client polls first, then the server, twice, so that a frame that one side answers is taken in the same step.
static void Round(MemoryPair& pair) {
	simulatedNowMs += 1U;
	pair.a.Poll();
	pair.b.Poll();
	pair.a.Poll();
	pair.b.Poll();
}


// The client connects to the listener and both sides poll until the handshake is done. The server's connection waits for AcceptTcp.
static void ConnectToListener(MemoryPair& pair, TcpIp::TcpSocket& client, const TcpIp::TcpSocketSettings& settings) {
	Result<TcpIp::TcpSocket> opened = pair.a.ConnectTcp(Endpoint{ addressB, serverPort }, settings);
	VHAL_CHECK(opened.IsOk());
	client = opened.Value();
	for (std::size_t round = 0U; round < 4U; round++) {
		Round(pair);
	}
}


static void ConnectToListener(MemoryPair& pair, TcpIp::TcpSocket& client) {
	ConnectToListener(pair, client, TcpIp::TcpSocketSettings{});
}


// The settings that the builder refuses without the option are refused with notSupported, and 0 keeps the builder's rings. The refused call takes
// no slot, so the connection after it still opens.
static void SizesNeedTheOptionWithoutIt() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocketSettings sendSized;
	sendSized.sendBytes = 1000U;
	Result<TcpIp::TcpSocket> refused = host.ConnectTcp(Endpoint{ addressB, peerPort }, sendSized);
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK_EQ(refused.Error(), ResultStatus::notSupported);
	TcpIp::TcpSocketSettings receiveSized;
	receiveSized.receiveBytes = 2048U;
	refused = host.ConnectTcp(Endpoint{ addressB, peerPort }, receiveSized);
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK_EQ(refused.Error(), ResultStatus::notSupported);
	VHAL_CHECK(host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{}).IsOk());

	SimulatedLink listenerLink(macB);
	TcpInterfaceOneListener listeners(listenerLink);
	TcpIp::TcpListenerSettings listenerSized;
	listenerSized.sendBytes = 1000U;
	Result<TcpIp::TcpListener> listening = listeners.ListenTcp(serverPort, listenerSized);
	VHAL_CHECK(listening.IsErr());
	VHAL_CHECK_EQ(listening.Error(), ResultStatus::notSupported);
	VHAL_CHECK(listeners.ListenTcp(serverPort, TcpIp::TcpListenerSettings{}).IsOk());
}


// The sizes are checked before anything is asked of the allocator: a size under 536 or over 65535 is refused with invalidParameter, and nothing is
// requested. A size that is accepted is the ring's size: the send ring takes the odd 1001 bytes that are asked for, and the blocks are asked with
// alignment 1, since the rings hold bytes and need no other alignment.
static void SizesComeFromTheSocketAndAreChecked() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	MemoryOne host(link);
	CountingPinnedAllocator memory;
	VHAL_CHECK_EQ(host.SetTcpAllocator(memory), ResultStatus::ok);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	TcpIp::TcpSocketSettings settings;
	settings.sendBytes = 535U;
	Result<TcpIp::TcpSocket> refused = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK_EQ(refused.Error(), ResultStatus::invalidParameter);
	settings.sendBytes = 65536U;
	refused = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
	VHAL_CHECK_EQ(refused.Error(), ResultStatus::invalidParameter);
	settings.sendBytes = 0U;
	settings.receiveBytes = 65536U;
	refused = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
	VHAL_CHECK_EQ(refused.Error(), ResultStatus::invalidParameter);
	settings.receiveBytes = 1U;
	refused = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
	VHAL_CHECK_EQ(refused.Error(), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(memory.requestedSizes.size(), 0U);

	settings.sendBytes = 1001U;
	settings.receiveBytes = 777U;
	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
	VHAL_CHECK(opened.IsOk());
	VHAL_CHECK_EQ(memory.requestedSizes.size(), 2U);
	VHAL_CHECK_EQ(memory.requestedSizes[0], 1001U);
	VHAL_CHECK_EQ(memory.requestedSizes[1], 777U);
	VHAL_CHECK_EQ(memory.requestedAlignments[0], 1U);
	VHAL_CHECK_EQ(memory.requestedAlignments[1], 1U);
	Result<TcpIp::TcpStatus> status = host.StatusOf(opened.Value());
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK_EQ(status.Value().writable, 1001U);
	VHAL_CHECK_EQ(host.CloseTcp(opened.Value()), ResultStatus::ok);
	VHAL_CHECK_EQ(memory.live.size(), 0U);

	settings.sendBytes = 536U;
	settings.receiveBytes = 65535U;
	opened = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
	VHAL_CHECK(opened.IsOk());
	VHAL_CHECK_EQ(memory.requestedSizes.size(), 4U);
	VHAL_CHECK_EQ(memory.requestedSizes[2], 536U);
	VHAL_CHECK_EQ(memory.requestedSizes[3], 65535U);
	status = host.StatusOf(opened.Value());
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK_EQ(status.Value().writable, 536U);
	VHAL_CHECK_EQ(host.CloseTcp(opened.Value()), ResultStatus::ok);
}


// Before SetTcpAllocator a connection and a listener are notReady, and they are not refused for their settings: the same calls work after it.
static void WithoutAnAllocatorConnectAndListenAreNotReady() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	SimulatedLink serverLink(macB);
	MemoryOne host(link);
	MemoryServer server(serverLink);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(server.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);

	Result<TcpIp::TcpSocket> refused = host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK_EQ(refused.Error(), ResultStatus::notReady);
	Result<TcpIp::TcpListener> listening = server.ListenTcp(serverPort);
	VHAL_CHECK(listening.IsErr());
	VHAL_CHECK_EQ(listening.Error(), ResultStatus::notReady);

	CountingPinnedAllocator memory;
	VHAL_CHECK_EQ(host.SetTcpAllocator(memory), ResultStatus::ok);
	VHAL_CHECK(host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{}).IsOk());
}


// A connection takes its two blocks together. With room for three, the second connection gets its send block, and its receive block is refused: the
// send block goes back in the same call. The connection gets outOfMemory, takes no slot, and the first connection's blocks are the only ones held.
static void OneBlockWithoutTheOtherGoesBack() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	MemoryClient host(link);
	CountingPinnedAllocator memory;
	memory.limit = 3U;
	VHAL_CHECK_EQ(host.SetTcpAllocator(memory), ResultStatus::ok);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	Result<TcpIp::TcpSocket> first = host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK_EQ(memory.live.size(), 2U);
	Result<TcpIp::TcpSocket> second = host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(second.IsErr());
	VHAL_CHECK_EQ(second.Error(), ResultStatus::outOfMemory);
	VHAL_CHECK_EQ(memory.requestedSizes.size(), 4U);
	VHAL_CHECK_EQ(memory.live.size(), 2U);
	VHAL_CHECK_EQ(memory.invalidReleases, 0U);

	VHAL_CHECK_EQ(host.CloseTcp(first.Value()), ResultStatus::ok);
	VHAL_CHECK_EQ(memory.live.size(), 0U);
	VHAL_CHECK(host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{}).IsOk());
	VHAL_CHECK_EQ(memory.live.size(), 2U);
}


// The allocator is set once for the blocks it gives. While a connection holds blocks of the first one, SetTcpAllocator is refused with busy. Once none
// is held, the second one takes over, and nothing is asked of the first one any more.
static void SetAllocatorIsRefusedWhileBlocksAreHeld() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	MemoryOne host(link);
	CountingPinnedAllocator first;
	CountingPinnedAllocator second;
	VHAL_CHECK_EQ(host.SetTcpAllocator(first), ResultStatus::ok);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(opened.IsOk());
	VHAL_CHECK_EQ(host.SetTcpAllocator(second), ResultStatus::busy);
	VHAL_CHECK_EQ(first.live.size(), 2U);

	VHAL_CHECK_EQ(host.CloseTcp(opened.Value()), ResultStatus::ok);
	VHAL_CHECK_EQ(first.live.size(), 0U);
	VHAL_CHECK_EQ(host.SetTcpAllocator(second), ResultStatus::ok);
	opened = host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(opened.IsOk());
	VHAL_CHECK_EQ(second.live.size(), 2U);
	VHAL_CHECK_EQ(first.requestedSizes.size(), 2U);
}


// The interface gives back what its connections hold when it is destroyed. The allocator outlives the interface, so the blocks are returned to it.
static void DestructionReturnsTheHeldBlocks() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	CountingPinnedAllocator memory;
	{
		MemoryOne host(link);
		VHAL_CHECK_EQ(host.SetTcpAllocator(memory), ResultStatus::ok);
		VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
		Result<TcpIp::TcpSocket> opened = host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
		VHAL_CHECK(opened.IsOk());
		VHAL_CHECK_EQ(memory.live.size(), 2U);
	}

	VHAL_CHECK_EQ(memory.live.size(), 0U);
	VHAL_CHECK_EQ(memory.invalidReleases, 0U);
}


// AbortTcp gives both blocks back in its call. The RST that it sends fails the server's connection, which nobody has accepted: nobody holds it, so its
// blocks go back in the server's next Poll.
static void AbortAndResetReturnTheBlocks() {
	simulatedNowMs = 1000U;
	MemoryPair pair;
	TcpIp::TcpSocket client;
	ConnectToListener(pair, client);
	VHAL_CHECK_EQ(pair.memoryA.live.size(), 2U);
	VHAL_CHECK_EQ(pair.memoryB.live.size(), 2U);

	VHAL_CHECK_EQ(pair.a.AbortTcp(client), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.memoryA.live.size(), 0U);
	Round(pair);
	VHAL_CHECK_EQ(pair.memoryB.live.size(), 0U);
	VHAL_CHECK_EQ(pair.memoryA.invalidReleases + pair.memoryB.invalidReleases, 0U);
}


// An accepted connection keeps its blocks while the application holds its handle, even after a RST has failed it, since the bytes it holds are still
// there. CloseTcp gives them back in the call.
static void HeldConnectionKeepsItsBlocksUntilItsHandleGoes() {
	simulatedNowMs = 1000U;
	MemoryPair pair;
	TcpIp::TcpSocket client;
	ConnectToListener(pair, client);
	Result<TcpIp::TcpSocket> accepted = pair.b.AcceptTcp(pair.listener);
	VHAL_CHECK(accepted.IsOk());
	TcpIp::TcpSocket server = accepted.Value();

	VHAL_CHECK_EQ(pair.a.AbortTcp(client), ResultStatus::ok);
	Round(pair);
	Result<TcpIp::TcpStatus> status = pair.b.StatusOf(server);
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK_EQ(status.Value().error, ResultStatus::connectionReset);
	VHAL_CHECK_EQ(pair.memoryB.live.size(), 2U);

	VHAL_CHECK_EQ(pair.b.CloseTcp(server), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.memoryB.live.size(), 0U);
	VHAL_CHECK_EQ(pair.memoryB.invalidReleases, 0U);
}


// A half-open connection that its peer never completes ends at the handshake time-out of the listener, and its blocks go back in that Poll. Before
// the time-out they are held.
static void HandshakeTimeOutReturnsWaitingBlocksInThePoll() {
	simulatedNowMs = 1000U;
	MemoryPair pair;
	Result<TcpIp::TcpSocket> opened = pair.a.ConnectTcp(Endpoint{ addressB, serverPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(opened.IsOk());
	pair.b.Poll();
	pair.a.Poll();
	pair.b.Poll();
	VHAL_CHECK_EQ(pair.memoryB.live.size(), 2U);

	simulatedNowMs += 9999U;
	pair.b.Poll();
	VHAL_CHECK_EQ(pair.memoryB.live.size(), 2U);
	simulatedNowMs += 1U;
	pair.b.Poll();
	VHAL_CHECK_EQ(pair.memoryB.live.size(), 0U);
	VHAL_CHECK_EQ(pair.memoryB.invalidReleases, 0U);
}


// The client closes first. When the server's ACK and FIN are in, the client's connection is in the TIME-WAIT table, and its blocks go back in that
// Poll. The server closes after the FIN, and its blocks go back at its last ACK.
static void TimeWaitAndLastAckReturnTheBlocks() {
	simulatedNowMs = 1000U;
	MemoryPair pair;
	TcpIp::TcpSocket client;
	ConnectToListener(pair, client);
	Result<TcpIp::TcpSocket> accepted = pair.b.AcceptTcp(pair.listener);
	VHAL_CHECK(accepted.IsOk());
	TcpIp::TcpSocket server = accepted.Value();

	VHAL_CHECK_EQ(pair.a.CloseTcp(client), ResultStatus::ok);
	Round(pair);
	VHAL_CHECK_EQ(pair.memoryA.live.size(), 0U);
	VHAL_CHECK_EQ(pair.memoryB.live.size(), 2U);

	std::array<uint8, 4> end{};
	Result<uint32> endOfStream = pair.b.ReceiveTcp(server, end);
	VHAL_CHECK(endOfStream.IsErr());
	VHAL_CHECK_EQ(endOfStream.Error(), ResultStatus::connectionClosed);
	VHAL_CHECK_EQ(pair.b.CloseTcp(server), ResultStatus::ok);
	Round(pair);
	VHAL_CHECK_EQ(pair.memoryB.live.size(), 0U);
	VHAL_CHECK_EQ(pair.memoryA.live.size(), 0U);
	VHAL_CHECK_EQ(pair.memoryA.invalidReleases + pair.memoryB.invalidReleases, 0U);
}


// CloseTcpListener resets the connections that nobody accepted, and their blocks go back in the call.
static void CloseListenerReturnsTheWaitingBlocks() {
	simulatedNowMs = 1000U;
	MemoryPair pair;
	TcpIp::TcpSocket first;
	ConnectToListener(pair, first);
	TcpIp::TcpSocket second;
	ConnectToListener(pair, second);
	VHAL_CHECK_EQ(pair.memoryB.live.size(), 4U);

	VHAL_CHECK_EQ(pair.b.CloseTcpListener(pair.listener), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.memoryB.live.size(), 0U);
	VHAL_CHECK_EQ(pair.memoryB.invalidReleases, 0U);
}


// An address change fails the waiting connections of the server, and their blocks go back in the call. A connection that the client holds keeps its
// blocks while its handle is held, and CloseTcp gives them back.
static void AddressChangeReturnsWaitingBlocksAndKeepsHeldOnes() {
	simulatedNowMs = 1000U;
	MemoryPair pair;
	TcpIp::TcpSocket client;
	ConnectToListener(pair, client);
	VHAL_CHECK_EQ(pair.memoryB.live.size(), 2U);
	VHAL_CHECK_EQ(pair.b.SetAddress(movedAddress, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.memoryB.live.size(), 0U);

	VHAL_CHECK_EQ(pair.a.SetAddress(Ipv4Address(192, 168, 1, 3), netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.memoryA.live.size(), 2U);
	VHAL_CHECK_EQ(pair.a.CloseTcp(client), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.memoryA.live.size(), 0U);
	VHAL_CHECK_EQ(pair.memoryA.invalidReleases + pair.memoryB.invalidReleases, 0U);
}


// A SYN that finds no memory is dropped in silence and counted in connectionsDropped, and the listener keeps no connection. The peer's retry, once
// the memory is back, opens the connection.
static void SynWithoutMemoryIsDropped() {
	simulatedNowMs = 1000U;
	MemoryPair pair;
	pair.memoryB.refusing = true;
	Result<TcpIp::TcpSocket> opened = pair.a.ConnectTcp(Endpoint{ addressB, serverPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(opened.IsOk());
	Round(pair);
	VHAL_CHECK_EQ(pair.b.GetTcpStatistics().connectionsDropped, 1U);
	VHAL_CHECK_EQ(pair.memoryB.live.size(), 0U);
	Result<TcpIp::TcpSocket> none = pair.b.AcceptTcp(pair.listener);
	VHAL_CHECK(none.IsErr());
	VHAL_CHECK_EQ(none.Error(), ResultStatus::timeout);

	pair.memoryB.refusing = false;
	simulatedNowMs += 2000U;
	Round(pair);
	VHAL_CHECK_EQ(pair.memoryB.live.size(), 2U);
	Result<TcpIp::TcpSocket> accepted = pair.b.AcceptTcp(pair.listener);
	VHAL_CHECK(accepted.IsOk());
}


// A listener's sizes are the rings of each connection it accepts, and odd sizes carry data on both sides: 3000 bytes go from the client, whose send ring
// is 1001 bytes, to the server, whose receive ring is 777 bytes.
static void ListenerSizesApplyToAcceptedConnections() {
	simulatedNowMs = 1000U;
	MemoryPair pair;
	TcpIp::TcpListenerSettings listenerSettings;
	listenerSettings.sendBytes = 777U;
	listenerSettings.receiveBytes = 1001U;
	VHAL_CHECK_EQ(pair.b.CloseTcpListener(pair.listener), ResultStatus::ok);
	TcpIp::TcpListenerSettings tooSmall;
	tooSmall.sendBytes = 535U;
	Result<TcpIp::TcpListener> refusedListener = pair.b.ListenTcp(serverPort, tooSmall);
	VHAL_CHECK(refusedListener.IsErr());
	VHAL_CHECK_EQ(refusedListener.Error(), ResultStatus::invalidParameter);
	Result<TcpIp::TcpListener> listening = pair.b.ListenTcp(serverPort, listenerSettings);
	VHAL_CHECK(listening.IsOk());

	TcpIp::TcpSocketSettings clientSettings;
	clientSettings.sendBytes = 1001U;
	clientSettings.receiveBytes = 541U;
	TcpIp::TcpSocket client;
	ConnectToListener(pair, client, clientSettings);
	Result<TcpIp::TcpSocket> accepted = pair.b.AcceptTcp(listening.Value());
	VHAL_CHECK(accepted.IsOk());
	TcpIp::TcpSocket server = accepted.Value();
	VHAL_CHECK_EQ(pair.memoryB.requestedSizes.size(), 2U);
	VHAL_CHECK_EQ(pair.memoryB.requestedSizes[0], 777U);
	VHAL_CHECK_EQ(pair.memoryB.requestedSizes[1], 1001U);
	Result<TcpIp::TcpStatus> status = pair.b.StatusOf(server);
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK_EQ(status.Value().writable, 777U);

	std::array<uint8, 3000U> payload{};
	for (std::size_t index = 0U; index < payload.size(); index++) {
		payload[index] = static_cast<uint8>(index * 11U + 5U);
	}

	std::array<uint8, 3000U> received{};
	std::size_t sent = 0U;
	std::size_t got = 0U;
	for (std::size_t round = 0U; round < 2000U && got < payload.size(); round++) {
		if (sent < payload.size()) {
			Result<uint32> accepting = pair.a.SendTcp(client, std::span<const uint8>(payload.data() + sent, payload.size() - sent));
			if (accepting.IsOk()) {
				sent += accepting.Value();
			}
		}

		Round(pair);
		std::array<uint8, 256U> chunk{};
		Result<uint32> reading = pair.b.ReceiveTcp(server, chunk);
		if (reading.IsOk()) {
			for (std::size_t index = 0U; index < reading.Value(); index++) {
				received[got + index] = chunk[index];
			}

			got += reading.Value();
		}
	}

	VHAL_CHECK_EQ(got, payload.size());
	VHAL_CHECK(received == payload);
	VHAL_CHECK_EQ(pair.memoryA.invalidReleases + pair.memoryB.invalidReleases, 0U);
}


// The three allocators of the library serve one connection each: a Memory::Heap, a PoolAllocator with pinned blocks, and a ManagedHeap over a manager
// of cells. Each one holds two blocks while the connection exists and has them back when it is closed. A size that a pool block cannot hold is
// refused with outOfMemory, and the pool keeps nothing.
static void HeapPoolAndManagedHeapServeTheConnections() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	MemoryOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	std::array<uint8, 16384U> buffer{};
	Memory::Heap<> heap(buffer.data(), buffer.size());
	Memory::PinnedAllocatorOf<Memory::Heap<>> heapView(heap);
	std::size_t usedBefore = heap.UsedBytes();
	VHAL_CHECK_EQ(host.SetTcpAllocator(heapView), ResultStatus::ok);
	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(opened.IsOk());
	VHAL_CHECK(heap.UsedBytes() > usedBefore);
	VHAL_CHECK_EQ(host.CloseTcp(opened.Value()), ResultStatus::ok);
	VHAL_CHECK_EQ(heap.UsedBytes(), usedBefore);
}


// The same test over a pool, with the pool's blocks of 2048 bytes: the connection that asks for more than a block is refused, and nothing is kept.
static void PoolBlocksServeTheConnectionsAndRefuseOversizedOnes() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	MemoryOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	Memory::PoolAllocator<2048U, 4U, true> pool;
	VHAL_CHECK_EQ(host.SetTcpAllocator(pool), ResultStatus::ok);
	TcpIp::TcpSocketSettings oversized;
	oversized.sendBytes = 2049U;
	Result<TcpIp::TcpSocket> refused = host.ConnectTcp(Endpoint{ addressB, peerPort }, oversized);
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK_EQ(refused.Error(), ResultStatus::outOfMemory);
	VHAL_CHECK_EQ(pool.AllocatedCount(), 0U);

	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(opened.IsOk());
	VHAL_CHECK_EQ(pool.AllocatedCount(), 2U);
	VHAL_CHECK_EQ(host.CloseTcp(opened.Value()), ResultStatus::ok);
	VHAL_CHECK_EQ(pool.AllocatedCount(), 0U);
}


// The managed heap over the cell manager: its blocks are the runs of cells that the manager gives.
static void ManagedHeapOverCellsServesTheConnections() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	MemoryOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	CellArena cells;
	Memory::ManagedHeap<CellArena, 8U> managed(cells);
	Memory::PinnedAllocatorOf<Memory::ManagedHeap<CellArena, 8U>> view(managed);
	VHAL_CHECK_EQ(host.SetTcpAllocator(view), ResultStatus::ok);
	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(opened.IsOk());
	VHAL_CHECK_EQ(managed.UsedBlocks(), 2U);
	VHAL_CHECK_EQ(host.CloseTcp(opened.Value()), ResultStatus::ok);
	VHAL_CHECK_EQ(managed.UsedBlocks(), 0U);
}


// SocketPort::Open reports a connection that the allocator cannot give as busy, the status of a stack without a free connection: the caller may try
// again. The port is left closed, and nothing is sent.
static void SocketPortReportsNoMemoryAsBusy() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	MemoryClient host(link);
	CountingPinnedAllocator memory;
	memory.refusing = true;
	VHAL_CHECK_EQ(host.SetTcpAllocator(memory), ResultStatus::ok);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	MemoryPortRunner runner(host);
	SocketPort<MemoryPortRunner> port(runner);
	VHAL_CHECK_EQ(port.Open("192.168.1.1", peerPort), ResultStatus::busy);
	VHAL_CHECK(!port.IsOpen());
	VHAL_CHECK_EQ(memory.live.size(), 0U);
	VHAL_CHECK_EQ(memory.requestedSizes.size(), 1U);
}


// A server with one listener serves 50 clients one after another. Each client closes first, so its connection goes to the TIME-WAIT table, and the
// server's connection ends at its last ACK. At the end both allocators have everything back.
static void FiftyClientsOneAfterAnother() {
	simulatedNowMs = 1000U;
	MemoryPair pair;
	for (std::size_t client = 0U; client < 50U; client++) {
		TcpIp::TcpSocket socket;
		ConnectToListener(pair, socket);
		Result<TcpIp::TcpSocket> accepted = pair.b.AcceptTcp(pair.listener);
		VHAL_CHECK(accepted.IsOk());
		TcpIp::TcpSocket server = accepted.Value();

		std::array<uint8, 1U> message{ static_cast<uint8>(client) };
		VHAL_CHECK(pair.a.SendTcp(socket, message).IsOk());
		Round(pair);
		std::array<uint8, 1U> reply{};
		Result<uint32> reading = pair.b.ReceiveTcp(server, reply);
		VHAL_CHECK(reading.IsOk());
		VHAL_CHECK_EQ(reply[0], message[0]);

		VHAL_CHECK_EQ(pair.a.CloseTcp(socket), ResultStatus::ok);
		Round(pair);
		Result<uint32> endOfStream = pair.b.ReceiveTcp(server, reply);
		VHAL_CHECK(endOfStream.IsErr());
		VHAL_CHECK_EQ(endOfStream.Error(), ResultStatus::connectionClosed);
		VHAL_CHECK_EQ(pair.b.CloseTcp(server), ResultStatus::ok);
		Round(pair);
		VHAL_CHECK_EQ(pair.memoryB.live.size(), 0U);
		VHAL_CHECK_EQ(pair.memoryA.live.size(), 0U);
	}

	VHAL_CHECK_EQ(pair.b.GetTcpStatistics().connectionsAccepted, 50U);
	VHAL_CHECK_EQ(pair.memoryA.invalidReleases + pair.memoryB.invalidReleases, 0U);
}


// The frames of one Poll are taken one after another, so a slot that a RST frees is free for the SYN that comes next in the same Poll. The client
// aborts an established connection, which queues its RST, and then connects again, which queues the SYN. The server's Poll takes both: the blocks
// of the freed slot go back before the SYN claims it, so the allocator holds exactly the two blocks of the new connection.
static void RstThenSynInOnePollKeepsTwoBlocks() {
	simulatedNowMs = 1000U;
	MemoryPair pair;
	TcpIp::TcpSocket first;
	ConnectToListener(pair, first);
	VHAL_CHECK_EQ(pair.memoryB.live.size(), 2U);

	VHAL_CHECK_EQ(pair.a.AbortTcp(first), ResultStatus::ok);
	Result<TcpIp::TcpSocket> second = pair.a.ConnectTcp(Endpoint{ addressB, serverPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(second.IsOk());
	pair.b.Poll();
	VHAL_CHECK_EQ(pair.memoryB.live.size(), 2U);
	VHAL_CHECK_EQ(pair.memoryB.invalidReleases, 0U);

	Round(pair);
	Result<TcpIp::TcpStatus> status = pair.a.StatusOf(second.Value());
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK(status.Value().state == TcpIp::TcpState::established);
	VHAL_CHECK_EQ(pair.memoryA.live.size(), 2U);
}


// The same batch a hundred times over, with room for one connection's blocks only. Each SYN is answered, since each RST frees the blocks of its
// slot before the SYN claims them: a leak in one batch would leave no room for the next one.
static void RstAndSynRepeatedWithRoomForOneConnection() {
	simulatedNowMs = 1000U;
	MemoryPair pair;
	pair.memoryB.limit = 2U;
	TcpIp::TcpSocket previous;
	ConnectToListener(pair, previous);
	for (std::size_t round = 0U; round < 100U; round++) {
		VHAL_CHECK_EQ(pair.a.AbortTcp(previous), ResultStatus::ok);
		Result<TcpIp::TcpSocket> next = pair.a.ConnectTcp(Endpoint{ addressB, serverPort }, TcpIp::TcpSocketSettings{});
		VHAL_CHECK(next.IsOk());
		pair.b.Poll();
		VHAL_CHECK_EQ(pair.memoryB.live.size(), 2U);
		Round(pair);
		Result<TcpIp::TcpStatus> status = pair.a.StatusOf(next.Value());
		VHAL_CHECK(status.IsOk());
		VHAL_CHECK(status.Value().state == TcpIp::TcpState::established);
		previous = next.Value();
	}

	VHAL_CHECK_EQ(pair.memoryB.refusals, 0U);
	VHAL_CHECK_EQ(pair.memoryB.invalidReleases, 0U);
}


// A connection of the server ends in the TIME-WAIT table in the Poll in which a SYN arrives after its last ACK. The server closes first, the client
// acknowledges the FIN in its own Poll, and then the client's SYN for a new connection is queued behind that ACK. The server's Poll takes the ACK,
// which moves its connection into the table and frees its slot, and then the SYN, which claims the same slot.
static void TimeWaitEntryThenSynInOnePoll() {
	simulatedNowMs = 1000U;
	MemoryPair pair;
	TcpIp::TcpSocket client;
	ConnectToListener(pair, client);
	Result<TcpIp::TcpSocket> accepted = pair.b.AcceptTcp(pair.listener);
	VHAL_CHECK(accepted.IsOk());
	TcpIp::TcpSocket server = accepted.Value();

	VHAL_CHECK_EQ(pair.b.CloseTcp(server), ResultStatus::ok);
	pair.a.Poll();
	Result<TcpIp::TcpSocket> next = pair.a.ConnectTcp(Endpoint{ addressB, serverPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(next.IsOk());
	pair.b.Poll();
	VHAL_CHECK_EQ(pair.memoryB.live.size(), 2U);
	VHAL_CHECK_EQ(pair.memoryB.invalidReleases, 0U);

	Round(pair);
	Result<TcpIp::TcpStatus> status = pair.a.StatusOf(next.Value());
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK(status.Value().state == TcpIp::TcpState::established);
	VHAL_CHECK_EQ(pair.memoryA.invalidReleases + pair.memoryB.invalidReleases, 0U);
}


int main() {
	RstThenSynInOnePollKeepsTwoBlocks();
	RstAndSynRepeatedWithRoomForOneConnection();
	TimeWaitEntryThenSynInOnePoll();
	SizesNeedTheOptionWithoutIt();
	SizesComeFromTheSocketAndAreChecked();
	WithoutAnAllocatorConnectAndListenAreNotReady();
	OneBlockWithoutTheOtherGoesBack();
	SetAllocatorIsRefusedWhileBlocksAreHeld();
	DestructionReturnsTheHeldBlocks();
	AbortAndResetReturnTheBlocks();
	HeldConnectionKeepsItsBlocksUntilItsHandleGoes();
	HandshakeTimeOutReturnsWaitingBlocksInThePoll();
	TimeWaitAndLastAckReturnTheBlocks();
	CloseListenerReturnsTheWaitingBlocks();
	AddressChangeReturnsWaitingBlocksAndKeepsHeldOnes();
	SynWithoutMemoryIsDropped();
	ListenerSizesApplyToAcceptedConnections();
	HeapPoolAndManagedHeapServeTheConnections();
	PoolBlocksServeTheConnectionsAndRefuseOversizedOnes();
	ManagedHeapOverCellsServesTheConnections();
	SocketPortReportsNoMemoryAsBusy();
	FiftyClientsOneAfterAnother();
	return VhalCheck::Finish("TestInterfaceTcpAllocator");
}
