#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>

namespace VUB {


// The route table of a stack with two or more ports (design 4.2): for each address, the port its last arrival came in on and the time
// it was heard. A route is learned from arrivals only, so a moved peer's first packet may be dropped until it sends again. A full table
// takes a new address in place of the entry heard longest ago. With IdleMs, a route not heard for IdleMs is not found; 0 keeps a route
// until it is replaced or its port goes down.
template<std::size_t Width, std::size_t Entries, uint32 IdleMs = 0>
class Routes {
public:
	static constexpr std::size_t addressBytes = Width;
	static constexpr std::size_t routeCount = Entries;
	static constexpr uint32 idleMs = IdleMs;


	// Learns an arrival: the entry for the address takes the port and the time. An address of another width is ignored.
	void Learn(std::span<const uint8> address, uint8 port, uint32 now) {
		if (address.size() != Width) {
			return;
		}

		std::size_t index = IndexOf(address);
		if (index == Entries) {
			index = FreeOrOldest();
			for (std::size_t byte = 0; byte < Width; byte++) {
				table[index][byte] = address[byte];
			}

			used[index] = true;
		}

		ports[index] = port;
		heard[index] = now;
	}


	// The port of the address. notFound when no route is known for it, or the route has been idle for IdleMs.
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


	// The first free entry; when none is free, the entry heard longest ago.
	std::size_t FreeOrOldest() const {
		std::size_t oldest = 0;
		for (std::size_t index = 0; index < Entries; index++) {
			if (!used[index]) {
				return index;
			}

			if (heard[index] < heard[oldest]) {
				oldest = index;
			}
		}

		return oldest;
	}


	bool Expired(std::size_t index, uint32 now) const {
		if (IdleMs == 0) {
			return false;
		}

		return now - heard[index] >= IdleMs;
	}


	uint8 table[Entries][Width] = {};
	uint8 ports[Entries] = {};
	uint32 heard[Entries] = {};
	bool used[Entries] = {};
};

}
