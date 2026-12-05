#pragma once
#include <Drivers/Interface/VUB/Meta.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>
#include <cstddef>
#include <span>
#include <type_traits>


namespace VUB {


// What an address block decides about a received packet. own: delivered up, the header removed. forward: not for this node; forwarded
// on the other ports and not delivered. ownAndForward: delivered up and forwarded (a broadcast, a mask). ignore: not for this node and
// not an error (another slave's packet on a bus); not counted. drop: refused; counted under the layer error.
enum class Verdict : uint8 {
	own,
	forward,
	ownAndForward,
	ignore,
	drop
};


// What an address block returns for one received packet. consumed is the number of header bytes taken from the front of the packet,
// 0 is allowed. peer is the table index of the sender, 255 for a source that is not in the table. ttl is the count the packet arrived
// with, when the block carries a count (the Ttl kind); a block without one leaves it zero. source is the sender's address and
// destination the destination's bytes (the mask value for a mask); both are views into the packet or into the block's table.
struct Arrival {
	std::size_t consumed = 0;
	uint8 peer = 255;
	uint8 ttl = 0;
	Verdict verdict = Verdict::drop;
	Reach reach = Reach::own;
	std::span<const uint8> source;
	std::span<const uint8> destination;
};


// The required members of an address block, one concept each. A member that is missing, or has another shape, fails its concept.
template<typename Block>
concept HasConstantHeader = requires {
	std::integral_constant<std::size_t, Block::header>{};
};


template<typename Block>
concept HasPeerCount = requires {
	{ Block::peerCount } -> std::convertible_to<std::size_t>;
};


template<typename Block>
concept HasAddressBytes = requires {
	{ Block::addressBytes } -> std::convertible_to<std::size_t>;
};


template<typename Block>
concept HasFingerprint = requires {
	{ Block::fingerprint } -> std::convertible_to<uint32>;
};


template<typename Block>
concept HasAddMeta = requires(Block& block, const AddressMeta& meta, std::span<const uint8> in, std::span<uint8> out) {
	{ block.Add(meta, in, out) } -> std::same_as<Result<std::size_t>>;
};


template<typename Block>
concept HasRead = requires(Block& block, uint8 port, std::span<const uint8> packet, uint32 nowUs) {
	{ block.Read(port, packet, nowUs) } -> std::same_as<Result<Arrival>>;
};


template<typename Block>
concept HasPeerOf = requires(const Block& block, std::span<const uint8> address) {
	{ block.PeerOf(address) } -> std::same_as<Result<uint8>>;
};


template<typename Block>
concept HasAddressOf = requires(const Block& block, uint8 peer) {
	{ block.AddressOf(peer) } -> std::same_as<Result<std::span<const uint8>>>;
};


template<typename Block>
concept HasAddTable = requires(Block& block, std::span<const uint8> address) {
	{ block.Add(address) } -> std::same_as<Result<uint8>>;
};


template<typename Block>
concept HasRemove = requires(Block& block, uint8 peer) {
	{ block.Remove(peer) } -> std::same_as<ResultStatus>;
};


template<typename Block>
concept HasOwn = requires(const Block& block) {
	{ block.Own() } -> std::same_as<Result<std::span<const uint8>>>;
};


template<typename Block>
concept HasSetOwn = requires(Block& block, std::span<const uint8> own) {
	{ block.SetOwn(own) } -> std::same_as<ResultStatus>;
};


// The optional member PortDown(port): the stack calls it when the link of that port goes down, ahead of clearing the port's routes
// (design 4.7). A block without it compiles and pays nothing.
template<typename Block>
concept HasPortDown = requires(Block& block, uint8 port) {
	block.PortDown(port);
};


// The peer table has 1 to 254 entries: 255 is the no-peer index. False when the block has no peerCount.
template<typename Block>
constexpr bool PeerCountInRange() {
	if constexpr (HasPeerCount<Block>) {
		return Block::peerCount >= 1 && Block::peerCount <= 254;
	} else {
		return false;
	}
}


// Checks the required members of an address block in the order of the contract. A block that lacks one, or has it in another shape,
// fails with that member's message. Each check is a constant expression: the block's Add(meta, in, out) and the others are only
// named, never called.
template<typename Block>
constexpr bool CheckAddressBlock() {
	Require<"VUB: an address block needs a constant header: the packet bound is computed from it">(HasConstantHeader<Block>);
	Require<"VUB: an address block needs peerCount, 1 to 254 (255 is the no-peer index)">(PeerCountInRange<Block>());
	Require<"VUB: an address block needs addressBytes: the route table keys on it">(HasAddressBytes<Block>);
	Require<"VUB: an address block needs a fingerprint (stage 6 sums it)">(HasFingerprint<Block>);
	Require<"VUB: an address block needs Add(meta, in, out) returning the length">(HasAddMeta<Block>);
	Require<"VUB: an address block needs Read(port, packet, nowUs) returning Arrival">(HasRead<Block>);
	Require<"VUB: an address block needs PeerOf(address)">(HasPeerOf<Block>);
	Require<"VUB: an address block needs AddressOf(peer)">(HasAddressOf<Block>);
	Require<"VUB: an address block needs Add(address) for its table (notSupported for a fixed one)">(HasAddTable<Block>);
	Require<"VUB: an address block needs Remove(peer) (notSupported for a fixed table)">(HasRemove<Block>);
	Require<"VUB: an address block needs Own(): the stack's address">(HasOwn<Block>);
	Require<"VUB: an address block needs SetOwn(address)">(HasSetOwn<Block>);
	return true;
}


}
