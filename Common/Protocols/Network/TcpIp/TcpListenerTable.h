#pragma once
// The listeners of the TCP module of the interface (ListenTcp): a fixed table of entries, each with its port, its settings and a generation, as
// UdpSocketTable.h keeps its sockets. A listener holds its port from ListenTcp until CloseTcpListener, and it needs no address: a SYN is taken
// only when the interface has one, and it is for the interface's own address. The connections that a listener takes are in the connection table
// (TcpConnectionTable.h), which owns the slots; this table knows the ports and the settings only.
//
// A handle is valid while its entry still holds the generation it was given, so the handle of a closed listener is refused, and a listener opened
// again on the same port has another generation. The generation is never 0 and moves at each Open and each Close.
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>


namespace TcpIp {


// The table of an interface built with TcpListeners(count). Listeners is at most 16, since a handle keeps the index in a byte.
template <std::size_t Listeners>
class TcpListenerTable {
	static_assert(Listeners >= 1U && Listeners <= 16U, "TcpIp: a TCP listener table has 1 to 16 entries, since a handle keeps the index in a byte");

public:
	// One listener: its port, whether it is open, its generation, and the settings of its connections.
	struct Entry {
		uint16 localPort = 0U;
		uint16 generation = 0U;
		bool open = false;
		TcpListenerSettings settings;
	};


	// The index that FindPort and FindFree return when none matches. It is also the number of entries.
	static constexpr std::size_t noListener = Listeners;

	std::array<Entry, Listeners> entries{};


	// The index of the open listener on the port, or noListener.
	std::size_t FindPort(uint16 port) const {
		for (std::size_t index = 0U; index < Listeners; index++) {
			if (entries[index].open && entries[index].localPort == port) {
				return index;
			}
		}

		return noListener;
	}


	bool PortInUse(uint16 port) const {
		return FindPort(port) != noListener;
	}


	// The index of a closed entry, or noListener when every entry is open.
	std::size_t FindFree() const {
		for (std::size_t index = 0U; index < Listeners; index++) {
			if (!entries[index].open) {
				return index;
			}
		}

		return noListener;
	}


	// Opens the closed entry at index on port, with the settings, and returns its handle. The caller has checked the port and the index.
	TcpListener Open(std::size_t index, uint16 port, const TcpListenerSettings& settings) {
		Entry& entry = entries[index];
		entry.localPort = port;
		entry.settings = settings;
		entry.open = true;
		entry.generation = NextGeneration(entry.generation);
		TcpListener handle;
		handle.index = static_cast<uint8>(index);
		handle.generation = entry.generation;
		return handle;
	}


	// The entry of a live handle, or nullptr when the handle is stale, invalid, or names a closed entry.
	const Entry* Resolve(TcpListener listener) const {
		if (listener.index >= Listeners) {
			return nullptr;
		}

		const Entry& entry = entries[listener.index];
		if (!entry.open || entry.generation != listener.generation) {
			return nullptr;
		}

		return &entry;
	}


	// Closes the entry of a live handle, so the handle is stale from now on. False for a stale handle, which changes nothing.
	bool Close(TcpListener listener) {
		if (Resolve(listener) == nullptr) {
			return false;
		}

		Entry& entry = entries[listener.index];
		entry.open = false;
		entry.generation = NextGeneration(entry.generation);
		return true;
	}


private:
	// The next generation: 1 to 65535, and 0 is skipped.
	static uint16 NextGeneration(uint16 generation) {
		uint16 next = static_cast<uint16>(generation + 1U);
		if (next == 0U) {
			next = 1U;
		}

		return next;
	}
};


// The table of an interface without TcpListeners(): no storage, since the member is [[no_unique_address]].
struct NoTcpListenerTable {
};


}
