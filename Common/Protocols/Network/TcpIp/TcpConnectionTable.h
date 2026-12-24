#pragma once
// The connections of the TCP module of the interface: a fixed table of slots, each with its TcpConnection and the memory of its two rings,
// and the rules that tie a segment and an active open to a slot. The table knows no frame and no link. Its functions take addresses, ports and
// the time, and the interface does the sending and the receiving through TcpConnection.
//
// A slot has three owners in turn, and only one at a time:
// - free: no handle is held, its connection is closed, and no reset waits in it (TcpConnection::ResetPending). A free slot is the first one that
//   Claim or ClaimForListener takes, and a free slot has no key that a lookup finds.
// - a listener, while its connection waits for AcceptTcp: the slot holds the connection that a listener's SYN opened, and no handle is held. The
//   connection is half open or established. It is freed by its own end: a failure, a reset, a time-out, or the close of the listener. Nothing of
//   the application is needed for that, since IsFree sees a closed connection with no handle.
// - a handle, from Claim or Accept until Release: the caller's connection. Resolve gives the slot only to a held handle, so a waiting slot is
//   refused like a free one.
// A connection that failed keeps its slot and its error until the caller releases the handle. A waiting one is free as soon as it fails, since
// nobody holds it and nobody reads its error. A generation is never 0 and moves at each Claim, Accept and Release, so a stale handle is refused (the rule
// of UdpSocketTable.h).
//
// A slot that is not free is found by its key: its local port and its remote end. The lookup of a segment and the check of a port in use both
// use the key, so a connection that closed without a reset is no longer found.
//
// The local port of an active open follows RFC 6056 section 3.3.3, algorithm 3: the candidate is 49152 plus (next + offset) mod 16384, where
// next counts one up for each candidate, and the offset is the keyed hash of the local address, the remote address and the remote port. A
// candidate is skipped when a slot or a TIME-WAIT entry with the same remote end holds it. The initial sequence number follows RFC 6528 section 3: the 4 microsecond
// timer, which is 250 ticks per millisecond, plus the keyed hash of the local address, the remote end and the local port. Both hashes are
// SipHash-2-4 (Utilities/Crypto/SipHash/SipHash.h) under one secret of 16 bytes. The secret is drawn from RandomFn at the first call that needs
// it, and not before. The two inputs differ in length and in their first byte, 01 for the ISN and 02 for the port, so no two of them are equal.
// Addresses and ports are written in network byte order.
//
// With TcpBuffersFromAllocator the table holds no rings. A claimed slot takes two pinned blocks from the allocator that SetAllocator gives, one for
// its send ring and one for its receive ring, and a block is asked with alignment 1, since the rings hold bytes. The blocks go back to the allocator
// in ReturnFreeBlocks, which the interface calls in each call in which a slot can become free. A slot that gives its blocks back has its rings bound
// to empty spans, so that no pointer of the slot reaches a block that is no longer its own. The destructor of the table gives back the blocks that
// are still held, so an interface that is destroyed returns them.
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/AddressCodec.h>
#include <Protocols/Network/TcpIp/TcpConnection.h>
#include <Protocols/Network/TcpIp/TcpSequence.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Protocols/Network/TcpIp/TcpTimeWaitTable.h>
#include <Utilities/Crypto/SipHash/SipHash.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/IPinnedAllocator.h>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>


namespace TcpIp {


// The listener that owns a slot while its connection waits for AcceptTcp (see the comment of the class), and the place of an established one in
// the order of AcceptTcp. The order is the counter nextAcceptOrder, compared with TcpSequence::Before, so it stays right across its wrap.
inline constexpr uint8 noTcpListenerOwner = 0xFFU;


struct TcpListenerOwner {
	uint8 listener = noTcpListenerOwner;
	uint16 listenerGeneration = 0U;
	uint32 acceptOrder = 0U;
	bool ordered = false;

	// The MAC address of the frame that opened the connection. A half-open connection answers it, since the stack has not learned the peer's MAC
	// address from ARP.
	MacAddress peerMac;
};


template <std::size_t Connections>
struct TcpListenerOwnership {
	std::array<TcpListenerOwner, Connections> owners{};
	uint32 nextAcceptOrder = 0U;
};


// The owners of an interface without TcpListeners(): no storage, since the member is [[no_unique_address]].
struct NoTcpListenerOwnership {
};


// The rings of a slot that the table holds: the memory of the two spans of the connection.
template <std::size_t SendBytes, std::size_t ReceiveBytes>
struct InlineRings {
	std::array<uint8, SendBytes> sendMemory{};
	std::array<uint8, ReceiveBytes> receiveMemory{};
};


// The rings of a slot when an allocator gives them: the slot holds none, so an interface built that way has no ring memory of its own.
struct NoInlineRings {
};


// The pinned blocks of the slots when an allocator gives the rings: the two blocks of each slot, and the allocator that gave them. The holder gives
// back the blocks that it still holds when it is destroyed. The interface's table holds it, so that the destruction of the interface returns them.
template <std::size_t Connections>
class TcpPinnedBlocks {
public:
	// The two blocks of one slot. A slot without blocks holds nullptr in both.
	struct Pair {
		void* sendBlock = nullptr;
		void* receiveBlock = nullptr;
	};


	Memory::IPinnedAllocator* allocator = nullptr;
	std::array<Pair, Connections> pairs{};


	TcpPinnedBlocks() = default;
	TcpPinnedBlocks(const TcpPinnedBlocks&) = delete;
	TcpPinnedBlocks& operator=(const TcpPinnedBlocks&) = delete;


	// Gives back every block still held. The allocator outlives the table, and ReleasePinned ignores nullptr.
	~TcpPinnedBlocks() {
		if (allocator == nullptr) {
			return;
		}

		for (Pair& pair : pairs) {
			allocator->ReleasePinned(pair.sendBlock);
			allocator->ReleasePinned(pair.receiveBlock);
			pair = Pair{};
		}
	}
};


// The pinned blocks of a table without TcpBuffersFromAllocator: none, and no destructor, so such an interface has no code for them.
struct NoTcpPinnedBlocks {
};


// The table of an interface built with Tcp(connections, sendBytes, receiveBytes). Connections is at most 255, since a handle keeps the index of
// its slot in a byte. SendBytes and ReceiveBytes are the sizes of the rings of each slot, and they are the table's own memory unless FromAllocator
// is set: then the rings are the sizes that each claim asks for, and the blocks come from the allocator that SetAllocator gives. RandomFn is the
// builder's Random<Fn>(). OutOfOrderRanges is the count of the builder's TcpOutOfOrder, 0 when that option is not chosen. WithListeners is true
// when the builder has TcpListeners(): only then the slots keep their listener and their place in the order of AcceptTcp. TimeWaitEntries is the
// count of the builder's TcpTimeWait, 0 when that is off: then no entry exists, and a slot in TIME-WAIT waits for its own time, as it did before
// the table.
template <std::size_t Connections, std::size_t SendBytes, std::size_t ReceiveBytes, uint32 (*RandomFn)(), std::size_t OutOfOrderRanges = 0U, bool WithListeners = false, std::size_t TimeWaitEntries = 0U, bool FromAllocator = false>
class TcpConnectionTable {
	static_assert(Connections >= 1U && Connections <= 255U, "TcpIp: a TCP connection table has 1 to 255 slots, since a handle keeps the index in a byte");

	// The types of the TIME-WAIT table, which exists only with TimeWaitEntries.
	using TimeWaitType = std::conditional_t<(TimeWaitEntries > 0U), TcpTimeWaitTable<TimeWaitEntries>, NoTcpTimeWaitTable>;

	// The rings of a slot, and the blocks of the table: each exists only in the form that its option chooses.
	using RingsType = std::conditional_t<FromAllocator, NoInlineRings, InlineRings<SendBytes, ReceiveBytes>>;
	using PinnedType = std::conditional_t<FromAllocator, TcpPinnedBlocks<Connections>, NoTcpPinnedBlocks>;

	// The alignment that a block is asked with. The rings hold bytes, so a block needs no alignment but that of a byte: 1 is a power of two, and every
	// allocator takes it. The alignment of a pointer would serve as well, and is not needed.
	static constexpr std::size_t blockAlignment = 1U;

public:
	// One connection with the memory of its rings, and its key and handle state.
	struct Slot {
		BasicTcpConnection<OutOfOrderRanges> connection;
		[[no_unique_address]] RingsType rings{};
		Endpoint remote;
		uint16 localPort = 0U;
		uint16 generation = 0U;
		bool handleHeld = false;
	};


	// The index that FindConnection returns when no slot has the key. It is also the number of slots.
	static constexpr std::size_t noConnection = Connections;

	// The first ephemeral port (RFC 6335 section 6) and the number of ephemeral ports: 49152 to 65535.
	static constexpr uint16 ephemeralFirst = 49152U;
	static constexpr uint32 ephemeralCount = 16384U;

	// The search of a local port skips at most one port per connection and per TIME-WAIT entry, so a free port is always found (see
	// SearchEphemeralPort).
	static_assert(Connections + TimeWaitEntries < ephemeralCount, "TcpIp: the connections and the TIME-WAIT entries take fewer ephemeral ports than there are");

	std::array<Slot, Connections> slots{};

	// The four-tuples of the connections that have ended and still answer their peer (TcpTimeWaitTable.h). Empty without TcpTimeWait().
	[[no_unique_address]] TimeWaitType timeWait{};

	// The allocator and the blocks of the slots. Empty without TcpBuffersFromAllocator.
	[[no_unique_address]] PinnedType pinned{};


private:
	// The 16-byte secret of the hashes, and whether it has been drawn yet.
	std::array<uint8, 16U> secret{};
	bool secretDrawn = false;

	// The counter next_ephemeral of RFC 6056 algorithm 3: one per interface, so it is kept here.
	uint32 nextEphemeral = 0U;

	// The listener of each waiting slot, and the accept order. Only a table with listeners has them.
	using OwnershipType = std::conditional_t<WithListeners, TcpListenerOwnership<Connections>, NoTcpListenerOwnership>;
	[[no_unique_address]] OwnershipType ownership{};

	// The first byte of each hash input, which keeps the two inputs apart (see the comment of the class).
	static constexpr uint8 isnInputTag = 0x01U;
	static constexpr uint8 portInputTag = 0x02U;

	// The timer of RFC 6528 section 3 counts 4 microseconds, so one millisecond is 250 ticks.
	static constexpr uint32 timerTicksPerMs = 250U;


public:
	// Claims the first free slot for a connection with the given local port and remote end, and attaches its rings: the table's own memory, or two
	// pinned blocks of sendBytes and receiveBytes bytes (the table's sizes without an allocator, where the arguments are not read). The returned handle
	// is valid until Release. busy when every slot is busy, and outOfMemory when the allocator gives no block: then no slot is taken, and no block is kept.
	Result<TcpSocket> Claim(uint16 localPort, Endpoint remote, uint32 sendBytes, uint32 receiveBytes) {
		for (std::size_t index = 0U; index < Connections; index++) {
			if (IsFree(index)) {
				ResultStatus attached = AttachRings(index, sendBytes, receiveBytes);
				if (attached != ResultStatus::ok) {
					return attached;
				}

				Slot& slot = slots[index];
				slot.localPort = localPort;
				slot.remote = remote;
				slot.handleHeld = true;
				slot.generation = NextGeneration(slot.generation);
				if constexpr (WithListeners) {
					ownership.owners[index].listener = noTcpListenerOwner;
				}

				TcpSocket handle;
				handle.index = static_cast<uint8>(index);
				handle.generation = slot.generation;
				return handle;
			}
		}

		return ResultStatus::busy;
	}


	// Claims the first free slot for a connection that a listener's SYN opened: the rings are attached and the slot is owned by the listener, with
	// no handle, so the application sees it only through AcceptTcp. Returns the index of the slot, or noConnection when every slot is busy or the
	// allocator gives no block for it (a SYN is then dropped, so the peer tries again).
	std::size_t ClaimForListener(uint16 localPort, Endpoint remote, uint8 listener, uint16 listenerGeneration, const MacAddress& peerMac, uint32 sendBytes, uint32 receiveBytes) {
		for (std::size_t index = 0U; index < Connections; index++) {
			if (IsFree(index)) {
				if (AttachRings(index, sendBytes, receiveBytes) != ResultStatus::ok) {
					return noConnection;
				}

				Slot& slot = slots[index];
				slot.localPort = localPort;
				slot.remote = remote;
				slot.generation = NextGeneration(slot.generation);
				ownership.owners[index] = TcpListenerOwner{ listener, listenerGeneration, 0U, false, peerMac };
				return index;
			}
		}

		return noConnection;
	}


	// Sets the allocator that gives the rings. The interface calls it only when HoldsMemory is false, so no block is given back to a different
	// allocator than the one that gave it.
	void SetAllocator(Memory::IPinnedAllocator& given) requires (FromAllocator) {
		pinned.allocator = &given;
	}


	// True when an allocator is set, which the interface needs before a connection or a listener.
	bool HasAllocator() const requires (FromAllocator) {
		return pinned.allocator != nullptr;
	}


	// True when a slot holds a block of the allocator: a connection or a SYN that was claimed and not yet given back.
	bool HoldsMemory() const requires (FromAllocator) {
		for (std::size_t index = 0U; index < Connections; index++) {
			if (Holds(index)) {
				return true;
			}
		}

		return false;
	}


	// True when a slot holds one of its two blocks.
	bool Holds(std::size_t index) const requires (FromAllocator) {
		return pinned.pairs[index].sendBlock != nullptr || pinned.pairs[index].receiveBlock != nullptr;
	}


	// Gives back the blocks of every slot that is free and still holds them. The interface calls it in each call in which a slot can become free: in
	// Poll (the timers of every slot, and after each arrival, since one Poll can free a slot and claim it again), in CloseTcp and AbortTcp (which release a handle), in CloseTcpListener and in an address change.
	// A slot whose handle is held is not free, so its blocks stay until the handle goes, and the bytes of a failed connection stay readable meanwhile.
	void ReturnFreeBlocks() requires (FromAllocator) {
		for (std::size_t index = 0U; index < Connections; index++) {
			if (IsFree(index) && Holds(index)) {
				ReturnBlocks(index);
			}
		}
	}


	// The waiting connections of a listener: the ones that hold a slot and that nobody has accepted, half open and established together. They
	// count against the listener's backlog.
	std::size_t WaitingCount(uint8 listener, uint16 listenerGeneration) const {
		std::size_t count = 0U;
		for (std::size_t index = 0U; index < Connections; index++) {
			if (IsWaitingFor(index, listener, listenerGeneration)) {
				count++;
			}
		}

		return count;
	}


	// True when the slot holds a connection of a listener that is still half open, and gives the MAC address of the frame that opened it. Once the
	// handshake is done the connection takes the ordinary route, which asks ARP.
	bool HalfOpenPeerMac(std::size_t index, MacAddress& peerMac) const {
		const TcpListenerOwner& owner = ownership.owners[index];
		if (owner.listener == noTcpListenerOwner || slots[index].connection.State() != TcpState::synReceived) {
			return false;
		}

		peerMac = owner.peerMac;
		return true;
	}


	// The first waiting connection of a listener, or noConnection when it has none.
	std::size_t FindWaiting(uint8 listener, uint16 listenerGeneration) const {
		for (std::size_t index = 0U; index < Connections; index++) {
			if (IsWaitingFor(index, listener, listenerGeneration)) {
				return index;
			}
		}

		return noConnection;
	}


	// The waiting connection of a listener that was established first, or noConnection when none of them is established yet. The order is the
	// order of establishing (AcceptTcp), not the order of the SYNs.
	std::size_t FindAccepted(uint8 listener, uint16 listenerGeneration) const {
		std::size_t chosen = noConnection;
		for (std::size_t index = 0U; index < Connections; index++) {
			if (!IsWaitingFor(index, listener, listenerGeneration) || !ownership.owners[index].ordered) {
				continue;
			}

			if (chosen == noConnection || TcpSequence::Before(ownership.owners[index].acceptOrder, ownership.owners[chosen].acceptOrder)) {
				chosen = index;
			}
		}

		return chosen;
	}


	// Hands a waiting connection to the application: its slot is held by a new handle, and no listener owns it any more. The index is one that
	// FindAccepted gave.
	TcpSocket Accept(std::size_t index) {
		Slot& slot = slots[index];
		slot.handleHeld = true;
		slot.generation = NextGeneration(slot.generation);
		ownership.owners[index].listener = noTcpListenerOwner;
		TcpSocket handle;
		handle.index = static_cast<uint8>(index);
		handle.generation = slot.generation;
		return handle;
	}


	// Gives a waiting connection its place in the order of AcceptTcp, once its handshake has completed. A connection with no listener, one that is
	// already placed, and one that is not established yet get nothing. The interface calls it after each arrival.
	void NoteEstablished(std::size_t index) {
		TcpListenerOwner& owner = ownership.owners[index];
		TcpState state = slots[index].connection.State();
		bool established = state != TcpState::closed && state != TcpState::synSent && state != TcpState::synReceived;
		if (owner.listener == noTcpListenerOwner || owner.ordered || !established) {
			return;
		}

		owner.ordered = true;
		owner.acceptOrder = ownership.nextAcceptOrder;
		ownership.nextAcceptOrder++;
	}


	// True when a busy slot holds the local port, with any remote end.
	bool PortUsed(uint16 port) const {
		for (std::size_t index = 0U; index < Connections; index++) {
			if (slots[index].localPort == port && !IsFree(index)) {
				return true;
			}
		}

		if constexpr (TimeWaitEntries > 0U) {
			if (timeWait.PortUsed(port)) {
				return true;
			}
		}

		return false;
	}


	// The local port of a listener that asks for port 0: the first ephemeral port of the counter that no busy slot holds and that
	// listenerPortInUse does not refuse. The search ends, since the ports of the slots and of the listeners are fewer than the ephemeral ones.
	template <typename ListenerPortInUseFunction>
	uint16 ChooseListenerPort(ListenerPortInUseFunction listenerPortInUse) {
		return SearchEphemeralPort(0U, nextEphemeral, [this, listenerPortInUse](uint16 port) -> bool {
			return PortUsed(port) || listenerPortInUse(port);
		});
	}


	// The slot of a held handle, or nullptr when the handle is stale, invalid, or names no held slot.
	Slot* Resolve(TcpSocket handle) {
		if (handle.index >= Connections) {
			return nullptr;
		}

		Slot& slot = slots[handle.index];
		if (!slot.handleHeld || slot.generation != handle.generation) {
			return nullptr;
		}

		return &slot;
	}


	const Slot* Resolve(TcpSocket handle) const {
		if (handle.index >= Connections) {
			return nullptr;
		}

		const Slot& slot = slots[handle.index];
		if (!slot.handleHeld || slot.generation != handle.generation) {
			return nullptr;
		}

		return &slot;
	}


	// Lets the handle go, so the handle is stale from now on. The slot is free only once its connection is closed and no reset waits in it, so
	// the caller releases the connection first (TcpConnection::Release). Returns false for a stale handle, which changes nothing.
	bool Release(TcpSocket handle) {
		Slot* slot = Resolve(handle);
		if (slot == nullptr) {
			return false;
		}

		slot->handleHeld = false;
		slot->generation = NextGeneration(slot->generation);
		return true;
	}


	// A slot is free when no handle is held, its connection is closed, and no reset waits in it. A free slot has no key that a lookup finds.
	bool IsFree(std::size_t index) const {
		const Slot& slot = slots[index];
		return !slot.handleHeld && slot.connection.State() == TcpState::closed && !slot.connection.ResetPending();
	}


	// The index of the busy slot whose key is the remote end and the local port, or noConnection when there is none.
	std::size_t FindConnection(Endpoint remote, uint16 localPort) const {
		for (std::size_t index = 0U; index < Connections; index++) {
			const Slot& slot = slots[index];
			if (slot.localPort == localPort && slot.remote == remote && !IsFree(index)) {
				return index;
			}
		}

		return noConnection;
	}


	// True when a busy slot holds the port with the remote end. A port that a busy slot holds with another remote end is free for this one.
	// A TIME-WAIT entry with the same four-tuple holds it too, so the port is in use for that remote end.
	bool PortInUse(uint16 port, Endpoint remote) const {
		if constexpr (TimeWaitEntries > 0U) {
			if (timeWait.KeyUsed(remote, port)) {
				return true;
			}
		}

		return FindConnection(remote, port) != noConnection;
	}


	// The local port of an active open to remote from localAddress (RFC 6056 section 3.3.3, algorithm 3). The first call draws the secret.
	uint16 ChooseLocalPort(Ipv4Address localAddress, Endpoint remote) {
		DrawSecret();
		uint32 offset = PortOffset(localAddress, remote);
		return SearchEphemeralPort(offset, nextEphemeral, [this, remote](uint16 port) -> bool {
			return PortInUse(port, remote);
		});
	}


	// The initial sequence number of an active open (RFC 6528 section 3): the timer at now, which is now * 250 in 4 microsecond ticks, plus the
	// low 32 bits of the keyed hash of the four-tuple. The sum wraps modulo 2^32, as the timer does. The first call draws the secret.
	uint32 ChooseInitialSequence(Ipv4Address localAddress, uint16 localPort, Endpoint remote, uint32 now) {
		DrawSecret();
		std::array<uint8, 13U> input{};
		std::span<uint8> data(input);
		input[0] = isnInputTag;
		AddressCodec::PutIpv4Address(data, 1U, localAddress);
		AddressCodec::PutIpv4Address(data, 1U + Ipv4Address::size, remote.address);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(data, 1U + 2U * Ipv4Address::size, localPort);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(data, 3U + 2U * Ipv4Address::size, remote.port);
		uint32 timer = now * timerTicksPerMs;
		return timer + static_cast<uint32>(SipHash::Hash(std::span<const uint8, 16>(secret), input));
	}


	// The search of RFC 6056 algorithm 3 over the ephemeral range: the candidate of each step is 49152 plus (next + offset) mod 16384, and next
	// counts one up for each candidate, the chosen one included. portInUse tells whether a candidate is taken. The search ends: a busy slot
	// holds one port, so at most Connections candidates are taken, and the candidates of one search are all different for 16384 steps (the
	// static_assert of the class). The search does not need a table, so a test may give it any predicate.
	template <typename PortInUseFunction>
	static uint16 SearchEphemeralPort(uint32 offset, uint32& next, PortInUseFunction portInUse) {
		uint16 port = 0U;
		do {
			port = static_cast<uint16>(ephemeralFirst + (next + offset) % ephemeralCount);
			next++;
		} while (portInUse(port));

		return port;
	}


private:
	// Attaches the rings of a slot that is being claimed: the table's own memory, or two blocks from the allocator. A slot that is not claimed is not
	// touched. Without an allocator the sizes are not read, since the rings have the table's sizes.
	ResultStatus AttachRings(std::size_t index, uint32 sendBytes, uint32 receiveBytes) {
		if constexpr (FromAllocator) {
			return AttachPinned(index, sendBytes, receiveBytes);
		} else {
			static_cast<void>(sendBytes);
			static_cast<void>(receiveBytes);
			Slot& slot = slots[index];
			slot.connection.Attach(slot.rings.sendMemory, slot.rings.receiveMemory);
			return ResultStatus::ok;
		}
	}


	// Takes two blocks for the rings of a slot: the send block first, then the receive block. When the allocator gives no receive block the send block
	// goes back at once, so a refusal holds nothing. Without an allocator the refusal is outOfMemory as well: the interface reports notReady first.
	ResultStatus AttachPinned(std::size_t index, uint32 sendBytes, uint32 receiveBytes) requires (FromAllocator) {
		if (pinned.allocator == nullptr) {
			return ResultStatus::outOfMemory;
		}

		// The last line of defence: a free slot that still holds blocks gives them back before it takes new ones, so a claim never overwrites a pair
		// that is still the allocator's. The interface gives them back after each frame, so this happens only when a path missed that sweep.
		if (Holds(index)) {
			ReturnBlocks(index);
		}

		void* sendBlock = pinned.allocator->AllocatePinned(sendBytes, blockAlignment);
		if (sendBlock == nullptr) {
			return ResultStatus::outOfMemory;
		}

		void* receiveBlock = pinned.allocator->AllocatePinned(receiveBytes, blockAlignment);
		if (receiveBlock == nullptr) {
			pinned.allocator->ReleasePinned(sendBlock);
			return ResultStatus::outOfMemory;
		}

		pinned.pairs[index] = typename TcpPinnedBlocks<Connections>::Pair{ sendBlock, receiveBlock };
		Slot& slot = slots[index];
		slot.connection.Attach(std::span<uint8>(static_cast<uint8*>(sendBlock), sendBytes), std::span<uint8>(static_cast<uint8*>(receiveBlock), receiveBytes));
		return ResultStatus::ok;
	}


	// Gives the two blocks of a free slot back, and rebinds its rings to empty spans. Attach clears the rings first, so no element is read after the
	// block is gone, and the rings hold no pointer into a block afterwards.
	void ReturnBlocks(std::size_t index) requires (FromAllocator) {
		typename TcpPinnedBlocks<Connections>::Pair& pair = pinned.pairs[index];
		pinned.allocator->ReleasePinned(pair.sendBlock);
		pinned.allocator->ReleasePinned(pair.receiveBlock);
		pair = typename TcpPinnedBlocks<Connections>::Pair{};
		slots[index].connection.Attach(std::span<uint8>(), std::span<uint8>());
	}


	// Draws the secret, four random words, the first at the lowest bytes. It is drawn once, at the first connection.
	void DrawSecret() {
		if (secretDrawn) {
			return;
		}

		for (std::size_t word = 0U; word < 4U; word++) {
			uint32 value = RandomFn();
			for (std::size_t byte = 0U; byte < 4U; byte++) {
				secret[word * 4U + byte] = static_cast<uint8>(value >> (8U * byte));
			}
		}

		secretDrawn = true;
	}


	// The offset F of algorithm 3: the low 32 bits of the keyed hash of the tag 02, the local address, the remote address and the remote port.
	uint32 PortOffset(Ipv4Address localAddress, Endpoint remote) const {
		std::array<uint8, 11U> input{};
		std::span<uint8> data(input);
		input[0] = portInputTag;
		AddressCodec::PutIpv4Address(data, 1U, localAddress);
		AddressCodec::PutIpv4Address(data, 1U + Ipv4Address::size, remote.address);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(data, 1U + 2U * Ipv4Address::size, remote.port);
		return static_cast<uint32>(SipHash::Hash(std::span<const uint8, 16>(secret), input));
	}


	// True when the slot holds a connection that the listener owns and nobody has accepted: no handle is held, the slot is busy, and the owner is the
	// listener of this generation.
	bool IsWaitingFor(std::size_t index, uint8 listener, uint16 listenerGeneration) const {
		const TcpListenerOwner& owner = ownership.owners[index];
		return !slots[index].handleHeld && !IsFree(index) && owner.listener == listener && owner.listenerGeneration == listenerGeneration;
	}


	// The next generation: 1 to 65535, and 0 is skipped.
	static uint16 NextGeneration(uint16 generation) {
		uint16 next = static_cast<uint16>(generation + 1U);
		if (next == 0U) {
			next = 1U;
		}

		return next;
	}
};


// The table of an interface without Tcp(): no storage, since the member is [[no_unique_address]].
struct NoTcpConnectionTable {
};


}
