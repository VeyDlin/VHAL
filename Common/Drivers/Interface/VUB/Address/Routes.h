#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>

namespace VUB {


// The route table of a stack with two or more ports (design 4.2): for each address, the port its last arrival came in on and the time
// it was heard. A route is learned from arrivals only, so a moved peer's first packet may be dropped until it sends again. A fresh
// route stays on its port: an arrival from another port neither moves it nor refreshes it, so a route moves only after its idle time
// has passed or its port went down, and a legitimate move waits at most IdleUs. A full table learns a new address only into an idle
// entry; with every route fresh the address is not learned, and the replies to it go out as an unknown unicast does. With IdleUs, a
// route not heard for IdleUs is not found; 0 keeps a route until its port goes down. The times are in the clock's unit, microseconds.
template<std::size_t Width, std::size_t Entries, uint32 IdleUs = 0>
class Routes {
public:
	static constexpr std::size_t addressBytes = Width;
	static constexpr std::size_t routeCount = Entries;
	static constexpr uint32 idleUs = IdleUs;


	// Learns an arrival: the entry for the address takes the port and the time. A route that is fresh stays on its port; only an idle
	// route takes the arrival port. An address of another width is ignored.
	void Learn(std::span<const uint8> address, uint8 port, uint32 now) {
		if (address.size() != Width) {
			return;
		}

		std::size_t index = IndexOf(address);
		if (index != Entries) {
			if (Expired(index, now)) {
				ports[index] = port;
				heard[index] = now;
			} else if (ports[index] == port) {
				heard[index] = now;
			}

			return;
		}

		index = FreeOrIdle(now);
		if (index == Entries) {
			return;
		}

		for (std::size_t byte = 0; byte < Width; byte++) {
			table[index][byte] = address[byte];
		}

		used[index] = true;
		ports[index] = port;
		heard[index] = now;
	}


	// The port of the address. notFound when no route is known for it, or the route has been idle for IdleUs.
	Result<uint8> Find(std::span<const uint8> address, uint32 now) const {
		if (address.size() != Width) {
			return ResultStatus::notFound;
		}

		std::size_t index = IndexOf(address);
		if (index == Entries || Expired(index, now)) {
			return ResultStatus::notFound;
		}

		return ports[index];
	}


	// Clears every route whose port is the given port. The other routes stay.
	void PortDown(uint8 port) {
		for (std::size_t index = 0; index < Entries; index++) {
			if (used[index] && ports[index] == port) {
				used[index] = false;
			}
		}
	}


private:
	std::size_t IndexOf(std::span<const uint8> address) const {
		for (std::size_t index = 0; index < Entries; index++) {
			if (!used[index]) {
				continue;
			}

			bool same = true;
			for (std::size_t byte = 0; byte < Width && same; byte++) {
				same = table[index][byte] == address[byte];
			}

			if (same) {
				return index;
			}
		}

		return Entries;
	}


	// The first free entry; when none is free, the idle entry heard longest ago; Entries when every entry is fresh.
	std::size_t FreeOrIdle(uint32 now) const {
		std::size_t oldest = Entries;
		for (std::size_t index = 0; index < Entries; index++) {
			if (!used[index]) {
				return index;
			}

			if (Expired(index, now) && (oldest == Entries || heard[index] < heard[oldest])) {
				oldest = index;
			}
		}

		return oldest;
	}


	bool Expired(std::size_t index, uint32 now) const {
		if (IdleUs == 0) {
			return false;
		}

		return now - heard[index] >= IdleUs;
	}


	uint8 table[Entries][Width] = {};
	uint8 ports[Entries] = {};
	uint32 heard[Entries] = {};
	bool used[Entries] = {};
};

}
