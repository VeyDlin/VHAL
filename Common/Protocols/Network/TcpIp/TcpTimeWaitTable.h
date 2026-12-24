#pragma once
// The TIME-WAIT table of the TCP module of the interface (TcpTimeWait() in the builder): the four-tuples of connections that have ended, kept
// after their slot was given back, so that the slot is free while the peer still has its end open. A connection moves here once its handle has
// been let go and its last output is out (TcpConnectionTable.h and Interface.h). Two cases move: a connection in TIME-WAIT, and a released
// connection in FIN-WAIT-2. In the second case the entry takes the peer's FIN, when it comes, and goes to TIME-WAIT with it. The entry answers the
// segments of its peer as RFC 9293 section 3.10.7.4 says for TIME-WAIT, with the rules that the interface applies in HandleTimeWait.
//
// An entry lives 2 MSL from its start: the moment that TIME-WAIT began, which is the moment that the peer's FIN was taken, or the start of the
// FIN-WAIT-2 of a released connection until then. A repeated FIN does not move the start: a released connection does not restart its time. An entry whose time has
// passed is removed when Expire runs at a poll, and it is refused when a lookup meets it after its time, so no answer goes out late. The
// clock is read through Ticks, so the times stay right across the wrap of the clock. A full table replaces its oldest entry, which is the one
// with the longest age.
//
// A new connection that reopens an entry (RFC 6191) must take an initial sequence number after the entry's SND.NXT. ReopenSequence gives it.
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/TcpSequence.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Time/Ticks.h>
#include <array>
#include <cstddef>


namespace TcpIp {


// The index that Find and Insert give when no entry matches. It is never the index of an entry.
inline constexpr std::size_t noTimeWaitEntry = ~static_cast<std::size_t>(0U);


// The step above the old SND.NXT of a reopened connection, when its clock-driven initial sequence number does not lie after it. The step is the
// largest window without scaling, so that the new sequence space lies beyond everything the old connection could still have in flight.
inline constexpr uint32 reopenSequenceStep = 65536U;


// One four-tuple that has ended. The key is the remote end and the local port. sendNext, receiveNext and receiveEdge are SND.NXT, RCV.NXT and the
// right edge of the window (RCV.NXT + RCV.WND) of the connection at the moment it moved here. The edge is kept so that a segment is checked against
// the window that we advertised last, as RFC 9293 section 3.10.7.4 checks it. startMs is the start of the 2 MSL. peerFinAwaited is set for a
// released connection in FIN-WAIT-2, which has not seen the peer's FIN yet. used is false for a free entry.
struct TcpTimeWaitEntry {
	Endpoint remote;
	uint16 localPort = 0U;
	uint32 sendNext = 0U;
	uint32 receiveNext = 0U;
	uint32 receiveEdge = 0U;
	uint32 startMs = 0U;
	bool peerFinAwaited = false;
	bool used = false;
};


// The table of an interface built with TcpTimeWait(entries), 1 to 255 entries. Each one is a slot of the table, with no link to the connection
// table: the key is the four-tuple, and the entries of the table have no order other than their start.
template <std::size_t Entries>
class TcpTimeWaitTable {
	static_assert(Entries >= 1U && Entries <= 255U, "TcpIp: a TIME-WAIT table has 1 to 255 entries, since the count is a byte in the builder's limit");

public:
	std::array<TcpTimeWaitEntry, Entries> entries{};


	// The index of the live entry with the key, or noTimeWaitEntry. An entry whose lifetime has passed at now is removed and not found, so the
	// caller never answers for it.
	std::size_t Find(Endpoint remote, uint16 localPort, uint32 now, uint32 lifetimeMs) {
		std::size_t index = FindKey(remote, localPort);
		if (index == noTimeWaitEntry) {
			return noTimeWaitEntry;
		}

		if (Ticks::Elapsed(now, entries[index].startMs, lifetimeMs)) {
			entries[index].used = false;
			return noTimeWaitEntry;
		}

		return index;
	}


	// Removes every entry whose lifetime has passed at now. Called at each poll of the interface.
	void Expire(uint32 now, uint32 lifetimeMs) {
		for (TcpTimeWaitEntry& entry : entries) {
			if (entry.used && Ticks::Elapsed(now, entry.startMs, lifetimeMs)) {
				entry.used = false;
			}
		}
	}


	// Stores an entry. An entry with the same key is replaced. Otherwise a free entry takes it, and with the table full the oldest entry goes,
	// the one with the longest age at now. The age is an unsigned difference, which is right across the wrap of the clock, since no entry is
	// older than its lifetime, and that is below 2^31 ms.
	void Insert(const TcpTimeWaitEntry& given, uint32 now) {
		std::size_t target = FindKey(given.remote, given.localPort);
		if (target == noTimeWaitEntry) {
			target = FindFree();
		}

		if (target == noTimeWaitEntry) {
			target = 0U;
			uint32 oldestAge = now - entries[0U].startMs;
			for (std::size_t index = 1U; index < Entries; index++) {
				uint32 age = now - entries[index].startMs;
				if (age > oldestAge) {
					oldestAge = age;
					target = index;
				}
			}
		}

		entries[target] = given;
		entries[target].used = true;
	}


	void Remove(std::size_t index) {
		entries[index].used = false;
	}


	// Removes every entry. Called where the addresses change, since the entries carry the address of the old one.
	void Clear() {
		for (TcpTimeWaitEntry& entry : entries) {
			entry.used = false;
		}
	}


	// True when an entry holds the local port with the remote end. A port that an entry holds with another remote end is free for a new
	// connection, as a busy slot's port is.
	bool KeyUsed(Endpoint remote, uint16 localPort) const {
		return FindKey(remote, localPort) != noTimeWaitEntry;
	}


	// True when an entry holds the local port with any remote end. A listener that asks for an ephemeral port does not take it.
	bool PortUsed(uint16 localPort) const {
		for (const TcpTimeWaitEntry& entry : entries) {
			if (entry.used && entry.localPort == localPort) {
				return true;
			}
		}

		return false;
	}


	// The initial sequence number of a reopened connection: the candidate from the clock when it lies after the entry's SND.NXT, and otherwise
	// SND.NXT plus reopenSequenceStep (RFC 9293 section 3.6.1, RFC 6191). The clock's number lies after SND.NXT about half the time, since the
	// comparison is modulo 2^32, so the second branch is the usual one on a wrap of the clock's number as well as on a number from before.
	static uint32 ReopenSequence(uint32 candidate, uint32 previousSendNext) {
		if (TcpSequence::Before(previousSendNext, candidate)) {
			return candidate;
		}

		return previousSendNext + reopenSequenceStep;
	}


private:
	// The index of the used entry with the key, or noTimeWaitEntry.
	std::size_t FindKey(Endpoint remote, uint16 localPort) const {
		for (std::size_t index = 0U; index < Entries; index++) {
			const TcpTimeWaitEntry& entry = entries[index];
			if (entry.used && entry.localPort == localPort && entry.remote == remote) {
				return index;
			}
		}

		return noTimeWaitEntry;
	}


	// The index of an entry that is not used, or noTimeWaitEntry when every entry is.
	std::size_t FindFree() const {
		for (std::size_t index = 0U; index < Entries; index++) {
			if (!entries[index].used) {
				return index;
			}
		}

		return noTimeWaitEntry;
	}
};


// The table of an interface without TcpTimeWait(): no storage, since the member is [[no_unique_address]].
struct NoTcpTimeWaitTable {
};


}
