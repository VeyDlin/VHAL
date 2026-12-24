#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Handle.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/IPinnedAllocator.h>
#include <Utilities/Memory/ManagedHeap.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <vector>


// The rings of the TCP connections from allocators that the tests make: a Memory::Heap with movable blocks beside the rings and Defragment between
// any two calls, an allocator whose blocks lie at odd addresses between guard bytes, a Memory::ManagedHeap over a manager with a budget, and the
// exhaustion of the first and the second block for a client and a listener. The test of the interface's SetTcpAllocator, and of its destruction
// before the allocator, come last. Each connection of a pair is over the same simulated wire, and a pair is built on the stacks of its test.
using namespace InterfaceTest;


namespace {


constexpr uint16 serverPort = 7000U;
constexpr uint32 transferBytes = 3000U;
constexpr uint32 oddRingBytes = 1001U;
constexpr uint32 managedHeapBlocks = 8U;
constexpr std::size_t budgetCellBytes = 2048U;
constexpr std::size_t budgetCells = 4U;


inline constexpr auto BuildAllocatedClient() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(2U).TcpBuffersFromAllocator().ArpPending(2U);
}


inline constexpr auto BuildAllocatedServer() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(2U).TcpListeners(1U).TcpBuffersFromAllocator().ArpPending(2U);
}


inline constexpr auto BuildPlainClient() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(2U).ArpPending(2U);
}


inline constexpr auto BuildPlainServer() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(2U).TcpListeners(1U).ArpPending(2U);
}


using AllocatedClient = TcpIp::Interface<&BuildAllocatedClient>;
using AllocatedServer = TcpIp::Interface<&BuildAllocatedServer>;
using PlainClient = TcpIp::Interface<&BuildPlainClient>;
using PlainServer = TcpIp::Interface<&BuildPlainServer>;
using DefragHeap = Memory::Heap<Memory::IncrementalDefrag<8>>;


// The bytes that a transfer sends: each one is a function of its position, so a wrong byte or a shifted one shows.
uint8 StreamByte(uint32 index) {
	return static_cast<uint8>((index * 11U + 7U) & 0xFFU);
}


// An allocator whose blocks lie at odd addresses. The bytes before and after each block are guard bytes that the allocator fills and checks, so a
// ring that writes past its block, or before it, changes a guard. The guards are checked after each step of a transfer.
class GuardedAllocator : public Memory::IPinnedAllocator {
public:
	static constexpr std::size_t guardBytes = 16U;
	static constexpr uint8 guardValue = 0xA5U;


private:
	struct Block {
		uint8 *raw = nullptr;
		uint8 *data = nullptr;
		std::size_t size = 0U;
		std::size_t total = 0U;
	};


	std::vector<Block> live;
	std::size_t invalidReleases = 0U;


public:
	~GuardedAllocator() {
		for (const Block& block : live) {
			std::free(block.raw);
		}
	}


	void* AllocatePinned(std::size_t size, std::size_t alignment) override {
		if (size == 0U || alignment != 1U) {
			return nullptr;
		}

		Block block;
		block.size = size;
		block.total = guardBytes + 1U + size + guardBytes;
		block.raw = static_cast<uint8 *>(std::malloc(block.total));
		if (block.raw == nullptr) {
			return nullptr;
		}

		block.data = block.raw + guardBytes + 1U;
		for (std::size_t index = 0U; index < block.total; index++) {
			if (index < guardBytes + 1U || index >= guardBytes + 1U + size) {
				block.raw[index] = guardValue;
			}
		}

		live.push_back(block);
		return block.data;
	}


	void ReleasePinned(void* data) override {
		for (std::size_t index = 0U; index < live.size(); index++) {
			if (live[index].data == data) {
				CheckGuardsOf(live[index]);
				std::free(live[index].raw);
				live[index] = live.back();
				live.pop_back();
				return;
			}
		}

		if (data != nullptr) {
			invalidReleases++;
		}
	}


	// Every live block is at an odd address, and both of its guards are intact.
	void CheckGuards() const {
		for (const Block& block : live) {
			VHAL_CHECK((reinterpret_cast<std::uintptr_t>(block.data) & 1U) == 1U);
			CheckGuardsOf(block);
		}

		VHAL_CHECK_EQ(invalidReleases, 0U);
	}


	std::size_t LiveBlocks() const {
		return live.size();
	}


private:
	static void CheckGuardsOf(const Block& block) {
		bool intact = true;
		for (std::size_t index = 0U; index < block.total; index++) {
			if (index < guardBytes + 1U || index >= guardBytes + 1U + block.size) {
				intact = intact && block.raw[index] == guardValue;
			}
		}

		VHAL_CHECK(intact);
	}
};


// A manager of four cells of 2048 bytes for a ManagedHeap. The budget limits the cells in use at once, so a test can make the manager refuse the
// first block (budget 0), the second (budget 1, one block of a connection), and then give room again.
class BudgetManager {
private:
	alignas(16) std::array<uint8, budgetCellBytes * budgetCells> storage{};
	std::array<bool, budgetCells> used{};
	std::size_t budget = budgetCells;
	std::size_t inUse = 0U;


public:
	void SetBudget(std::size_t cells) {
		budget = cells;
	}


	std::size_t InUse() const {
		return inUse;
	}


	void* Take(std::size_t size, std::size_t alignment) {
		if (size == 0U || size > budgetCellBytes || alignment > 16U || inUse >= budget) {
			return nullptr;
		}

		for (std::size_t index = 0U; index < budgetCells; index++) {
			if (!used[index]) {
				used[index] = true;
				inUse++;
				return storage.data() + index * budgetCellBytes;
			}
		}

		return nullptr;
	}


	void Give(void* data, std::size_t size) {
		static_cast<void>(size);
		uint8 *bytes = static_cast<uint8 *>(data);
		if (bytes < storage.data() || bytes >= storage.data() + storage.size()) {
			return;
		}

		std::size_t index = static_cast<std::size_t>(bytes - storage.data()) / budgetCellBytes;
		if (used[index]) {
			used[index] = false;
			inUse--;
		}
	}
};


using BudgetHeap = Memory::ManagedHeap<BudgetManager, managedHeapBlocks>;


// Two stacks on one simulated wire, the client with addressA and the server with addressB. The stacks are built by the test's types, and the
// allocators are set by the test before the first connection.
template <typename ClientType, typename ServerType>
struct PairOf {
	SimulatedLink linkA;
	SimulatedLink linkB;
	ClientType a;
	ServerType b;


	PairOf() : linkA(macA), linkB(macB), a(linkA), b(linkB) {
		SimulatedLink::Connect(linkA, linkB);
		VHAL_CHECK_EQ(a.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
		VHAL_CHECK_EQ(b.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);
	}


	// One step of time: both stacks are polled, the client first.
	void Round() {
		simulatedNowMs += 1U;
		a.Poll();
		b.Poll();
	}
};


template <typename ServerType>
TcpIp::TcpListener ListenOn(ServerType& server, uint32 ringBytes) {
	TcpIp::TcpListenerSettings settings;
	settings.sendBytes = ringBytes;
	settings.receiveBytes = ringBytes;
	Result<TcpIp::TcpListener> opened = server.ListenTcp(serverPort, settings);
	VHAL_CHECK(opened.IsOk());
	return opened.Value();
}


// A client connection to the server, with rings of ringBytes (0 keeps the builder's rings). The handshake is not waited for.
template <typename PairType>
Result<TcpIp::TcpSocket> ConnectFrom(PairType& pair, uint32 ringBytes) {
	TcpIp::TcpSocketSettings settings;
	settings.connectTimeoutMs = 3000U;
	settings.sendBytes = ringBytes;
	settings.receiveBytes = ringBytes;
	return pair.a.ConnectTcp(Endpoint{ addressB, serverPort }, settings);
}


// The client connects, and the server accepts the connection within a few steps. The accepted socket is returned.
template <typename PairType>
TcpIp::TcpSocket ConnectAndAccept(PairType& pair, TcpIp::TcpListener listener, uint32 ringBytes, TcpIp::TcpSocket& client) {
	Result<TcpIp::TcpSocket> opened = ConnectFrom(pair, ringBytes);
	VHAL_CHECK(opened.IsOk());
	client = opened.Value();
	for (uint32 round = 0U; round < 40U; round++) {
		pair.Round();
		Result<TcpIp::TcpSocket> accepted = pair.b.AcceptTcp(listener);
		if (accepted.IsOk()) {
			return accepted.Value();
		}

		VHAL_CHECK(accepted.Error() == ResultStatus::timeout);
	}

	VHAL_CHECK(false);
	return TcpIp::TcpSocket{};
}


// True when the client connection is established within rounds steps. Its status is read at each step.
template <typename PairType>
bool Establishes(PairType& pair, TcpIp::TcpSocket client, uint32 rounds) {
	for (uint32 round = 0U; round < rounds; round++) {
		pair.Round();
		Result<TcpIp::TcpStatus> status = pair.a.StatusOf(client);
		VHAL_CHECK(status.IsOk());
		if (status.Value().state == TcpIp::TcpState::established) {
			return true;
		}
	}

	return false;
}


// A transfer from the client to the server, of transferBytes bytes in pieces of 700. Maintenance runs before each call of the two stacks, and the
// bytes that the server reads must be the bytes that the client sent, in order.
template <typename PairType, typename Maintenance>
void Transfer(PairType& pair, TcpIp::TcpSocket client, TcpIp::TcpSocket accepted, Maintenance maintenance) {
	std::array<uint8, transferBytes> sent{};
	for (uint32 index = 0U; index < transferBytes; index++) {
		sent[index] = StreamByte(index);
	}

	std::array<uint8, transferBytes> got{};
	uint32 written = 0U;
	uint32 read = 0U;
	for (uint32 step = 0U; step < 20000U && read < transferBytes; step++) {
		if (written < transferBytes) {
			uint32 chunk = transferBytes - written;
			if (chunk > 700U) {
				chunk = 700U;
			}

			maintenance();
			Result<uint32> sentNow = pair.a.SendTcp(client, std::span<const uint8>(sent.data() + written, chunk));
			if (sentNow.IsOk()) {
				written = written + sentNow.Value();
			} else {
				VHAL_CHECK(sentNow.Error() == ResultStatus::busy);
			}
		}

		maintenance();
		pair.Round();
		maintenance();
		Result<uint32> received = pair.b.ReceiveTcp(accepted, std::span<uint8>(got.data() + read, transferBytes - read));
		if (received.IsOk()) {
			read = read + received.Value();
		} else {
			VHAL_CHECK(received.Error() == ResultStatus::timeout);
		}
	}

	VHAL_CHECK_EQ(read, transferBytes);
	bool same = read == transferBytes;
	for (uint32 index = 0U; index < read && same; index++) {
		same = got[index] == sent[index];
	}
	VHAL_CHECK(same);
}


// The movable blocks of the heap, with a hole in front of the last one, so that Defragment moves it. Their bytes are checked at each call.
struct Movables {
	std::array<Memory::Handle, 3> blocks{};
	std::array<uint8 *, 3> addresses{};
	std::size_t moves = 0U;


	void Fill(DefragHeap& heap) {
		blocks[0] = heap.Allocate(600U);
		blocks[1] = heap.Allocate(400U);
		blocks[2] = heap.Allocate(900U);
		heap.Deallocate(blocks[1]);
		for (std::size_t block = 0U; block < blocks.size(); block++) {
			if (block == 1U) {
				continue;
			}

			addresses[block] = static_cast<uint8 *>(blocks[block].Data());
			Pattern(block);
		}
	}


	void Pattern(std::size_t block) {
		uint8 *bytes = static_cast<uint8 *>(blocks[block].Data());
		std::size_t size = block == 0U ? 600U : 900U;
		for (std::size_t index = 0U; index < size; index++) {
			bytes[index] = static_cast<uint8>(block * 100U + index);
		}
	}


	void Check() {
		for (std::size_t block = 0U; block < blocks.size(); block++) {
			if (block == 1U) {
				continue;
			}

			uint8 *bytes = static_cast<uint8 *>(blocks[block].Data());
			std::size_t size = block == 0U ? 600U : 900U;
			bool intact = true;
			for (std::size_t index = 0U; index < size && intact; index++) {
				intact = bytes[index] == static_cast<uint8>(block * 100U + index);
			}
			VHAL_CHECK(intact);
			if (bytes != addresses[block]) {
				moves++;
				addresses[block] = bytes;
			}
		}
	}


	void Release(DefragHeap& heap) {
		heap.Deallocate(blocks[0]);
		heap.Deallocate(blocks[2]);
	}
};


// The rings come from a Memory::Heap, and the movable blocks beside them are moved by Defragment before each call of the transfer, in both
// directions of the stacks. The rings are pinned and stay where they are; the movable blocks move and keep their bytes.
static void HeapRingsSurviveDefragmentBetweenEveryCall() {
	alignas(8) std::array<uint8, 16384> clientBuffer{};
	alignas(8) std::array<uint8, 16384> serverBuffer{};
	DefragHeap clientHeap(clientBuffer.data(), clientBuffer.size());
	DefragHeap serverHeap(serverBuffer.data(), serverBuffer.size());
	Memory::PinnedAllocatorOf<DefragHeap> clientMemory(clientHeap);
	Memory::PinnedAllocatorOf<DefragHeap> serverMemory(serverHeap);
	Movables clientMovables;
	Movables serverMovables;
	clientMovables.Fill(clientHeap);
	serverMovables.Fill(serverHeap);

	PairOf<AllocatedClient, AllocatedServer> pair;
	VHAL_CHECK_EQ(pair.a.SetTcpAllocator(clientMemory), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.b.SetTcpAllocator(serverMemory), ResultStatus::ok);
	TcpIp::TcpListener listener = ListenOn(pair.b, 0U);
	TcpIp::TcpSocket client{};
	TcpIp::TcpSocket accepted = ConnectAndAccept(pair, listener, 0U, client);

	Transfer(pair, client, accepted, [&clientHeap, &serverHeap, &clientMovables, &serverMovables]() {
		clientHeap.Defragment();
		serverHeap.Defragment();
		clientMovables.Check();
		serverMovables.Check();
	});

	VHAL_CHECK(clientMovables.moves > 0U);
	VHAL_CHECK(serverMovables.moves > 0U);
	VHAL_CHECK_EQ(pair.a.AbortTcp(client), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.b.AbortTcp(accepted), ResultStatus::ok);
	clientMovables.Release(clientHeap);
	serverMovables.Release(serverHeap);
}


// The rings come from blocks at odd addresses with guard bytes, and their size is odd, 1001 bytes. The guards are checked after each step, and the
// transfer wraps the rings more than once, so every byte of a block is written.
static void OddAddressBlocksWithGuardsAreNeverOverrun() {
	GuardedAllocator clientMemory;
	GuardedAllocator serverMemory;
	PairOf<AllocatedClient, AllocatedServer> pair;
	VHAL_CHECK_EQ(pair.a.SetTcpAllocator(clientMemory), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.b.SetTcpAllocator(serverMemory), ResultStatus::ok);
	TcpIp::TcpListener listener = ListenOn(pair.b, oddRingBytes);
	TcpIp::TcpSocket client{};
	TcpIp::TcpSocket accepted = ConnectAndAccept(pair, listener, oddRingBytes, client);
	VHAL_CHECK_EQ(clientMemory.LiveBlocks(), 2U);
	VHAL_CHECK_EQ(serverMemory.LiveBlocks(), 2U);

	Transfer(pair, client, accepted, [&clientMemory, &serverMemory]() {
		clientMemory.CheckGuards();
		serverMemory.CheckGuards();
	});

	clientMemory.CheckGuards();
	serverMemory.CheckGuards();
	VHAL_CHECK_EQ(pair.a.AbortTcp(client), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.b.AbortTcp(accepted), ResultStatus::ok);
	VHAL_CHECK_EQ(clientMemory.LiveBlocks(), 0U);
	VHAL_CHECK_EQ(serverMemory.LiveBlocks(), 0U);
}


// A client whose allocator is a ManagedHeap with a budget of 0, 1 and 2 cells. With no cell, the first block is refused, and with one cell the
// second is, and the first is given back at once. With two cells the connection takes both. A refused claim is outOfMemory; when the connection is
// aborted its blocks go back in that call, and the next connection takes them.
static void ClientExhaustionOfTheFirstAndSecondBlockRecovers() {
	BudgetManager manager;
	BudgetHeap heap(manager);
	Memory::PinnedAllocatorOf<BudgetHeap> memory(heap);
	PairOf<AllocatedClient, PlainServer> pair;
	VHAL_CHECK_EQ(pair.a.SetTcpAllocator(memory), ResultStatus::ok);
	TcpIp::TcpListener listener = ListenOn(pair.b, 0U);
	static_cast<void>(listener);

	manager.SetBudget(0U);
	Result<TcpIp::TcpSocket> none = ConnectFrom(pair, 0U);
	VHAL_CHECK(none.IsErr());
	VHAL_CHECK_EQ(none.Error(), ResultStatus::outOfMemory);
	VHAL_CHECK_EQ(manager.InUse(), 0U);

	manager.SetBudget(1U);
	Result<TcpIp::TcpSocket> half = ConnectFrom(pair, 0U);
	VHAL_CHECK(half.IsErr());
	VHAL_CHECK_EQ(half.Error(), ResultStatus::outOfMemory);
	VHAL_CHECK_EQ(manager.InUse(), 0U);

	manager.SetBudget(2U);
	Result<TcpIp::TcpSocket> first = ConnectFrom(pair, 0U);
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK_EQ(manager.InUse(), 2U);
	Result<TcpIp::TcpSocket> refused = ConnectFrom(pair, 0U);
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK_EQ(refused.Error(), ResultStatus::outOfMemory);
	VHAL_CHECK_EQ(manager.InUse(), 2U);

	VHAL_CHECK_EQ(pair.a.AbortTcp(first.Value()), ResultStatus::ok);
	VHAL_CHECK_EQ(manager.InUse(), 0U);
	Result<TcpIp::TcpSocket> again = ConnectFrom(pair, 0U);
	VHAL_CHECK(again.IsOk());
	VHAL_CHECK_EQ(manager.InUse(), 2U);
	VHAL_CHECK_EQ(pair.a.AbortTcp(again.Value()), ResultStatus::ok);
	VHAL_CHECK_EQ(manager.InUse(), 0U);
}


// A listener whose allocator is a ManagedHeap. With no cell or one, a SYN finds no room for its two blocks, so it is dropped and the client's
// connection never establishes. With two cells the connection is accepted. While the accepted connection holds both blocks, the next SYN is dropped
// again; when the accepted connection is aborted, the blocks go back and a SYN is taken.
static void ListenerExhaustionOfTheFirstAndSecondBlockRecovers() {
	BudgetManager manager;
	BudgetHeap heap(manager);
	Memory::PinnedAllocatorOf<BudgetHeap> memory(heap);
	PairOf<PlainClient, AllocatedServer> pair;
	VHAL_CHECK_EQ(pair.b.SetTcpAllocator(memory), ResultStatus::ok);
	TcpIp::TcpListener listener = ListenOn(pair.b, 0U);

	manager.SetBudget(0U);
	Result<TcpIp::TcpSocket> none = ConnectFrom(pair, 0U);
	VHAL_CHECK(none.IsOk());
	VHAL_CHECK(!Establishes(pair, none.Value(), 300U));
	VHAL_CHECK_EQ(pair.a.AbortTcp(none.Value()), ResultStatus::ok);
	VHAL_CHECK_EQ(manager.InUse(), 0U);

	manager.SetBudget(1U);
	Result<TcpIp::TcpSocket> half = ConnectFrom(pair, 0U);
	VHAL_CHECK(half.IsOk());
	VHAL_CHECK(!Establishes(pair, half.Value(), 300U));
	VHAL_CHECK_EQ(pair.a.AbortTcp(half.Value()), ResultStatus::ok);
	VHAL_CHECK_EQ(manager.InUse(), 0U);

	manager.SetBudget(2U);
	TcpIp::TcpSocket client{};
	TcpIp::TcpSocket accepted = ConnectAndAccept(pair, listener, 0U, client);
	VHAL_CHECK_EQ(manager.InUse(), 2U);

	Result<TcpIp::TcpSocket> waiting = ConnectFrom(pair, 0U);
	VHAL_CHECK(waiting.IsOk());
	VHAL_CHECK(!Establishes(pair, waiting.Value(), 300U));
	VHAL_CHECK_EQ(manager.InUse(), 2U);
	VHAL_CHECK_EQ(pair.a.AbortTcp(waiting.Value()), ResultStatus::ok);

	VHAL_CHECK_EQ(pair.b.AbortTcp(accepted), ResultStatus::ok);
	VHAL_CHECK_EQ(manager.InUse(), 0U);
	TcpIp::TcpSocket again{};
	TcpIp::TcpSocket taken = ConnectAndAccept(pair, listener, 0U, again);
	VHAL_CHECK(taken.IsValid());
	VHAL_CHECK_EQ(manager.InUse(), 2U);
	VHAL_CHECK_EQ(pair.a.AbortTcp(again), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.b.AbortTcp(taken), ResultStatus::ok);
}


// SetTcpAllocator is refused while a slot holds a block of the old allocator, on the client and on the server (a held accepted connection). It is
// accepted when no block is held, and then the new allocator gives the rings, and the old one is not asked for any more.
static void SetTcpAllocatorAgainWithAndWithoutBlocksHeld() {
	CountingPinnedAllocator clientFirst;
	CountingPinnedAllocator clientSecond;
	CountingPinnedAllocator serverFirst;
	CountingPinnedAllocator serverSecond;
	PairOf<AllocatedClient, AllocatedServer> pair;
	VHAL_CHECK_EQ(pair.a.SetTcpAllocator(clientFirst), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.b.SetTcpAllocator(serverFirst), ResultStatus::ok);
	TcpIp::TcpListener listener = ListenOn(pair.b, 0U);
	TcpIp::TcpSocket client{};
	TcpIp::TcpSocket accepted = ConnectAndAccept(pair, listener, 0U, client);
	VHAL_CHECK_EQ(clientFirst.live.size(), 2U);
	VHAL_CHECK_EQ(serverFirst.live.size(), 2U);

	std::size_t clientSecondRequests = clientSecond.requestedSizes.size();
	VHAL_CHECK_EQ(pair.a.SetTcpAllocator(clientSecond), ResultStatus::busy);
	VHAL_CHECK_EQ(pair.b.SetTcpAllocator(serverSecond), ResultStatus::busy);
	VHAL_CHECK_EQ(clientSecond.requestedSizes.size(), clientSecondRequests);
	VHAL_CHECK_EQ(clientFirst.live.size(), 2U);

	VHAL_CHECK_EQ(pair.a.AbortTcp(client), ResultStatus::ok);
	VHAL_CHECK_EQ(clientFirst.live.size(), 0U);
	VHAL_CHECK_EQ(pair.b.SetTcpAllocator(serverSecond), ResultStatus::busy);
	VHAL_CHECK_EQ(serverFirst.live.size(), 2U);
	VHAL_CHECK_EQ(pair.b.AbortTcp(accepted), ResultStatus::ok);
	VHAL_CHECK_EQ(serverFirst.live.size(), 0U);
	VHAL_CHECK_EQ(pair.b.SetTcpAllocator(serverSecond), ResultStatus::ok);

	VHAL_CHECK_EQ(pair.a.SetTcpAllocator(clientSecond), ResultStatus::ok);
	std::size_t clientFirstRequests = clientFirst.requestedSizes.size();
	TcpIp::TcpSocket again{};
	TcpIp::TcpSocket taken = ConnectAndAccept(pair, listener, 0U, again);
	VHAL_CHECK_EQ(clientSecond.live.size(), 2U);
	VHAL_CHECK_EQ(serverSecond.live.size(), 2U);
	VHAL_CHECK_EQ(clientFirst.live.size(), 0U);
	VHAL_CHECK_EQ(clientFirst.requestedSizes.size(), clientFirstRequests);
	VHAL_CHECK_EQ(pair.a.SetTcpAllocator(clientFirst), ResultStatus::busy);
	VHAL_CHECK_EQ(pair.a.AbortTcp(again), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.b.AbortTcp(taken), ResultStatus::ok);
	VHAL_CHECK_EQ(clientSecond.live.size(), 0U);
	VHAL_CHECK_EQ(serverSecond.live.size(), 0U);
	VHAL_CHECK_EQ(pair.a.SetTcpAllocator(clientFirst), ResultStatus::ok);
	VHAL_CHECK_EQ(clientFirst.invalidReleases, 0U);
	VHAL_CHECK_EQ(serverFirst.invalidReleases, 0U);
}


// An interface is destroyed while its connections are open: two client connections, and on the server one accepted and one waiting. The stacks go
// first, and each one gives its blocks back, so both allocators hold no block once the pair is gone, and no block is released twice.
static void InterfaceDestroyedBeforeItsAllocatorReturnsEverything() {
	CountingPinnedAllocator clientMemory;
	CountingPinnedAllocator serverMemory;
	{
		PairOf<AllocatedClient, AllocatedServer> pair;
		VHAL_CHECK_EQ(pair.a.SetTcpAllocator(clientMemory), ResultStatus::ok);
		VHAL_CHECK_EQ(pair.b.SetTcpAllocator(serverMemory), ResultStatus::ok);
		TcpIp::TcpListener listener = ListenOn(pair.b, 0U);
		TcpIp::TcpSocket firstClient{};
		TcpIp::TcpSocket accepted = ConnectAndAccept(pair, listener, 0U, firstClient);
		TcpIp::TcpSocket secondClient{};
		Result<TcpIp::TcpSocket> waiting = ConnectFrom(pair, 0U);
		VHAL_CHECK(waiting.IsOk());
		secondClient = waiting.Value();
		for (uint32 round = 0U; round < 40U; round++) {
			pair.Round();
		}

		VHAL_CHECK(accepted.IsValid());
		VHAL_CHECK(secondClient.IsValid());
		VHAL_CHECK_EQ(clientMemory.live.size(), 4U);
		VHAL_CHECK_EQ(serverMemory.live.size(), 4U);
	}

	VHAL_CHECK_EQ(clientMemory.live.size(), 0U);
	VHAL_CHECK_EQ(serverMemory.live.size(), 0U);
	VHAL_CHECK_EQ(clientMemory.invalidReleases, 0U);
	VHAL_CHECK_EQ(serverMemory.invalidReleases, 0U);
}


}


int main() {
	HeapRingsSurviveDefragmentBetweenEveryCall();
	OddAddressBlocksWithGuardsAreNeverOverrun();
	ClientExhaustionOfTheFirstAndSecondBlockRecovers();
	ListenerExhaustionOfTheFirstAndSecondBlockRecovers();
	SetTcpAllocatorAgainWithAndWithoutBlocksHeld();
	InterfaceDestroyedBeforeItsAllocatorReturnsEverything();
	return VhalCheck::Finish("TestTcpAllocators");
}
