#pragma once
#include <Drivers/Interface/VUB/Address/Contract.h>
#include <Drivers/Interface/VUB/Meta.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


// Two user address blocks written against the contract (design 2.4). They exist for the tests only (A4): the built-in block is
// Address/Address.h. Block A is a polled master and its slaves with one address byte in both directions, the slave side included.
// Block B is a fixed table of peers; the design keeps the table in flash, and the test passes the list to the constructor instead.
namespace Poll {


// The master side: a table of up to Slaves slave addresses, one address byte in front of each packet.
template<std::size_t Slaves>
class MasterSlaves {
public:
	static constexpr std::size_t header = 1;
	static constexpr std::size_t addressBytes = 1;
	static constexpr std::size_t peerCount = Slaves;
	static constexpr uint32 fingerprint = 0x504F4C31;


private:
	std::array<uint8, Slaves> slaves{};
	std::array<bool, Slaves> used{};
	uint8 own = 0x00;
	static constexpr uint8 noPeer = 255;


public:
	Result<std::size_t> Add(const VUB::AddressMeta& meta, std::span<const uint8> in, std::span<uint8> out) {
		if (meta.reach != VUB::Reach::own) {
			return ResultStatus::notSupported;          // the master has no broadcast in this scheme
		}

		Result<std::span<const uint8>> address = AddressOf(meta.peer);
		if (address.IsErr()) {
			return ResultStatus::notFound;
		}

		if (out.size() < header + in.size()) {
			return ResultStatus::invalidParameter;
		}

		out[0] = address.Value()[0];                     // the slave's address: k, the request to slave k
		std::copy(in.begin(), in.end(), out.begin() + header);
		return header + in.size();
	}


	Result<VUB::Arrival> Read(uint8 port, std::span<const uint8> packet, uint32 nowUs) {
		(void)port;
		(void)nowUs;
		if (packet.size() < header) {
			return ResultStatus::invalidData;            // refused: counted under the layer error
		}

		VUB::Arrival arrival;
		arrival.consumed = header;
		arrival.reach = VUB::Reach::own;
		arrival.source = packet.first(1);                // the slave's address
		arrival.destination = {};                        // the master's own address is not on the wire: no destination bytes
		Result<uint8> peer = PeerOf(packet.first(1));
		if (peer.IsOk()) {
			arrival.peer = peer.Value();
			arrival.verdict = VUB::Verdict::own;
		} else {
			arrival.peer = noPeer;
			arrival.verdict = VUB::Verdict::ignore;      // a slave not in the table: not ours, not an error
		}

		return arrival;
	}


	Result<uint8> PeerOf(std::span<const uint8> address) const {
		if (address.size() != addressBytes) {
			return ResultStatus::notFound;
		}

		for (std::size_t index = 0; index < Slaves; index++) {
			if (used[index] && slaves[index] == address[0]) {
				return static_cast<uint8>(index);
			}
		}

		return ResultStatus::notFound;
	}


	Result<std::span<const uint8>> AddressOf(uint8 peer) const {
		if (peer >= Slaves || !used[peer]) {
			return ResultStatus::notFound;
		}

		return std::span<const uint8>(&slaves[peer], 1);
	}


	Result<uint8> Add(std::span<const uint8> address) {
		if (address.size() != addressBytes || address[0] == 0x00 || address[0] == 0xFF) {
			return ResultStatus::invalidParameter;       // 0x00 is the master's name on the slave side; 0xFF is the broadcast
		}

		if (PeerOf(address).IsOk()) {
			return ResultStatus::invalidParameter;       // item F: this address is already in the table
		}

		for (std::size_t index = 0; index < Slaves; index++) {
			if (!used[index]) {
				slaves[index] = address[0];
				used[index] = true;
				return static_cast<uint8>(index);
			}
		}

		return ResultStatus::busy;
	}


	ResultStatus Remove(uint8 peer) {
		if (peer >= Slaves || !used[peer]) {
			return ResultStatus::notFound;
		}

		used[peer] = false;
		return ResultStatus::ok;
	}


	Result<std::span<const uint8>> Own() const {
		return std::span<const uint8>(&own, 1);          // a master has no address of its own on the wire
	}


	ResultStatus SetOwn(std::span<const uint8> address) {
		(void)address;
		return ResultStatus::notSupported;
	}
};


// The slave side: one entry, the master, whose index is 0. The slave's address is its one byte, in both directions.
class Slave {
public:
	static constexpr std::size_t header = 1;
	static constexpr std::size_t addressBytes = 1;
	static constexpr std::size_t peerCount = 1;
	static constexpr uint32 fingerprint = 0x504F4C32;


private:
	uint8 own = 0x01;
	static constexpr uint8 masterName = 0x00;


public:
	Result<std::size_t> Add(const VUB::AddressMeta& meta, std::span<const uint8> in, std::span<uint8> out) {
		if (meta.reach != VUB::Reach::own) {
			return ResultStatus::notSupported;          // item G: a slave sends to the master only; no broadcast
		}

		if (out.size() < header + in.size()) {
			return ResultStatus::invalidParameter;
		}

		out[0] = own;                                    // the slave's own address: the master reads it as the slave's name
		std::copy(in.begin(), in.end(), out.begin() + header);
		return header + in.size();
	}


	Result<VUB::Arrival> Read(uint8 port, std::span<const uint8> packet, uint32 nowUs) {
		(void)port;
		(void)nowUs;
		if (packet.size() < header) {
			return ResultStatus::invalidData;
		}

		VUB::Arrival arrival;
		arrival.consumed = header;
		arrival.source = std::span<const uint8>(&masterName, 1);   // item G: the source is the master, 0x00
		arrival.destination = packet.first(1);                      // the byte is the slave's address (its own or 0xFF)
		if (packet[0] == 0xFF) {
			arrival.reach = VUB::Reach::everyone;
			arrival.verdict = VUB::Verdict::own;        // a broadcast to all slaves: delivered, not forwarded
		} else if (packet[0] == own) {
			arrival.reach = VUB::Reach::own;
			arrival.verdict = VUB::Verdict::own;
		} else {
			arrival.verdict = VUB::Verdict::ignore;     // another slave's request on a shared line: not an error
			return arrival;
		}

		arrival.peer = 0;                               // the master is the slave's only peer
		return arrival;
	}


	Result<uint8> PeerOf(std::span<const uint8> address) const {
		if (address.size() == 1 && address[0] == masterName) {
			return static_cast<uint8>(0);
		}

		return ResultStatus::notFound;
	}


	Result<std::span<const uint8>> AddressOf(uint8 peer) const {
		if (peer != 0) {
			return ResultStatus::notFound;
		}

		return std::span<const uint8>(&masterName, 1);   // 0x00
	}


	Result<uint8> Add(std::span<const uint8> address) {
		(void)address;
		return ResultStatus::notSupported;
	}


	ResultStatus Remove(uint8 peer) {
		(void)peer;
		return ResultStatus::notSupported;
	}


	Result<std::span<const uint8>> Own() const {
		return std::span<const uint8>(&own, 1);
	}


	ResultStatus SetOwn(std::span<const uint8> address) {
		if (address.size() != 1 || address[0] == 0x00 || address[0] == 0xFF) {
			return ResultStatus::invalidParameter;
		}

		own = address[0];
		return ResultStatus::ok;
	}
};


// Block B: a fixed table of peers, known when the node is built. The header is two bytes, destination then source. Add and Remove are
// not supported, so no freed index ever reaches the stack.
template<std::size_t Count>
class FlashPeers {
public:
	static constexpr std::size_t header = 2;
	static constexpr std::size_t addressBytes = 1;
	static constexpr std::size_t peerCount = Count;
	static constexpr uint32 fingerprint = 0x46505231;


private:
	std::array<uint8, Count> table{};
	uint8 own = 0x01;
	static constexpr uint8 noPeer = 255;


public:
	explicit FlashPeers(std::array<uint8, Count> entries) : table(entries) {
	}


	Result<std::size_t> Add(const VUB::AddressMeta& meta, std::span<const uint8> in, std::span<uint8> out) {
		if (meta.peer >= Count) {
			return ResultStatus::notFound;
		}

		if (out.size() < header + in.size()) {
			return ResultStatus::invalidParameter;
		}

		out[0] = table[meta.peer];                        // destination: the table entry's address
		out[1] = own;                                     // source: this node
		std::copy(in.begin(), in.end(), out.begin() + header);
		return header + in.size();
	}


	Result<VUB::Arrival> Read(uint8 port, std::span<const uint8> packet, uint32 nowUs) {
		(void)port;
		(void)nowUs;
		if (packet.size() < header) {
			return ResultStatus::invalidData;
		}

		VUB::Arrival arrival;
		if (packet[0] != own && packet[0] != 0xFF) {
			arrival.verdict = VUB::Verdict::ignore;       // not for this node: not an error
			return arrival;
		}

		arrival.consumed = header;
		arrival.reach = packet[0] == 0xFF ? VUB::Reach::everyone : VUB::Reach::own;
		arrival.verdict = VUB::Verdict::own;
		arrival.source = packet.subspan(1, 1);
		arrival.destination = packet.first(1);
		Result<uint8> peer = PeerOf(arrival.source);
		arrival.peer = peer.IsOk() ? peer.Value() : noPeer;   // an unknown source: 255, as the contract says
		return arrival;
	}


	Result<uint8> PeerOf(std::span<const uint8> address) const {
		if (address.size() != addressBytes) {
			return ResultStatus::notFound;
		}

		for (std::size_t index = 0; index < Count; index++) {
			if (table[index] == address[0]) {
				return static_cast<uint8>(index);
			}
		}

		return ResultStatus::notFound;
	}


	Result<std::span<const uint8>> AddressOf(uint8 peer) const {
		if (peer >= Count) {
			return ResultStatus::notFound;
		}

		return std::span<const uint8>(&table[peer], 1);
	}


	Result<uint8> Add(std::span<const uint8> address) {
		(void)address;
		return ResultStatus::notSupported;
	}


	ResultStatus Remove(uint8 peer) {
		(void)peer;
		return ResultStatus::notSupported;
	}


	Result<std::span<const uint8>> Own() const {
		return std::span<const uint8>(&own, 1);
	}


	ResultStatus SetOwn(std::span<const uint8> address) {
		if (address.size() != 1 || address[0] == 0xFF) {
			return ResultStatus::invalidParameter;
		}

		own = address[0];
		return ResultStatus::ok;
	}
};


}
