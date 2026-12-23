#pragma once
// The connections of the TCP module of the interface: a fixed table of slots, each with its TcpConnection and the memory of its two rings,
// and the rules that tie a segment and an active open to a slot. The table knows no frame and no link. Its functions take addresses, ports and
// the time, and the interface does the sending and the receiving through TcpConnection.
//
// A handle is held from Claim until Release. A slot is free when no handle is held, its connection is closed, and no reset waits in it
// (TcpConnection::ResetPending). A free slot is the first one that Claim takes. A connection that failed keeps its slot and its error until
// the caller releases the handle. A generation is never 0 and moves at each Claim and each Release, so a stale handle is refused (the rule
// of UdpSocketTable.h).
//
// A slot that is not free is found by its key: its local port and its remote end. The lookup of a segment and the check of a port in use both
// use the key, so a connection that closed without a reset is no longer found.
//
// The local port of an active open follows RFC 6056 section 3.3.3, algorithm 3: the candidate is 49152 plus (next + offset) mod 16384, where
// next counts one up for each candidate, and the offset is the keyed hash of the local address, the remote address and the remote port. A
// candidate is skipped when a slot with the same remote end holds it. The initial sequence number follows RFC 6528 section 3: the 4 microsecond
// timer, which is 250 ticks per millisecond, plus the keyed hash of the local address, the remote end and the local port. Both hashes are
// SipHash-2-4 (Utilities/Crypto/SipHash/SipHash.h) under one secret of 16 bytes. The secret is drawn from RandomFn at the first call that needs
// it, and not before. The two inputs differ in length and in their first byte, 01 for the ISN and 02 for the port, so no two of them are equal.
// Addresses and ports are written in network byte order.
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/TcpConnection.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Crypto/SipHash/SipHash.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <span>


namespace TcpIp {


// The table of an interface built with Tcp(connections, sendBytes, receiveBytes). Connections is at most 255, since a handle keeps the index of
// its slot in a byte. SendBytes and ReceiveBytes are the sizes of the rings of each slot. RandomFn is the builder's Random<Fn>().
template <std::size_t Connections, std::size_t SendBytes, std::size_t ReceiveBytes, uint32 (*RandomFn)()>
class TcpConnectionTable {
	static_assert(Connections >= 1U && Connections <= 255U, "TcpIp: a TCP connection table has 1 to 255 slots, since a handle keeps the index in a byte");

public:
	// One connection with the memory of its rings, and its key and handle state.
	struct Slot {
		TcpConnection connection;
		std::array<uint8, SendBytes> sendMemory{};
		std::array<uint8, ReceiveBytes> receiveMemory{};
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

	std::array<Slot, Connections> slots{};


private:
	// The 16-byte secret of the hashes, and whether it has been drawn yet.
	std::array<uint8, 16U> secret{};
	bool secretDrawn = false;

	// The counter next_ephemeral of RFC 6056 algorithm 3: one per interface, so it is kept here.
	uint32 nextEphemeral = 0U;

	// The first byte of each hash input, which keeps the two inputs apart (see the comment of the class).
	static constexpr uint8 isnInputTag = 0x01U;
	static constexpr uint8 portInputTag = 0x02U;

	// The timer of RFC 6528 section 3 counts 4 microseconds, so one millisecond is 250 ticks.
	static constexpr uint32 timerTicksPerMs = 250U;


public:
	// Claims the first free slot for a connection with the given local port and remote end, and attaches its rings. The returned handle is
	// valid until Release. It is invalid when every slot is busy, and then the interface answers busy.
	TcpSocket Claim(uint16 localPort, Endpoint remote) {
		for (std::size_t index = 0U; index < Connections; index++) {
			if (IsFree(index)) {
				Slot& slot = slots[index];
				slot.connection.Attach(slot.sendMemory, slot.receiveMemory);
				slot.localPort = localPort;
				slot.remote = remote;
				slot.handleHeld = true;
				slot.generation = NextGeneration(slot.generation);
				TcpSocket handle;
				handle.index = static_cast<uint8>(index);
				handle.generation = slot.generation;
				return handle;
			}
		}

		return TcpSocket{};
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
	bool PortInUse(uint16 port, Endpoint remote) const {
		for (std::size_t index = 0U; index < Connections; index++) {
			const Slot& slot = slots[index];
			if (slot.localPort == port && slot.remote == remote && !IsFree(index)) {
				return true;
			}
		}

		return false;
	}


	// The local port of an active open to remote from localAddress (RFC 6056 section 3.3.3, algorithm 3). found is false when every port of
	// the range is in use with that remote end. The first call draws the secret.
	uint16 ChooseLocalPort(Ipv4Address localAddress, Endpoint remote, bool& found) {
		DrawSecret();
		uint32 offset = PortOffset(localAddress, remote);
		return SearchEphemeralPort(offset, nextEphemeral, [this, remote](uint16 port) -> bool {
			return PortInUse(port, remote);
		}, found);
	}


	// The initial sequence number of an active open (RFC 6528 section 3): the timer at now, which is now * 250 in 4 microsecond ticks, plus the
	// low 32 bits of the keyed hash of the four-tuple. The sum wraps modulo 2^32, as the timer does. The first call draws the secret.
	uint32 ChooseInitialSequence(Ipv4Address localAddress, uint16 localPort, Endpoint remote, uint32 now) {
		DrawSecret();
		std::array<uint8, 13U> input{};
		std::span<uint8> data(input);
		input[0] = isnInputTag;
		std::size_t position = WriteAddress(data, 1U, localAddress);
		position = WriteAddress(data, position, remote.address);
		position = WritePort(data, position, localPort);
		WritePort(data, position, remote.port);
		uint32 timer = now * timerTicksPerMs;
		return timer + static_cast<uint32>(SipHash::Hash(std::span<const uint8, 16>(secret), input));
	}


	// The search of RFC 6056 algorithm 3 over the ephemeral range: the candidate of each step is 49152 plus (next + offset) mod 16384, and next
	// counts one up for each candidate, the chosen one included. portInUse tells whether a candidate is taken. found is false when every
	// candidate is taken, and then next has gone past all of them. The search does not need a table, so a test may give it any predicate.
	template <typename PortInUseFunction>
	static uint16 SearchEphemeralPort(uint32 offset, uint32& next, PortInUseFunction portInUse, bool& found) {
		found = false;
		for (uint32 count = 0U; count < ephemeralCount; count++) {
			uint16 port = static_cast<uint16>(ephemeralFirst + (next + offset) % ephemeralCount);
			next++;
			if (!portInUse(port)) {
				found = true;
				return port;
			}
		}

		return 0U;
	}


private:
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
		std::size_t position = WriteAddress(data, 1U, localAddress);
		position = WriteAddress(data, position, remote.address);
		WritePort(data, position, remote.port);
		return static_cast<uint32>(SipHash::Hash(std::span<const uint8, 16>(secret), input));
	}


	// Writes an address at position, and returns the position after it.
	static std::size_t WriteAddress(std::span<uint8> data, std::size_t position, Ipv4Address address) {
		for (std::size_t index = 0U; index < Ipv4Address::size; index++) {
			data[position + index] = address.bytes[index];
		}

		return position + Ipv4Address::size;
	}


	// Writes a port in network byte order at position, and returns the position after it.
	static std::size_t WritePort(std::span<uint8> data, std::size_t position, uint16 port) {
		data[position] = static_cast<uint8>(port >> 8U);
		data[position + 1U] = static_cast<uint8>(port & 0xFFU);
		return position + 2U;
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
