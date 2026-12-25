#pragma once
#include <Protocols/Vub/Blocks.h>
#include <Protocols/Vub/Builder.h>
#include <Protocols/Vub/LinkTraits.h>
#include <Protocols/Vub/Meta.h>
#include <Utilities/CompileTime/BuilderFunction.h>
#include <Utilities/CompileTime/TypeList.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <tuple>
#include <type_traits>
#include <utility>

namespace Vub {


// The options that have a concurrent member: a layer that reads the chain's Concurrent() flag has one.
template<typename Options>
concept HasConcurrentMember = requires(Options& options) {
	options.concurrent;
};


// The options that have an ownerBelow member: a layer that works with and without the owner of its outcomes reads there whether the block
// below it takes the owner (ownerOptional on the layer).
template<typename Options>
concept HasOwnerBelowMember = requires(Options& options) {
	options.ownerBelow;
};


// A block that takes the owner of the layer above it: its Options can be wired with OwnedBy<Above>.
template<typename Block, typename Above>
concept TakesOwnerOf = requires(typename Block::Options options) {
	Block::template OwnedBy<Above>(options);
};


// A block that counts resends and peer restarts, as Reliable does when it is Counted().
template<typename Block>
concept ReportsCounts = requires(const Block& block) {
	block.Resends();
	block.PeerRestarts();
};


// A block that resends its packets when the connection returns, because the layer above asks whether they are still wanted (Reliable with
// DeliveryWanted above it). The stack marks the copies it queues for it, and drops the marked copies when the connection returns.
template<typename Block>
concept ResendsWanted = requires {
	requires Block::resendsWanted;
};


// The options of entry Index of a chain, with what the chain gives them: a layer whose options have a concurrent member gets the chain's
// Concurrent() flag, and one whose options have an ownerBelow member gets whether the block below it takes the owner of a layer above it.
template<std::size_t Index, typename Chain>
constexpr typename std::tuple_element_t<Index, typename Chain::Tuple>::OptionsType WiredOptionsOf(const Chain& chain) {
	using Entry = std::tuple_element_t<Index, typename Chain::Tuple>;
	typename Entry::OptionsType value = EntryAt<Index>(chain.entries).options;
	if constexpr (Entry::kind == BlockKind::layer && HasOwnerBelowMember<decltype(value)>) {
		if constexpr (Index + 1 < std::tuple_size_v<typename Chain::Tuple>) {
			using Below = std::tuple_element_t<Index + 1, typename Chain::Tuple>;
			value.ownerBelow = TakesOwnerOf<typename Below::BlockType, typename Entry::BlockType>;
		}
	}

	if constexpr (Entry::kind == BlockKind::layer && HasConcurrentMember<decltype(value)>) {
		value.concurrent = chain.settings.concurrent;
	}

	if constexpr (Entry::kind == BlockKind::layer && requires { value.reorders; }) {
		value.reorders = Chain::ChainLinkTraits().reorders;
	}

	if constexpr (Entry::kind == BlockKind::layer && requires { value.hasTtl; value.ttlStart; }) {
		value.hasTtl = Chain::AddressHasTtl();
		value.ttlStart = Chain::AddressTtlStart();
	}

	return value;
}


// The options of a block below a layer that wants the owner of its outcomes: the block that declares OwnedBy takes the handlers of that
// layer. AboveStored is the type the stack stores for the layer above, since the owner is that object: a layer stored as its Configured
// alias is another type than the one in the chain.
template<typename Entry, typename AboveStored, bool AboveWantsOwner>
constexpr typename Entry::OptionsType OwnedOptionsOf(typename Entry::OptionsType value) {
	if constexpr (AboveWantsOwner && TakesOwnerOf<typename Entry::BlockType, AboveStored>) {
		value = Entry::BlockType::template OwnedBy<AboveStored>(value);
	}

	return value;
}


// Whether the framing of a chain uses time. Has is false when the chain has no framing, and Entry is then not read.
template<bool Has, typename Entry>
struct FramingUsesTime {
	static constexpr bool value = false;
};


template<typename Entry>
struct FramingUsesTime<true, Entry> {
	static constexpr bool value = Entry::BlockType::usesTime;
};


namespace Detail {


// The types and constants of a chain that its stack and its hop derive from Make. Make is a captureless lambda that returns the Builder of
// the chain. Each name here is the name the stack gives it, with the same value.
template<auto Make> requires BuilderFunction<Make>
struct ChainOf {
	using Builder = decltype(Make());
	using Tuple = typename Builder::Tuple;
	using LinkType = typename Builder::LinkType;
	using Policy = typename Builder::PolicyType;


	static constexpr Builder built = Make();
	static constexpr std::size_t count = Builder::count;


	// The stored type of the layer above entry Index, and whether it wants the owner of the outcomes below it. Entry 0 has no layer above.
	template<std::size_t Index, bool HasAbove = (Index > 0)>
	struct AboveStoredOf {
		using type = None;
		static constexpr bool wantsOwner = false;
	};


	template<std::size_t Index>
	struct AboveStoredOf<Index, true> {
		using type = typename StoredOf<std::tuple_element_t<Index - 1, Tuple>, WiredOptionsOf<Index - 1>(built)>::type;
		static constexpr bool wantsOwner = std::tuple_element_t<Index - 1, Tuple>::WantsOwner();
	};


	// The options of entry Index of the chain, as a constant value, with the chain's wiring (WiredOptionsOf) and the owner of the layer above
	// (OwnedOptionsOf).
	template<std::size_t Index>
	static constexpr typename std::tuple_element_t<Index, Tuple>::OptionsType OptionsAt = OwnedOptionsOf<
		std::tuple_element_t<Index, Tuple>,
		typename AboveStoredOf<Index>::type,
		AboveStoredOf<Index>::wantsOwner
	>(WiredOptionsOf<Index>(built));


	// The type stored for entry Index. A block that declares Configured is stored as that alias, with its options as constants; any other
	// block is stored as its Stored type and built from its options.
	template<std::size_t Index>
	using StoredAt = typename StoredOf<std::tuple_element_t<Index, Tuple>, OptionsAt<Index>>::type;


	// Whether a stored block makes bulk packets. The builder's entry reads the block's own makesBulk, which a configured layer does not
	// have (Transfers(n) sets it on the stored type), so the stack asks the stored type.
	template<typename Stored>
	static constexpr bool StoredMakesBulk() {
		if constexpr (requires { Stored::makesBulk; }) {
			return Stored::makesBulk;
		} else {
			return false;
		}
	}


	template<std::size_t... Index>
	static constexpr std::size_t CountBulk(std::index_sequence<Index...>) {
		return (std::size_t{0} + ... + (StoredMakesBulk<StoredAt<Index>>() ? std::size_t{1} : std::size_t{0}));
	}


	// The number of layers of the chain that make bulk packets, counted on the stored types.
	static constexpr std::size_t bulkCount = CountBulk(std::make_index_sequence<std::tuple_size_v<Tuple>>{});


	// The block stored for entry Index: a link is not stored, and a block that declares Configured is default-constructed, since its
	// options are in its type. Any other block is built from its options, which the chain wires for it.
	template<std::size_t Index>
	static constexpr StoredAt<Index> MakeStored() {
		using Entry = std::tuple_element_t<Index, Tuple>;
		if constexpr (Entry::kind == BlockKind::link) {
			return None{};
		} else if constexpr (ConfiguredEntry<Entry, OptionsAt<Index>>) {
			return StoredAt<Index>{};
		} else if constexpr (std::is_same_v<typename Entry::OptionsType, None>) {
			return typename Entry::BlockType{};
		} else {
			return typename Entry::BlockType(OptionsAt<Index>);
		}
	}


	template<std::size_t... Index>
	static constexpr std::tuple<StoredAt<Index>...> MakeStorageOf(std::index_sequence<Index...>) {
		return std::tuple<StoredAt<Index>...>(MakeStored<Index>()...);
	}


	// The stored blocks of the chain, in chain order: the blocks a stack or a hop keeps for its layers, transforms and framing.
	static constexpr auto MakeStorage() {
		return MakeStorageOf(std::make_index_sequence<count>{});
	}


	using Storage = decltype(MakeStorage());


	template<std::size_t... Index>
	static constexpr bool AnyResendsWanted(std::index_sequence<Index...>) {
		return (false || ... || ResendsWanted<StoredAt<Index>>);
	}


	// Whether a layer of the chain resends its packets when the connection returns (see ResendsWanted). A chain without one has no code for it.
	static constexpr bool resendsWanted = AnyResendsWanted(std::make_index_sequence<count>{});


	static constexpr LinkTraits linkTraits = Builder::ChainLinkTraits();
	static constexpr bool streamLink = Builder::IsStreamLink();
	static constexpr bool linkReports = linkTraits.reportsState;
	static constexpr bool linkReceives = ReceivingLink<LinkType>;
	static constexpr bool linkPolled = PollingLink<LinkType>;
	static constexpr bool peersReport = Builder::PeersReport();
	static constexpr bool hasLinkState = linkReports || peersReport;
	static constexpr std::size_t packetBytes = Builder::PacketBound(built.settings);
	static constexpr std::size_t framedBytes = Builder::FramedBound(built.settings);
	static constexpr std::size_t framingIndex = Builder::FramingIndex();
	static constexpr bool hasFraming = framingIndex < count;
	// A stream chain with a framing and a layer that resends its packets keeps the mark of the frame being written.
	static constexpr bool framesResent = resendsWanted && streamLink && hasFraming;
	using FramingEntry = std::tuple_element_t<(framingIndex < count ? framingIndex : 0), Tuple>;
	// A framing that uses time gets the time of each received byte, and the ring keeps it. Any other chain keeps no time.
	static constexpr bool framingTimed = streamLink && FramingUsesTime<hasFraming, FramingEntry>::value;
	// A stream link receives into a buffer of the largest received packet; a packet link keeps the MaxPacket of its traits.
	static constexpr std::size_t receiveBytes = streamLink ? Builder::ReceiveBound(built.settings) : linkTraits.maxPacket;
	// The send queue: zero is no queue, and the packets are given to the link in the call (see Send).
	static constexpr std::size_t sendQueue = Builder::SendQueueOf(built.settings);
	static constexpr bool sendQueued = sendQueue > 0;
	static constexpr uint16 sendCapacity = static_cast<uint16>(sendQueue);
	static constexpr uint16 ringCapacity = static_cast<uint16>(built.settings.receiveRing);
	static constexpr uint16 receiveCapacity = static_cast<uint16>(built.settings.receiveQueue);
	static constexpr bool countDrops = built.settings.countDrops;
	static constexpr bool highWater = built.settings.highWater;
};


}

}
