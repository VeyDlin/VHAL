#pragma once
#include <Drivers/Interface/VUB/Address/Contract.h>
#include <Drivers/Interface/VUB/Address/Values.h>
#include <Drivers/Interface/VUB/Meta.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


namespace VUB {


// The built-in address block (design 3.1, 4.2, 4.3, 5.1). The options are template arguments: Ttl adds the count byte, Broadcast adds the
// flags byte with the all-ones address and the mask form, Forward lets the block return forward verdicts (it needs Ttl), Learn enters an
// unknown source addressed to this node, TtlStart is the count of an own packet (16 by design), and IdleMs frees a peer that has been
// silent that long (0: no expiry). The header of a packet is flags (Broadcast), count (Ttl), destination, source, and the mask (a mask
// packet only).
template<std::size_t Width, std::size_t Entries, bool Ttl = false, bool Broadcast = false, bool Forward = false, bool Learn = false, uint8 TtlStart = 16, uint32 IdleMs = 0>
class Address {
public:
	static constexpr std::size_t addressBytes = Width;
	static constexpr std::size_t peerCount = Entries;
	static constexpr std::size_t header = 2 * Width + (Ttl ? 1 : 0) + (Broadcast ? 1 + Width : 0);
	static constexpr uint32 fingerprint = (static_cast<uint32>(Width) << 24) | (static_cast<uint32>(Entries) << 16) | (Ttl ? 0x01u : 0u) | (Broadcast ? 0x02u : 0u) | (Forward ? 0x04u : 0u) | (Learn ? 0x08u : 0u);
	static constexpr bool forwards = Forward;
	static constexpr bool hasCount = Ttl;
	static constexpr uint8 ttlStart = TtlStart;
	static constexpr bool learns = Learn;
	static constexpr uint8 noPeer = 255;

	// The busy predicate of Expire: true when a layer above has open state for the peer (design 2.2, item E).
	using Busy = bool (*)(uint8 peer);


	// The handle of Peers(): enters and forgets nodes by address and by reference. Everyone is the all-ones target (Broadcast only).
	class Handle {
	public:
		explicit Handle(Address& owner) : block(owner) {}


		// Enters a node and returns its reference. busy when the table is full; invalidParameter for an address already used.
		Result<PeerRef<Width>> Add(const Node<Width>& node) {
			Result<uint8> index = block.Add(std::span<const uint8>(node.address));
			if (index.IsErr()) {
				return index.Error();
			}

			return block.RefOf(index.Value());
		}


		// Frees the entry the reference names. notFound when no entry holds the reference's address.
		ResultStatus Forget(const PeerRef<Width>& ref) {
			Result<uint8> index = block.IndexOf(ref);
			if (index.IsErr()) {
				return index.Error();
			}

			return block.Remove(index.Value());
		}


		PeerRef<Width> Everyone() const requires (Broadcast) {
			PeerRef<Width> everyone{noPeer, {}};
			everyone.address.address.fill(0xFF);
			return everyone;
		}


	private:
		Address& block;
	};


private:
	uint8 table[Entries][Width] = {};
	bool used[Entries] = {};
	bool heardSet[Entries] = {};
	uint32 heardUs[Entries] = {};
	uint8 own[Width] = {};


	static constexpr bool Check() {
		Require<"VUB: an address of width 0 is a chain without .Address: remove the Address block">(Width >= 1);
		Require<"VUB: an address is at most 12 bytes">(Width <= 12);
		Require<"VUB: the peer table is 1 to 254 entries: 255 is the no-peer index">(Entries >= 1 && Entries <= 254);
		Require<"VUB: Forward() needs Ttl(): a ring of forwarders would not end">(!Forward || Ttl);
		return true;
	}


public:
	static constexpr bool checked = Check();


public:
	// Writes the header for meta.peer (destination) and meta.reach, then the payload. A mask reach is not sent by this block.
	Result<std::size_t> Add(const AddressMeta& meta, std::span<const uint8> in, std::span<uint8> out) {
		if (meta.reach == Reach::mask) {
			return ResultStatus::notSupported;
		}

		if (meta.reach == Reach::everyone && !Broadcast) {
			return ResultStatus::notSupported;
		}

		const bool everyone = meta.reach == Reach::everyone;
		if (!everyone && (meta.peer >= Entries || !used[meta.peer])) {
			return ResultStatus::notFound;
		}

		const std::size_t length = HeaderLength(false) + in.size();
		if (out.size() < length) {
			return ResultStatus::busy;
		}

		std::size_t at = 0;
		if constexpr (Broadcast) {
			out[at] = 0;
			at++;
		}

		if constexpr (Ttl) {
			out[at] = TtlStart;
			at++;
		}

		for (std::size_t i = 0; i < Width; i++) {
			out[at + i] = everyone ? 0xFF : table[meta.peer][i];
		}

		at += Width;
		for (std::size_t i = 0; i < Width; i++) {
			out[at + i] = own[i];
		}

		at += Width;
		for (std::size_t i = 0; i < in.size(); i++) {
			out[at + i] = in[i];
		}

		return length;
	}


	// The verdict and the header length of one received packet (design 3.2, rows 2 to 10; the echo test is the hop's, row 1).
	Result<Arrival> Read(uint8 port, std::span<const uint8> packet, uint32 nowUs) {
		(void)port;
		Arrival arrival;
		std::size_t flagsAt = 0;
		uint8 flags = 0;
		if constexpr (Broadcast) {
			if (packet.empty()) {
				return arrival;
			}

			flags = packet[0];
			if ((flags & 0xFE) != 0) {
				return arrival;
			}

			flagsAt = 1;
		}

		const bool maskForm = (flags & 0x01) != 0;
		[[maybe_unused]] const std::size_t countAt = flagsAt;
		const std::size_t destinationAt = flagsAt + (Ttl ? 1 : 0);
		const std::size_t sourceAt = destinationAt + Width;
		const std::size_t maskAt = sourceAt + Width;
		const std::size_t consumed = maskAt + (maskForm ? Width : 0);
		if (packet.size() < consumed) {
			return arrival;
		}

		const std::span<const uint8> destination = packet.subspan(destinationAt, Width);
		const std::span<const uint8> source = packet.subspan(sourceAt, Width);
		const std::span<const uint8> mask = packet.subspan(maskAt, maskForm ? Width : 0);
		if (AllOnes(source)) {
			return arrival;
		}

		if (EqualBytes(source, own)) {
			return arrival;
		}

		uint8 count = 0;
		if constexpr (Ttl) {
			count = packet[countAt];
			arrival.ttl = count;
		}

		const bool canForward = Forward && count > 0;
		Verdict verdict = Verdict::drop;
		Reach reach = Reach::own;
		std::size_t taken = consumed;
		if (!maskForm && EqualBytes(destination, own)) {
			verdict = Verdict::own;
		} else if (!maskForm && Broadcast && AllOnes(destination)) {
			reach = Reach::everyone;
			verdict = canForward ? Verdict::ownAndForward : Verdict::own;
		} else if (maskForm && MaskMatches(destination, mask)) {
			reach = Reach::mask;
			verdict = canForward ? Verdict::ownAndForward : Verdict::own;
		} else if (canForward) {
			verdict = Verdict::forward;
			taken = 0;
		}

		if (verdict == Verdict::drop) {
			return arrival;
		}

		uint8 peer = PeerIndex(source);
		if (verdict == Verdict::own && peer == noPeer && Learn) {
			const uint8 slot = FreeIndex();
			if (slot == noPeer) {
				return arrival;
			}

			Enter(slot, source);
			peer = slot;
		}

		if (peer != noPeer && (verdict == Verdict::own || verdict == Verdict::ownAndForward)) {
			heardUs[peer] = nowUs;
			heardSet[peer] = true;
		}

		arrival.consumed = taken;
		arrival.peer = peer;
		arrival.verdict = verdict;
		arrival.reach = reach;
		arrival.source = source;
		arrival.destination = destination;
		return arrival;
	}


	// Lowers the count of a packet being forwarded, in place (design 2.2): the count byte is at offset 1 with Broadcast, else 0. A count
	// above this node's start value is lowered to it first, so a received header cannot buy more hops than this node's configuration allows.
	void Forwarded(std::span<uint8> packet) {
		if constexpr (Ttl) {
			const std::size_t countAt = Broadcast ? 1 : 0;
			if (packet.size() > countAt) {
				uint8 count = packet[countAt];
				if (count > TtlStart) {
					count = TtlStart;
				}

				if (count > 0) {
					count--;
				}

				packet[countAt] = count;
			}
		}
	}


	Result<uint8> PeerOf(std::span<const uint8> address) const {
		if (address.size() != Width) {
			return ResultStatus::notFound;
		}

		const uint8 peer = PeerIndex(address);
		if (peer == noPeer) {
			return ResultStatus::notFound;
		}

		return peer;
	}


	Result<std::span<const uint8>> AddressOf(uint8 peer) const {
		if (peer >= Entries || !used[peer]) {
			return ResultStatus::notFound;
		}

		return std::span<const uint8>(table[peer], Width);
	}


	// Enters a peer. A used address is invalidParameter; a full table is busy.
	Result<uint8> Add(std::span<const uint8> address) {
		if (address.size() != Width || AllOnes(address) || PeerIndex(address) != noPeer) {
			return ResultStatus::invalidParameter;
		}

		const uint8 slot = FreeIndex();
		if (slot == noPeer) {
			return ResultStatus::busy;
		}

		Enter(slot, address);
		return slot;
	}


	ResultStatus Remove(uint8 peer) {
		if (peer >= Entries || !used[peer]) {
			return ResultStatus::notFound;
		}

		used[peer] = false;
		return ResultStatus::ok;
	}


	Handle Peers() {
		return Handle(*this);
	}


	// The index a reference names: the hinted entry when it is in use with the reference's address, else the entry that holds the
	// address, else notFound. A removed node has no entry, so a reference to it is refused.
	Result<uint8> IndexOf(const PeerRef<Width>& ref) const {
		const std::span<const uint8> address(ref.address.address);
		if (ref.index < Entries && used[ref.index] && EqualBytes(std::span<const uint8>(table[ref.index], Width), address)) {
			return ref.index;
		}

		const uint8 peer = PeerIndex(address);
		if (peer == noPeer) {
			return ResultStatus::notFound;
		}

		return peer;
	}


	// Frees one idle peer per call, or returns noPeer when none is freed. A peer with no heard time yet starts its idle time at the first
	// call. A busy peer is kept (item E). With IdleMs 0 nothing expires.
	Result<uint8> Expire(uint32 nowUs, Busy busy) {
		if constexpr (IdleMs == 0) {
			(void)nowUs;
			(void)busy;
			return noPeer;
		} else {
			const uint32 idleUs = IdleMs * 1000u;
			for (uint8 peer = 0; peer < Entries; peer++) {
				if (!used[peer]) {
					continue;
				}

				if (!heardSet[peer]) {
					heardUs[peer] = nowUs;
					heardSet[peer] = true;
					continue;
				}

				if (nowUs - heardUs[peer] < idleUs) {
					continue;
				}

				if (busy != nullptr && busy(peer)) {
					continue;
				}

				used[peer] = false;
				return peer;
			}

			return noPeer;
		}
	}


	Result<std::span<const uint8>> Own() const {
		return std::span<const uint8>(own, Width);
	}


	ResultStatus SetOwn(std::span<const uint8> address) {
		if (address.size() != Width || AllOnes(address)) {
			return ResultStatus::invalidParameter;
		}

		for (std::size_t i = 0; i < Width; i++) {
			own[i] = address[i];
		}

		return ResultStatus::ok;
	}


private:
	static constexpr std::size_t HeaderLength(bool withMask) {
		return (Broadcast ? 1 : 0) + (Ttl ? 1 : 0) + 2 * Width + (withMask ? Width : 0);
	}


	static bool AllOnes(std::span<const uint8> bytes) {
		for (uint8 byte : bytes) {
			if (byte != 0xFF) {
				return false;
			}
		}

		return true;
	}


	static bool EqualBytes(std::span<const uint8> left, std::span<const uint8> right) {
		if (left.size() != right.size()) {
			return false;
		}

		for (std::size_t i = 0; i < left.size(); i++) {
			if (left[i] != right[i]) {
				return false;
			}
		}

		return true;
	}


	bool MaskMatches(std::span<const uint8> value, std::span<const uint8> mask) const {
		for (std::size_t i = 0; i < Width; i++) {
			if ((own[i] & mask[i]) != (value[i] & mask[i])) {
				return false;
			}
		}

		return true;
	}


	PeerRef<Width> RefOf(uint8 peer) const {
		PeerRef<Width> ref{peer, {}};
		for (std::size_t byte = 0; byte < Width; byte++) {
			ref.address.address[byte] = table[peer][byte];
		}

		return ref;
	}


	uint8 PeerIndex(std::span<const uint8> address) const {
		for (uint8 peer = 0; peer < Entries; peer++) {
			if (used[peer] && EqualBytes(std::span<const uint8>(table[peer], Width), address)) {
				return peer;
			}
		}

		return noPeer;
	}


	uint8 FreeIndex() const {
		for (uint8 peer = 0; peer < Entries; peer++) {
			if (!used[peer]) {
				return peer;
			}
		}

		return noPeer;
	}


	// A new entry has no heard time yet: Read sets it for a learned peer, Expire for a peer added with Add.
	void Enter(uint8 peer, std::span<const uint8> address) {
		for (std::size_t i = 0; i < Width; i++) {
			table[peer][i] = address[i];
		}

		used[peer] = true;
		heardUs[peer] = 0;
		heardSet[peer] = false;
	}
};


}
