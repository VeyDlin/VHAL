#pragma once
#include <Drivers/Interface/VUB/Address/Contract.h>
#include <Drivers/Interface/VUB/Blocks.h>
#include <Drivers/Interface/VUB/LinkState.h>
#include <Drivers/Interface/VUB/LinkTraits.h>
#include <Drivers/Interface/VUB/Meta.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/CompileTime/TypeList.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Storage.h>
#include <array>
#include <cstddef>
#include <span>
#include <tuple>
#include <type_traits>
#include <utility>

namespace VUB {


// One block of a chain: its kind, its type and its options value. A builder keeps one entry per block, in the order the chain is
// written, from the application down to the link. The options value is given to the block's constructor when the block is built, so
// a block given options must have a constructor that takes them: the builder refuses a block that does not, rather than drop the
// options. A block given no options is default-constructed. The link takes no options: the link object is the user's and is built by
// the user.
template<BlockKind Kind, typename Block, typename Options>
struct BlockEntry {
	static constexpr BlockKind kind = Kind;
	using BlockType = Block;
	using OptionsType = Options;
	// A link is not stored by the stack: the stack refers to the user's link object.
	using Stored = std::conditional_t<Kind == BlockKind::link, None, Block>;


	Options options{};


	// The packet size after this block, for the packet that enters the block with size bound. Layers add their header and transforms
	// their growth. Framing and the link add nothing: a packet is measured ahead of framing.
	static constexpr std::size_t PacketAdd(std::size_t bound) {
		if constexpr (Kind == BlockKind::layer || Kind == BlockKind::address) {
			return bound + Block::header;
		} else if constexpr (Kind == BlockKind::transform) {
			return bound + Block::growth;
		} else {
			return bound;
		}
	}


	// The size after framing. Only framing adds to it, by its own growth for a packet of this size.
	static constexpr std::size_t FrameAdd(std::size_t bound) {
		if constexpr (Kind == BlockKind::framing) {
			return bound + Block::Growth(bound);
		} else {
			return bound;
		}
	}


	static constexpr bool NeedsTime() {
		if constexpr (Kind == BlockKind::layer || Kind == BlockKind::framing) {
			return Block::usesTime;
		} else {
			return false;
		}
	}


	static constexpr bool MakesBulk() {
		if constexpr (Kind == BlockKind::layer) {
			return Block::makesBulk;
		} else {
			return false;
		}
	}


	// Whether the block is peer-aware: a layer keeps its state per peer (perPeer) and so takes the address block's peer. Every other block
	// passes; the check reads the layers only.
	static constexpr bool PeerAware() {
		if constexpr (Kind == BlockKind::layer) {
			if constexpr (requires { Block::perPeer; }) {
				return Block::perPeer;
			} else {
				return false;
			}
		} else {
			return true;
		}
	}


	// Whether the block is an address block that forwards (Forward()). A forwarding chain has ports, so the check refuses it otherwise.
	static constexpr bool Forwards() {
		if constexpr (Kind == BlockKind::address) {
			if constexpr (requires { Block::forwards; }) {
				return Block::forwards;
			} else {
				return false;
			}
		} else {
			return false;
		}
	}


	// Whether the block keeps state per peer (perPeer = true) and so has ResetPeer(peer), the hook a freed peer index reaches (C-25).
	// A block that does not keep per-peer state passes.
	static constexpr bool PerPeerResets() {
		if constexpr (Kind == BlockKind::layer) {
			if constexpr (requires { Block::perPeer; }) {
				if constexpr (Block::perPeer) {
					return requires(Block& block) { block.ResetPeer(static_cast<uint8>(0)); };
				} else {
					return true;
				}
			} else {
				return true;
			}
		} else {
			return true;
		}
	}


	// Whether the block is a layer that declares its peer (reportsPeer = true): it can take the connection down from Process.
	static constexpr bool ReportsPeer() {
		if constexpr (Kind == BlockKind::layer) {
			if constexpr (requires { Block::reportsPeer; }) {
				return Block::reportsPeer;
			} else {
				return false;
			}
		} else {
			return false;
		}
	}


	// Whether the block is a layer that asks the physical link's state from its Process (usesLinkState = true): it may call outbox.LinkUp.
	static constexpr bool UsesLinkState() {
		if constexpr (Kind == BlockKind::layer) {
			if constexpr (requires { Block::usesLinkState; }) {
				return Block::usesLinkState;
			} else {
				return false;
			}
		} else {
			return false;
		}
	}


	// Whether the block is a layer that passes packets up from its Process (passesUp = true): it may call outbox.Deliver.
	static constexpr bool PassesUp() {
		if constexpr (Kind == BlockKind::layer) {
			if constexpr (requires { Block::passesUp; }) {
				return Block::passesUp;
			} else {
				return false;
			}
		} else {
			return false;
		}
	}


	// Whether the block is a layer that takes the owner of the block below it (wantsOwner = true): the block below gets the layer's address.
	static constexpr bool WantsOwner() {
		if constexpr (Kind == BlockKind::layer) {
			if constexpr (requires { Block::wantsOwner; }) {
				return Block::wantsOwner;
			} else {
				return false;
			}
		} else {
			return false;
		}
	}


	// Whether the block is a layer that works with and without the owner of the block below it (ownerOptional = true): a block below that takes
	// no owner is no error.
	static constexpr bool OwnerOptional() {
		if constexpr (Kind == BlockKind::layer) {
			if constexpr (requires { Block::ownerOptional; }) {
				return Block::ownerOptional;
			} else {
				return false;
			}
		} else {
			return false;
		}
	}


	// Whether the block is the requests layer of the chain (requestsLayer = true): Stack::Requests() gives its handle.
	static constexpr bool RequestsLayer() {
		if constexpr (Kind == BlockKind::layer) {
			if constexpr (requires { Block::requestsLayer; }) {
				return Block::requestsLayer;
			} else {
				return false;
			}
		} else {
			return false;
		}
	}
};


// The default value of an options type, for a template argument that asks whether a block declares Configured.
template<typename Options>
inline constexpr Options DefaultValueOf{};


// Whether a block declares Configured for the options value: the stack then stores it as Configured<value>, with the options as constants.
// A block that does not declare it is built from its options at run time.
template<typename Entry, auto Value>
concept ConfiguredEntry = requires {
	typename Entry::BlockType::template Configured<Value>;
};


// Whether a block declares Configured for some options: the builder then does not need a constructor that takes them.
template<typename Entry>
concept DeclaresConfigured = ConfiguredEntry<Entry, DefaultValueOf<typename Entry::OptionsType>>;


// The type a stack stores for an entry, given the value of its options: the block's Configured alias with those options, or the entry's
// Stored type when the block does not declare Configured.
template<typename Entry, auto Value, bool IsConfigured = ConfiguredEntry<Entry, Value>>
struct StoredOf {
	using type = typename Entry::Stored;
};


template<typename Entry, auto Value>
struct StoredOf<Entry, Value, true> {
	using type = typename Entry::BlockType::template Configured<Value>;
};


// The predicate of TypeList searches for the entry of a chain whose block is Block.
template<typename Block>
struct BlockIs {
	template<typename Entry>
	static constexpr bool Holds() {
		return std::is_same_v<typename Entry::BlockType, Block>;
	}
};


// The element of a storage at index, or None when the index is past the storage: Find reports a block that is not in the chain.
template<std::size_t Index, typename Storage>
using StoredElement = std::conditional_t<(Index < std::tuple_size_v<Storage>),
	std::tuple_element_t<(Index < std::tuple_size_v<Storage> ? Index : 0), Storage>, None>;


// The settings of a chain that are not blocks. They are checked when the stack is instantiated.
struct Settings {
	std::size_t maxPayload = 0;
	// MaxReceive(): the largest payload the stack receives. Zero is MaxPayload.
	std::size_t maxReceive = 0;
	std::size_t receiveRing = 256;
	std::size_t receiveQueue = 4;
	// SendQueue(): the packets the send side holds while the link is busy. It is read through SendQueueOf, which gives the value when none is given.
	bool sendQueueGiven = false;
	std::size_t sendQueue = 0;
	// StageQueue(): the packets another task may stage while Process runs. A concurrent stack without it has no staging ring.
	std::size_t stageQueue = 0;
	std::size_t perProcess = 8;
	uint32 (*clockFn)() = nullptr;
	bool hasClock = false;
	void (*receiveFn)(const Meta&, std::span<const uint8>) = nullptr;
	// The receive handler of a chain with an address block: it takes the AddressMeta, so the peer of the sender reaches it.
	void (*addressReceiveFn)(const AddressMeta&, std::span<const uint8>) = nullptr;
	bool hasReceive = false;
	Down whileDown = Down::Wait;
	// Concurrent(): Send from another task stages the payload in a ring under a short critical section, Process sends it, and the layers that
	// take options with a concurrent member are given the flag.
	bool concurrent = false;
	// HighWater(): the stack keeps the highest fill of its receive ring and of its control queue.
	bool highWater = false;
	// CountDrops(): the stack counts what it discards, and Drops() reads the counts. Without it no counter and no counting code is built.
	bool countDrops = false;
	// Routes(n): the entries of the route table of a chain with two or more ports (design 4.2). Zero is no table.
	std::size_t routeCount = 0;
	// RouteIdleMs(ms): a route not heard for that long is not found. Zero keeps a route until its port goes down.
	uint32 routeIdleMs = 0;
	// TurnaroundUs(us): a half-duplex hop starts no frame until the echo of its last frame has come back or this time has passed.
	uint32 turnaroundUs = 1000;
};


// The entry placed in front of an empty chain, so that the last-entry queries stay defined. It has no block.
struct NoBlockEntry {
	static constexpr BlockKind kind = BlockKind::link;
	using BlockType = None;
	using OptionsType = None;
};


// The last entry of a list of entries.
template<typename... Entries>
struct LastBlockEntry {
	using type = NoBlockEntry;
};


template<typename Head, typename... Tail>
struct LastBlockEntry<Head, Tail...> {
	using type = typename LastBlockEntry<Tail...>::type;
};


template<typename Head>
struct LastBlockEntry<Head> {
	using type = Head;
};


// Whether a layer is hop-level: it declares hopLevel as true, and runs on one hop (design 4.7). A layer without the member is end to end.
template<typename Block>
constexpr bool HopLevelLayer() {
	if constexpr (requires { Block::hopLevel; }) {
		return Block::hopLevel;
	} else {
		return false;
	}
}


// The block type of the link entry, or None when the list has none.
template<typename... Entries>
struct LinkOf {
	using type = None;
};


template<typename Head, typename... Tail>
struct LinkOf<Head, Tail...> {
	using type = std::conditional_t<Head::kind == BlockKind::link, typename Head::BlockType, typename LinkOf<Tail...>::type>;
};


// The traits of a link type, or the empty traits when the type is not a link.
template<typename Link>
constexpr LinkTraits TraitsOf() {
	if constexpr (requires { Link::traits; }) {
		return Link::traits;
	} else {
		return LinkTraits();
	}
}


// The entries of a chain as a recursive value list, in the style of RegisterViewList. A std::tuple inside a constant value that is made
// through a function pointer (the Make of Stack) does not compile with the current GCC, so the constant part of the builder uses this
// list, and only the run-time storage of the stack is a std::tuple.
template<typename... Entries>
struct List {
};


template<typename Head, typename... Tail>
struct List<Head, Tail...> {
	Head head;
	List<Tail...> tail;
};


// The list with entry added at the end.
template<typename Entry>
constexpr List<Entry> ListAppend(const List<>&, const Entry& entry) {
	return List<Entry>{entry, List<>{}};
}


template<typename Head, typename... Tail, typename Entry>
constexpr List<Head, Tail..., Entry> ListAppend(const List<Head, Tail...>& list, const Entry& entry) {
	return List<Head, Tail..., Entry>{list.head, ListAppend(list.tail, entry)};
}


// The type and access of entry I of a list.
template<std::size_t Index, typename List>
struct Nth;


template<typename Head, typename... Tail>
struct Nth<0, List<Head, Tail...>> {
	using type = Head;


	static constexpr Head& Of(List<Head, Tail...>& list) {
		return list.head;
	}


	static constexpr const Head& Of(const List<Head, Tail...>& list) {
		return list.head;
	}
};


template<std::size_t Index, typename Head, typename... Tail>
struct Nth<Index, List<Head, Tail...>> {
	using type = typename Nth<Index - 1, List<Tail...>>::type;


	static constexpr type& Of(List<Head, Tail...>& list) {
		return Nth<Index - 1, List<Tail...>>::Of(list.tail);
	}


	static constexpr const type& Of(const List<Head, Tail...>& list) {
		return Nth<Index - 1, List<Tail...>>::Of(list.tail);
	}
};


template<std::size_t Index, typename... Entries>
constexpr const typename Nth<Index, List<Entries...>>::type& ListAt(const List<Entries...>& list) {
	return Nth<Index, List<Entries...>>::Of(list);
}


template<std::size_t Index, typename... Entries>
constexpr typename Nth<Index, List<Entries...>>::type& ListAt(List<Entries...>& list) {
	return Nth<Index, List<Entries...>>::Of(list);
}


// A block that declares the member template Step has option methods that come right after it in a chain. The concept checks the name
// only; the Step is not instantiated here.
template<typename Block>
concept BlockHasStep = requires {
	typename Block::template Step<None>;
};


// The builder that follows a block. A block with a Step gives its Step over the next builder, so its option methods are callable right
// after it; a block without one gives the next builder.
template<typename Block, typename NextBuilder, bool HasStep = BlockHasStep<Block>>
struct StepOf {
	using type = NextBuilder;
};


template<typename Block, typename NextBuilder>
struct StepOf<Block, NextBuilder, true> {
	using type = typename Block::template Step<NextBuilder>;
};


// The options a block is given when it is added without options. A block with a Step is given its own Options type, default-constructed,
// so that its option methods have a value to change. Any other block is given none.
template<typename Block, bool HasStep = BlockHasStep<Block>>
struct DefaultOptionsOf {
	using type = None;
};


template<typename Block>
struct DefaultOptionsOf<Block, true> {
	using type = typename Block::Options;
};


// The memory policy of a chain that has no Memory step. It stores its elements like Memory::Inside, but it is a type of its own, so that a
// Memory step after it is told apart from a step that gives Memory::Inside.
struct DefaultMemory {
	template<typename ElementType, std::size_t Capacity>
	using Storage = typename Memory::Inside::template Storage<ElementType, Capacity>;
};


// Whether a memory policy builds its storage with no arguments, so that a stack can declare it as a member. Memory::External takes a span,
// so it is not one.
template<typename NewPolicy>
concept BuildablePolicy = requires {
	typename NewPolicy::template Storage<uint8, 1>;
} && std::is_default_constructible_v<typename NewPolicy::template Storage<uint8, 1>>;


// The fluent builder of a chain. Each method that adds a block returns a builder whose type lists the blocks, so the chain is a type
// with a constexpr value of the options. The settings methods return the same type. Policy is the memory policy of the stack's storage
// (see Memory); the entries and the settings do not depend on it.
//
// The block of a port: the function that makes the port's hop. The stack reads make to type the port's state (Hop.h), and Hop is the chain
// that make returns, so the builder checks the hop without a second call.
template<auto (*Make)()>
struct PortMake {
	static constexpr auto make = Make;
	using Hop = decltype(Make());
};


// The entries of a chain, split into its blocks and its ports (option B of the stage 4 design). A port is not a block of the chain, so
// the blocks keep their indices, and each port is one entry of the port tuple. Both tuples keep the order of the entries.
template<typename Entry, bool IsPort = (Entry::kind == BlockKind::port)>
struct SplitEntry {
	using Blocks = std::tuple<Entry>;
	using Ports = std::tuple<>;
};


template<typename Entry>
struct SplitEntry<Entry, true> {
	using Blocks = std::tuple<>;
	using Ports = std::tuple<Entry>;
};


template<typename... Entries>
struct SplitEntries {
	using Blocks = decltype(std::tuple_cat(std::declval<typename SplitEntry<Entries>::Blocks>()...));
	using Ports = decltype(std::tuple_cat(std::declval<typename SplitEntry<Entries>::Ports>()...));
};


// The last block of a tuple of blocks, or NoBlockEntry when it has none.
template<typename Blocks>
struct LastTupleEntry {
	using type = NoBlockEntry;
};


template<typename... Blocks>
struct LastTupleEntry<std::tuple<Blocks...>> {
	using type = typename LastBlockEntry<Blocks...>::type;
};


// Options of a block that come after it: the builder can read and replace the options of its last block with LastOptions and
// WithLastOptions. A sugar method for a built-in block checks the block with LastIs and then sets the options, so for example
// Retries(n) after Reliable() is a method on the builder that calls WithLastOptions. A user block gets the same by its type alone.
// A user block that declares a Step gets its option methods flat after it: the Step derives from the builder, so every builder method
// continues the chain, and the option methods exist only on the Step, so they are not callable after another block.
template<typename Policy = DefaultMemory, typename... Entries>
class Builder {
public:
	// The blocks of the chain, without its ports (option B): the stack stores these, and their indices are the chain's indices.
	using Tuple = typename SplitEntries<Entries...>::Blocks;
	// The ports of the chain, in port order: each is the entry of one hop, and the stack keeps one state for each.
	using PortTuple = typename SplitEntries<Entries...>::Ports;
	using LastEntry = typename LastTupleEntry<Tuple>::type;
	using LinkType = typename LinkOf<Entries...>::type;
	using PolicyType = Policy;
	static constexpr std::size_t count = std::tuple_size_v<Tuple>;


	// The builder a block method returns: the next builder with the entry added, or the block's Step over it.
	template<typename Block, typename Entry>
	using BuilderAfter = typename StepOf<Block, Builder<Policy, Entries..., Entry>>::type;


	List<Entries...> entries;
	Settings settings;


	constexpr Builder() = default;


	constexpr Builder(List<Entries...> list, Settings values) : entries(list), settings(values) {
	}


	// One port of a chain with an address: one hop, which is the chain that Make returns (design 2.3). A port holds hop blocks only, and
	// the chain has an address above its ports. The entry records Make (PortMake), so the stack types the port's state from it.
	template<auto (*Make)()>
	constexpr Builder<Policy, Entries..., BlockEntry<BlockKind::port, PortMake<Make>, None>> Port() const {
		using Hop = decltype(Make());
		Require<"VUB: a port needs an address above it: add Address<...>() before the ports">(AddressCount() == 1);
		Require<"VUB: a port holds one hop: a layer above the address is end to end and goes above Address()">(Hop::HopBlocksOnly());
		CheckPort<Hop>();
		return Append(BlockEntry<BlockKind::port, PortMake<Make>, None>{});
	}


	// The memory policy of the stack's storage: Memory::Inside, or Memory::FromHeap<heap> for the elements of the buffers, queues and
	// rings of the stack. Without this step the stack keeps them with Memory::Inside. A chain takes one step: a second one is a compile
	// error. The step gives the same entries and settings with that policy.
	template<typename NewPolicy>
	constexpr Builder<NewPolicy, Entries...> Memory() const {
		static_assert(
			BuildablePolicy<NewPolicy>,
			"the memory step needs a policy whose storage is built with no arguments: Memory::Inside or Memory::FromHeap<heap>"
		);
		if constexpr (!std::is_same_v<Policy, DefaultMemory>) {
			Require<"VUB: one memory step per stack: remove the second Memory<Policy>() call">(false);
		}

		return Builder<NewPolicy, Entries...>(entries, settings);
	}


	// The block methods take any type and check it first, so the message names the block's kind ahead of the concept's notes.
	template<typename Block>
	constexpr Builder<Policy, Entries..., BlockEntry<BlockKind::link, Block, None>> Link() const {
		static_assert(LinkBlock<Block>, "the link does not satisfy VUB::LinkBlock: a link needs traits, and Write (a byte stream) or Send (packets)");
		return Append(BlockEntry<BlockKind::link, Block, None>{});
	}


	template<typename Block>
	constexpr BuilderAfter<Block, BlockEntry<BlockKind::framing, Block, typename DefaultOptionsOf<Block>::type>> Framing() const {
		static_assert(FramingBlock<Block>, "the framing does not satisfy VUB::FramingBlock: it needs usesTime, Growth(length), Frame and Push");
		using Options = typename DefaultOptionsOf<Block>::type;
		return Extend<Block>(BlockEntry<BlockKind::framing, Block, Options>{});
	}


	template<typename Block, typename Options>
	constexpr BuilderAfter<Block, BlockEntry<BlockKind::framing, Block, Options>> Framing(const Options& options) const {
		static_assert(FramingBlock<Block>, "the framing does not satisfy VUB::FramingBlock: it needs usesTime, Growth(length), Frame and Push");
		return Extend<Block>(BlockEntry<BlockKind::framing, Block, Options>{options});
	}


	template<typename Block>
	constexpr BuilderAfter<Block, BlockEntry<BlockKind::transform, Block, typename DefaultOptionsOf<Block>::type>> Transform() const {
		static_assert(TransformBlock<Block>, "the transform does not satisfy VUB::TransformBlock: it needs growth, fingerprint, Encode and Decode");
		using Options = typename DefaultOptionsOf<Block>::type;
		return Extend<Block>(BlockEntry<BlockKind::transform, Block, Options>{});
	}


	template<typename Block, typename Options>
	constexpr BuilderAfter<Block, BlockEntry<BlockKind::transform, Block, Options>> Transform(const Options& options) const {
		static_assert(TransformBlock<Block>, "the transform does not satisfy VUB::TransformBlock: it needs growth, fingerprint, Encode and Decode");
		return Extend<Block>(BlockEntry<BlockKind::transform, Block, Options>{options});
	}


	template<typename Block>
	constexpr BuilderAfter<Block, BlockEntry<BlockKind::layer, Block, typename DefaultOptionsOf<Block>::type>> Layer() const {
		static_assert(!HasAddressBytes<Block>, "VUB: an address block is given with Address<T>(), not Layer<T>()");
		static_assert(LayerBlock<Block> || LayerBlock<Block, AddressMeta>,
			"the layer does not satisfy VUB::LayerBlock: it needs header, fingerprint, usesTime, makesBulk, Add, Take and Process");
		using Options = typename DefaultOptionsOf<Block>::type;
		return Extend<Block>(BlockEntry<BlockKind::layer, Block, Options>{});
	}


	template<typename Block, typename Options>
	constexpr BuilderAfter<Block, BlockEntry<BlockKind::layer, Block, Options>> Layer(const Options& options) const {
		static_assert(!HasAddressBytes<Block>, "VUB: an address block is given with Address<T>(), not Layer<T>()");
		static_assert(LayerBlock<Block> || LayerBlock<Block, AddressMeta>,
			"the layer does not satisfy VUB::LayerBlock: it needs header, fingerprint, usesTime, makesBulk, Add, Take and Process");
		return Extend<Block>(BlockEntry<BlockKind::layer, Block, Options>{options});
	}


	// The address block of the chain: one per chain (design 2.1, 2.2). The block's own checks run first, then the contract's members.
	template<typename Block>
	constexpr Builder<Policy, Entries..., BlockEntry<BlockKind::address, Block, None>> Address() const {
		if constexpr (requires { Block::checked; }) {
			static_assert(Block::checked);
		}

		static_assert(CheckAddressBlock<Block>());
		Require<"VUB: a chain has two address blocks: one per node">(AddressCount() == 0);
		return Append(BlockEntry<BlockKind::address, Block, None>{});
	}


	// The largest application payload, in bytes. Required.
	constexpr Builder MaxPayload(std::size_t bytes) const {
		Builder next = *this;
		next.settings.maxPayload = bytes;
		return next;
	}


	// The largest payload the stack receives, in bytes. The receive buffer of a byte-stream link holds the packet bound of this payload, so a
	// frame longer than it counts as too long. Zero is MaxPayload, the default. A packet link keeps the MaxPacket of its traits.
	constexpr Builder MaxReceive(std::size_t bytes) const {
		Builder next = *this;
		next.settings.maxReceive = bytes;
		return next;
	}


	// The bytes a byte-stream link's receive ring holds.
	constexpr Builder ReceiveRing(std::size_t bytes) const {
		Builder next = *this;
		next.settings.receiveRing = bytes;
		return next;
	}


	// The packets a packet link's receive queue holds.
	constexpr Builder ReceiveQueue(std::size_t packets) const {
		Builder next = *this;
		next.settings.receiveQueue = packets;
		return next;
	}


	// The packets the send side holds while the link is busy. Send returns busy when they are full. Zero holds none: a packet is given to the
	// link in the call, and a stream link keeps the framed packet in the framing's buffer. Zero is allowed on a stream link and on a packet
	// link that has Ready(); a packet link without it needs one or more, and so does a chain with a bulk layer. Without this call the stack
	// takes the smallest value that works.
	constexpr Builder SendQueue(std::size_t packets) const {
		Builder next = *this;
		next.settings.sendQueue = packets;
		next.settings.sendQueueGiven = true;
		return next;
	}


	// The most packets one Process call sends. A bulk layer that always has data cannot hold the call past this.
	constexpr Builder PerProcess(std::size_t packets) const {
		Builder next = *this;
		next.settings.perProcess = packets;
		return next;
	}


	// The route table of a chain with two or more ports (design 4.2): entries, each the port an address was last heard on.
	constexpr Builder Routes(std::size_t entries) const {
		Builder next = *this;
		next.settings.routeCount = entries;
		return next;
	}


	// The idle time of a route: a route not heard for ms milliseconds is not found (design 4.2). Zero keeps it until it is replaced.
	constexpr Builder RouteIdleMs(uint32 ms) const {
		Builder next = *this;
		next.settings.routeIdleMs = ms;
		return next;
	}


	// The turnaround time of a half-duplex hop: the hop starts no frame until the echo of its last frame has come back or this time has
	// passed, in microseconds (design 3.2 row 1, item C).
	constexpr Builder TurnaroundUs(uint32 us) const {
		Builder next = *this;
		next.settings.turnaroundUs = us;
		return next;
	}


	// The clock: a function that returns microseconds as uint32. Wrap-safe differences are taken by the blocks.
	template<uint32 (*Fn)()>
	constexpr Builder Clock() const {
		Builder next = *this;
		next.settings.clockFn = Fn;
		next.settings.hasClock = true;
		return next;
	}


	// What the stack does with its packets while the connection is down: Wait (the default) keeps them queued, Fail drops them and refuses
	// further ones. Fail needs a link that reports its state or a layer that reports its peer; the builder checks it.
	constexpr Builder WhileDown(Down policy) const {
		Builder next = *this;
		next.settings.whileDown = policy;
		return next;
	}


	// The stack may be used from another task while its Process runs. Send from that task copies the payload into a staging ring, under a
	// short critical section (System::CriticalSection), and returns; Process moves the staged packets on, in its own context. A layer that
	// takes options with a concurrent member is given the flag, so its own shared state can be guarded the same way. Without this call no
	// critical section and no staging ring is built.
	constexpr Builder Concurrent() const {
		Builder next = *this;
		next.settings.concurrent = true;
		return next;
	}


	// The packets a concurrent stack holds for Process while another task sends: Send returns busy when they are full. The staging ring
	// takes the largest payload per packet, so its RAM is (packets + 1) * (MaxPayload() + 3) + 4 bytes, rounded up to an even count. Without
	// this call a concurrent stack has no staging ring; its Send is then a compile error, and its layers still get the concurrent flag.
	constexpr Builder StageQueue(std::size_t packets) const {
		Builder next = *this;
		next.settings.stageQueue = packets;
		return next;
	}


	// The highest fill of the receive ring and of the control queue, kept by the stack and given through Outbox::Counters() to a layer
	// that declares usesCounters. Without this call no high-water code or RAM is built.
	constexpr Builder HighWater() const {
		Builder next = *this;
		next.settings.highWater = true;
		return next;
	}


	// The stack counts the packets and bytes it discards, under their reasons, and Drops() reads the counts. A layer that declares
	// needsCounters needs this call. Without it no counter is kept, no code counts, and Drops() is not a member.
	constexpr Builder CountDrops() const {
		Builder next = *this;
		next.settings.countDrops = true;
		return next;
	}


	// The receive handler: called from Process with each packet that reached the top of the chain.
	template<void (*Fn)(const Meta&, std::span<const uint8>)>
	constexpr Builder OnReceive() const {
		Builder next = *this;
		next.settings.receiveFn = Fn;
		next.settings.hasReceive = true;
		return next;
	}


	// The receive handler of a chain with an address block. The handler takes the AddressMeta, so it reads the sender's peer.
	template<void (*Fn)(const AddressMeta&, std::span<const uint8>)>
	constexpr Builder OnReceive() const {
		Builder next = *this;
		next.settings.addressReceiveFn = Fn;
		next.settings.hasReceive = true;
		return next;
	}


	template<typename Block>
	static constexpr bool LastIs() {
		return std::is_same_v<typename LastEntry::BlockType, Block>;
	}


	constexpr typename LastEntry::OptionsType LastOptions() const {
		if constexpr (count > 0) {
			return ListAt<count - 1>(entries).options;
		} else {
			Require<"VUB: LastOptions() needs a block before it">(false);
			return {};
		}
	}


	// Replaces the options of the last block. The options must have the type that block was given.
	template<typename Options>
	constexpr Builder WithLastOptions(const Options& value) const {
		if constexpr (count > 0 && std::is_same_v<typename LastEntry::OptionsType, Options>) {
			Builder next = *this;
			ListAt<count - 1>(next.entries).options = value;
			return next;
		} else {
			Require<"VUB: WithLastOptions() needs a block before it, with options of the same type">(false);
			return *this;
		}
	}


	// The kind of each block, in chain order. The ports are not blocks, so they are not listed.
	static constexpr std::array<BlockKind, count> Kinds() {
		return KindsOf(std::make_index_sequence<count>{});
	}


	template<std::size_t... Index>
	static constexpr std::array<BlockKind, count> KindsOf(std::index_sequence<Index...>) {
		return std::array<BlockKind, count>{std::tuple_element_t<Index, Tuple>::kind...};
	}


	// The number of address blocks: a chain has at most one.
	static constexpr std::size_t AddressCount() {
		std::size_t total = 0;
		((total += Entries::kind == BlockKind::address ? 1 : 0), ...);
		return total;
	}


	// The number of port blocks: one hop each.
	static constexpr std::size_t PortCount() {
		std::size_t total = 0;
		((total += Entries::kind == BlockKind::port ? 1 : 0), ...);
		return total;
	}


	// The width of the address block, or zero when the chain has none. The route table is keyed by it.
	template<typename Entry>
	static constexpr std::size_t WidthOf() {
		if constexpr (Entry::kind == BlockKind::address) {
			return Entry::BlockType::addressBytes;
		} else {
			return 0;
		}
	}


	static constexpr std::size_t AddressWidth() {
		std::size_t width = 0;
		((width = width == 0 ? WidthOf<Entries>() : width), ...);
		return width;
	}


	// Whether one port's link takes a packet of the chain's packet bound (design 4.8). The bound includes the address header, and the
	// port's transforms and framing grow it; a packet that a port forwards is no larger, so one check per port covers every send and
	// forward on that port.
	template<typename Entry>
	static constexpr bool PortFits(const Settings& values) {
		if constexpr (Entry::kind == BlockKind::port) {
			using Hop = typename Entry::BlockType::Hop;
			const std::size_t portPacket = Hop::PacketBoundOf(PacketBound(values));
			return Hop::FramedBoundOf(portPacket) <= Hop::ChainLinkTraits().maxPacket;
		} else {
			return true;
		}
	}


	static constexpr bool PortsFit(const Settings& values) {
		return (true && ... && PortFits<Entries>(values));
	}


	// Whether the packet and the framed packet of one port fit the 16-bit lengths.
	template<typename Entry>
	static constexpr bool PortBoundFits(const Settings& values) {
		if constexpr (Entry::kind == BlockKind::port) {
			using Hop = typename Entry::BlockType::Hop;
			const std::size_t portPacket = Hop::PacketBoundOf(PacketBound(values));
			return portPacket <= 65535 && Hop::FramedBoundOf(portPacket) <= 65535;
		} else {
			return true;
		}
	}


	static constexpr bool PortBoundsFit(const Settings& values) {
		return (true && ... && PortBoundFits<Entries>(values));
	}


	// Whether a port's hop framing uses time. The clock stays on the chain, so a hop that reads it needs a chain clock like any block.
	template<typename Entry>
	static constexpr bool PortNeedsTime() {
		if constexpr (Entry::kind == BlockKind::port) {
			return Entry::BlockType::Hop::NeedsTime();
		} else {
			return false;
		}
	}


	static constexpr bool PortsNeedTime() {
		return (false || ... || PortNeedsTime<Entries>());
	}


	// The checks of one port's hop chain, run at the Port() call so the message names the port. A hop holds one link at its bottom: a
	// stream link has one framing right above the link, and a packet link has none. The size of the hop's packet against its link is
	// the chain's check (C-9), since it reads the chain's MaxPayload.
	template<typename Hop>
	static constexpr bool CheckPort() {
		constexpr std::size_t hopCount = Hop::count;
		Require<"VUB: a port needs a link: the hop's chain ends with Link<Type>()">(hopCount > 0);
		if constexpr (hopCount > 0) {
			constexpr std::array<BlockKind, hopCount> kinds = Hop::Kinds();
			std::size_t links = 0;
			std::size_t framings = 0;
			for (std::size_t index = 0; index < hopCount; index++) {
				if (kinds[index] == BlockKind::link) {
					links++;
				}

				if (kinds[index] == BlockKind::framing) {
					framings++;
				}
			}

			Require<"VUB: the link must be the last block of the chain">(kinds[hopCount - 1] == BlockKind::link);
			Require<"VUB: a chain has more than one link">(links <= 1);
			Require<"VUB: a chain has two framings">(framings <= 1);
			using Link = typename Hop::LinkType;
			if constexpr (PacketLink<Link>) {
				Require<"VUB: a packet link takes no framing: remove the Framing<Type>() block">(framings == 0);
				Require<"VUB: a packet link must be Framed(): its packets have boundaries of their own">(TraitsOf<Link>().framed);
			} else if constexpr (StreamLink<Link>) {
				Require<"VUB: a stream link needs a framing: add Framing<Type>() right above the link">(framings == 1);
				Require<"VUB: the framing must be right above the link">(framings == 0 || Hop::FramingIndex() == hopCount - 2);
				Require<"VUB: a stream link cannot be Framed(): its bytes have no packet boundaries">(!TraitsOf<Link>().framed);
			}

			if constexpr (LinkBlock<Link>) {
				Require<"VUB: the link must say HalfDuplex() or FullDuplex()">(TraitsOf<Link>().duplex != Duplex::Unset);
				Require<"VUB: a link has no MaxPacket: set MaxPacket(n) in its traits">(TraitsOf<Link>().maxPacket > 0);
				Require<"VUB: the MaxPacket of the link is 65536 bytes or more: the received lengths are 16-bit">(TraitsOf<Link>().maxPacket <= 65535);
				Require<"VUB: a link with ReportsState() needs SetStateSink(VUB::StateSink): the stack gives its state object there">(
					!TraitsOf<Link>().reportsState || ReportingLink<Link>);
				Require<"VUB: a link has both SetReceiver and Poll: a link receives in an interrupt or is polled, not both, since two writers would share the receive ring or queue">(
					!(ReceivingLink<Link> && PollingLink<Link>));
			} else {
				Require<"VUB: the link does not satisfy VUB::LinkBlock: a link needs traits, and Write (a byte stream) or Send (packets)">(false);
			}
		}

		return true;
	}


	// Whether every block of this chain is a hop block: a link, a framing, a transform, or a layer that is hop-level (its hopLevel).
	static constexpr bool HopBlocksOnly() {
		return (true && ... && IsHopBlock<Entries>());
	}


	// Whether one block is a hop block (see HopBlocksOnly).
	template<typename Entry>
	static constexpr bool IsHopBlock() {
		if constexpr (Entry::kind == BlockKind::layer) {
			return HopLevelLayer<typename Entry::BlockType>();
		} else {
			return Entry::kind != BlockKind::address && Entry::kind != BlockKind::port;
		}
	}


	// The index of the address block, or count when the chain has none.
	static constexpr std::size_t AddressIndex() {
		const std::array<BlockKind, count> kinds = Kinds();
		for (std::size_t index = 0; index < count; index++) {
			if (kinds[index] == BlockKind::address) {
				return index;
			}
		}

		return count;
	}


	// The index of the framing block, or count when there is none.
	static constexpr std::size_t FramingIndex() {
		return TypeList::IndexWhereItem(Kinds(), [](BlockKind kind) -> bool {
			return kind == BlockKind::framing;
		});
	}


	// The number of layers and transforms: the blocks that change a packet on its way down.
	static constexpr std::size_t StepCount() {
		std::size_t total = 0;
		((total += (Entries::kind == BlockKind::layer || Entries::kind == BlockKind::transform) ? 1 : 0), ...);
		return total;
	}


	// Whether the chain has a step: a layer, an address block or a transform, which encodes a packet. A chain with none is a bare
	// framing over a link, and its packet is the caller's.
	static constexpr bool HasSteps() {
		const std::array<BlockKind, count> kinds = Kinds();
		for (std::size_t index = 0; index < count; index++) {
			if (kinds[index] == BlockKind::layer || kinds[index] == BlockKind::address || kinds[index] == BlockKind::transform) {
				return true;
			}
		}

		return false;
	}


	// The parity of the buffer that the last step wrote: the packet the framing frames is in that buffer. Zero when the chain has no step.
	static constexpr std::size_t LastStepParity() {
		const std::array<BlockKind, count> kinds = Kinds();
		std::size_t parity = 0;
		for (std::size_t index = 0; index < count; index++) {
			if (kinds[index] == BlockKind::layer || kinds[index] == BlockKind::address || kinds[index] == BlockKind::transform) {
				parity = index % 2;
			}
		}

		return parity;
	}


	// Whether a layer or a transform is at a block index of this parity (0 or 1). The step at an index writes into the buffer of its parity.
	static constexpr bool HasStepOfParity(std::size_t parity) {
		const std::array<BlockKind, count> kinds = Kinds();
		for (std::size_t index = 0; index < count; index++) {
			const bool step = kinds[index] == BlockKind::layer || kinds[index] == BlockKind::transform || kinds[index] == BlockKind::address;
			if (step && index % 2 == parity) {
				return true;
			}
		}

		return false;
	}


	// The number of layers: each one sends from its Process, so a chain with a layer keeps a bit per layer for a busy send (see the stack).
	static constexpr std::size_t LayerCount() {
		std::size_t total = 0;
		((total += Entries::kind == BlockKind::layer ? 1 : 0), ...);
		return total;
	}


	// The number of layers that make bulk packets.
	static constexpr std::size_t BulkCount() {
		std::size_t total = 0;
		((total += Entries::MakesBulk() ? 1 : 0), ...);
		return total;
	}


	static constexpr bool NeedsTime() {
		return (false || ... || Entries::NeedsTime());
	}


	static constexpr bool IsStreamLink() {
		return StreamLink<LinkType>;
	}


	// Whether a layer of the chain declares its peer's state (reportsPeer).
	static constexpr bool PeersReport() {
		return (false || ... || Entries::ReportsPeer());
	}


	// Whether each block of the chain, in chain order, declares its peer (reportsPeer).
	static constexpr std::array<bool, count> PeerReports() {
		return PeerReportsOf(std::make_index_sequence<count>{});
	}


	template<std::size_t... Index>
	static constexpr std::array<bool, count> PeerReportsOf(std::index_sequence<Index...>) {
		return std::array<bool, count>{std::tuple_element_t<Index, Tuple>::ReportsPeer()...};
	}


	// Whether each layer of the chain that keeps state per peer (perPeer) has ResetPeer, the hook a freed peer index reaches.
	static constexpr bool PerPeersReset() {
		return (true && ... && Entries::PerPeerResets());
	}


	// Whether the chain's address block forwards (Forward()).
	static constexpr bool AddressForwards() {
		return (false || ... || Entries::Forwards());
	}


	// The peers of the chain: the peerCount of its address block, or one when the chain has no address block.
	template<typename Entry>
	static constexpr std::size_t PeersAt(std::size_t current) {
		if constexpr (Entry::kind == BlockKind::address) {
			return Entry::BlockType::peerCount;
		} else {
			return current;
		}
	}


	static constexpr std::size_t ChainPeers() {
		std::size_t peers = 1;
		((peers = PeersAt<Entries>(peers)), ...);
		return peers;
	}


	// Whether a layer that declares a peerCount (a Reliable with PeerCount) has the chain's peers: one record for each peer the chain names.
	template<typename Entry>
	static constexpr bool LayerPeersFit(std::size_t peers) {
		if constexpr (Entry::kind == BlockKind::layer && requires { Entry::BlockType::peerCount; }) {
			return Entry::BlockType::peerCount == peers;
		} else {
			return true;
		}
	}


	static constexpr bool LayerPeersMatch() {
		const std::size_t peers = ChainPeers();
		return (true && ... && LayerPeersFit<Entries>(peers));
	}


	// Whether a port's hop link reports its state: a port takes the link of its own hop chain, not the chain's link (design 4.7).
	template<typename Entry>
	static constexpr bool PortReportsState() {
		if constexpr (Entry::kind == BlockKind::port) {
			return Entry::BlockType::Hop::ChainLinkTraits().reportsState;
		} else {
			return false;
		}
	}


	static constexpr bool PortsReportState() {
		return (false || ... || PortReportsState<Entries>());
	}


	// Whether the chain can ever tell that the connection is down: the link reports its state, a layer reports its peer, or a port's link
	// reports its state.
	static constexpr bool CanReportDown() {
		return ChainLinkTraits().reportsState || PeersReport() || PortsReportState();
	}


	// Whether a layer of the chain declares that it takes the owner of the block below it (wantsOwner).
	static constexpr bool WantsOwners() {
		return (false || ... || Entries::WantsOwner());
	}


	// Whether each block of the chain, in chain order, is the requests layer (requestsLayer).
	static constexpr std::array<bool, count> RequestsFlags() {
		return RequestsFlagsOf(std::make_index_sequence<count>{});
	}


	template<std::size_t... Index>
	static constexpr std::array<bool, count> RequestsFlagsOf(std::index_sequence<Index...>) {
		return std::array<bool, count>{std::tuple_element_t<Index, Tuple>::RequestsLayer()...};
	}


	// The position of the requests layer, the first block that declares requestsLayer, or count when there is none.
	static constexpr std::size_t RequestsIndex() {
		return TypeList::IndexWhereItem(RequestsFlags(), [](bool flag) -> bool {
			return flag;
		});
	}


	static constexpr LinkTraits ChainLinkTraits() {
		return TraitsOf<LinkType>();
	}


	// The largest packet the blocks build from a packet of this bound: the layer headers and transform growths of the chain added to it.
	// A port's hop takes the bound of the chain above it, which its own transforms then grow.
	static constexpr std::size_t PacketBoundOf(std::size_t packet) {
		std::size_t bound = packet;
		((bound = Entries::PacketAdd(bound)), ...);
		return bound;
	}


	// The largest packet the blocks build from a payload of settings.maxPayload bytes: the sum of the layer headers and transform growths.
	static constexpr std::size_t PacketBound(const Settings& values) {
		return PacketBoundOf(values.maxPayload);
	}


	// The largest framed packet on a byte-stream link: the packet bound with the framing's growth added.
	static constexpr std::size_t FramedBound(const Settings& values) {
		return FramedBoundOf(PacketBound(values));
	}


	// The framed bound of a packet bound of this chain's blocks: the framing's growth added to it. A port's hop takes the bound of the chain
	// above it, which is larger than its own packet bound (see Hop.h).
	static constexpr std::size_t FramedBoundOf(std::size_t packet) {
		std::size_t bound = packet;
		((bound = Entries::FrameAdd(bound)), ...);
		return bound;
	}


	// The largest payload the stack receives: MaxReceive, or MaxPayload when it is not given.
	static constexpr std::size_t ReceivePayload(const Settings& values) {
		return values.maxReceive > 0 ? values.maxReceive : values.maxPayload;
	}


	// The largest received packet on a byte-stream link: the packet bound of the receive payload.
	static constexpr std::size_t ReceiveBound(const Settings& values) {
		Settings received = values;
		received.maxPayload = ReceivePayload(values);
		return PacketBound(received);
	}


	// Whether the chain can send with no send queue: a stream link, whose framing holds the packet being written, or a packet link that has
	// Ready(), which the stack asks before a layer takes the packet. A chain with a bulk layer always needs a queue: its bulk packets follow
	// each other, so the application would never find the link free.
	static constexpr bool NoQueueFits() {
		return BulkCount() == 0 && (StreamLink<LinkType> || (PacketLink<LinkType> && ReadyLink<LinkType>));
	}


	// The send queue of the chain: the value given by SendQueue(), or when none is given the smallest that works, which is zero where
	// NoQueueFits and one elsewhere.
	static constexpr std::size_t SendQueueOf(const Settings& values) {
		if (values.sendQueueGiven) {
			return values.sendQueue;
		}

		return NoQueueFits() ? 0 : 1;
	}


	// Checks the chain. Every rule that is not met is a compile error with its message.
	static constexpr bool Check(const Settings& values) {
		(CheckOptions<Entries>(), ...);

		// The lengths of a packet and of a framed packet are 16-bit. The size rules come first: a constant expression stops at its first
		// failed check, so a size error is reported ahead of a link error that follows from the same size.
		Require<"VUB: a packet of 65536 bytes or more does not fit the 16-bit lengths: lower MaxPayload or the block headers and growths">(
			PacketBound(values) <= 65535);
		Require<"VUB: a framed packet of 65536 bytes or more does not fit the 16-bit lengths: lower MaxPayload or the framing growth">(
			FramedBound(values) <= 65535);

		const std::array<BlockKind, count> kinds = Kinds();
		std::size_t links = 0;
		std::size_t framings = 0;
		std::size_t transforms = 0;
		for (std::size_t index = 0; index < count; index++) {
			if (kinds[index] == BlockKind::link) {
				links++;
			}

			if (kinds[index] == BlockKind::framing) {
				framings++;
			}

			if (kinds[index] == BlockKind::transform) {
				transforms++;
			}
		}

		const std::size_t ports = PortCount();
		Require<"VUB: a chain needs a link: add Link<Type>() as the last block">(links > 0 || ports > 0);
		Require<"VUB: a chain has a Link and Port blocks: the link goes into a port">(links == 0 || ports == 0);
		Require<"VUB: a chain with Port blocks needs two to 16 of them: one link is written directly after the address">(
			ports == 0 || (ports >= 2 && ports <= 16));
		Require<"VUB: with Port blocks, a transform and a framing go into a port: a hop's chain holds them">(
			ports == 0 || (transforms == 0 && framings == 0));
		Require<"VUB: a packet is larger than the MaxPacket of a port's link: lower MaxPayload or the blocks' headers and growths">(
			PortsFit(values));
		Require<"VUB: a packet of 65536 bytes or more does not fit the 16-bit lengths: lower MaxPayload or the block headers and growths">(
			PortBoundsFit(values));
		Require<"VUB: Routes() needs two or more ports: a route is the port an address was heard on">(
			values.routeCount == 0 || ports >= 2);
		Require<"VUB: Routes() needs an address block: the route table is keyed by address">(values.routeCount == 0 || AddressCount() > 0);
		Require<"VUB: Forward() needs two or more ports: a packet is forwarded from one port to another">(!AddressForwards() || ports >= 2);
		Require<"VUB: a chain has more than one link">(links <= 1);
		Require<"VUB: a chain has two framings">(framings <= 1);
		Require<"VUB: a layer's peerCount differs from the address block's peerCount: a layer keeps one record per peer, and a chain without an address block has one peer">(
			LayerPeersMatch());
		Require<"VUB: a layer of a chain with an address block keeps no per-peer state yet: it is not peer-aware (KeepAlive takes the peer in a later stage 4 track)">(
			AddressCount() == 0 || (true && ... && Entries::PeerAware()));
		Require<"VUB: a chain with an address block takes the handler OnReceive<&Fn>(const AddressMeta&, span): a handler of a Meta does not know the sender">(
			AddressCount() == 0 || values.receiveFn == nullptr);
		Require<"VUB: a chain without an address block takes the handler OnReceive<&Fn>(const Meta&, span)">(
			AddressCount() > 0 || values.addressReceiveFn == nullptr);
		Require<"VUB: a concurrent stack with an address block is not built yet: its staged packets carry no peer">(
			AddressCount() == 0 || !values.concurrent);
		Require<"VUB: a layer that makes bulk packets is not built with an address block yet: its held packet carries no peer">(
			AddressCount() == 0 || BulkCount() == 0);
		if constexpr (count > 0 && ports == 0) {
			Require<"VUB: the link must be the last block of the chain">(kinds[count - 1] == BlockKind::link);
		}

		// A chain holds one layer that declares its peer, and it is the lowest layer: its state is the connection's, and the layers below
		// it, the link and the framing, are the ones it reports on. Two of them would overwrite each other's state. The count comes first,
		// so two layers report the count and not the position.
		const std::array<bool, count> reports = PeerReports();
		std::size_t peerLayers = 0;
		std::size_t lowestLayer = 0;
		for (std::size_t index = 0; index < count; index++) {
			if (reports[index]) {
				peerLayers++;
			}

			if (kinds[index] == BlockKind::layer) {
				lowestLayer = index;
			}
		}

		Require<"VUB: two layers declare reportsPeer: the stack keeps one peer state, and a second layer would overwrite the first">(
			peerLayers <= 1);
		Require<"VUB: a layer that declares reportsPeer must be the lowest layer of the chain: it is a hop-level block, below every other layer">(
			peerLayers == 0 || reports[lowestLayer]);
		Require<"VUB: a layer with perPeer declares ResetPeer(peer): a freed peer index reaches it">(PerPeersReset());

		constexpr LinkTraits traits = ChainLinkTraits();
		if constexpr (PacketLink<LinkType>) {
			Require<"VUB: a packet link takes no framing: remove the Framing<Type>() block">(framings == 0);
			Require<"VUB: a packet link must be Framed(): its packets have boundaries of their own">(traits.framed);
		} else if constexpr (StreamLink<LinkType>) {
			Require<"VUB: a stream link needs a framing: add Framing<Type>() right above the link">(framings == 1);
			Require<"VUB: the framing must be right above the link">(framings == 0 || (count >= 2 && FramingIndex() == count - 2));
			Require<"VUB: a stream link cannot be Framed(): its bytes have no packet boundaries">(!traits.framed);
		}

		if constexpr (LinkBlock<LinkType>) {
			Require<"VUB: the link must say HalfDuplex() or FullDuplex()">(traits.duplex != Duplex::Unset);
			Require<"VUB: a link has no MaxPacket: set MaxPacket(n) in its traits">(traits.maxPacket > 0);
			Require<"VUB: the MaxPacket of the link is 65536 bytes or more: the received lengths are 16-bit">(traits.maxPacket <= 65535);
			Require<"VUB: a packet is larger than the MaxPacket of the link: the payload and the headers and growths of the blocks add up to more">(
				PacketBound(values) <= traits.maxPacket);
		}

		Require<"VUB: a link with ReportsState() needs SetStateSink(VUB::StateSink): the stack gives its state object there">(
			!traits.reportsState || ReportingLink<LinkType>);
		Require<"VUB: a link has both SetReceiver and Poll: a link receives in an interrupt or is polled, not both, since two writers would share the receive ring or queue">(
			!(ReceivingLink<LinkType> && PollingLink<LinkType>));
		Require<"VUB: WhileDown(VUB::Down::Fail) needs a connection that can go down: the link needs ReportsState(), or a layer needs reportsPeer">(
			values.whileDown != Down::Fail || CanReportDown());

		// A ring or a queue of n slots needs n + 1 indexes of at most 65535, so it holds at most 65535 entries.
		Require<"VUB: ReceiveRing() is zero">(values.receiveRing > 0);
		Require<"VUB: the receive ring holds at most 65535 bytes: its indexes are 16-bit">(values.receiveRing <= 65535);
		Require<"VUB: ReceiveQueue() is zero">(values.receiveQueue > 0);
		Require<"VUB: the receive queue holds at most 65535 packets: its indexes are 16-bit">(values.receiveQueue <= 65535);
		Require<"VUB: a chain with a bulk layer needs a send queue: bulk packets follow each other, so the application never finds the link free: add SendQueue(1) or more">(
			!values.sendQueueGiven || values.sendQueue > 0 || BulkCount() == 0);
		Require<"VUB: a packet link with no Ready() needs a send queue: add SendQueue(1) or more">(
			!values.sendQueueGiven || values.sendQueue > 0 || NoQueueFits());
		Require<"VUB: the send queue holds at most 65535 packets: its indexes are 16-bit">(SendQueueOf(values) <= 65535);
		Require<"VUB: the staging queue holds at most 65535 packets: its indexes are 16-bit">(values.stageQueue <= 65535);
		Require<"VUB: the largest received packet of 65536 bytes or more does not fit the 16-bit lengths: lower MaxReceive or MaxPayload">(
			ReceiveBound(values) <= 65535);
		Require<"VUB: MaxPayload() is not given or is zero: set the largest application payload">(values.maxPayload > 0);
		Require<"VUB: OnReceive<&Fn>() is missing: the receive handler takes each packet">(values.hasReceive);
		Require<"VUB: PerProcess() is zero">(values.perProcess > 0);
		Require<"VUB: a block needs time and the chain has no clock: add Clock<&Fn>() to the builder">(
			(!NeedsTime() && !PortsNeedTime()) || values.hasClock);
		return true;
	}


private:
	// A block given options must be built from them, unless it declares Configured: then its options are template arguments and it needs no
	// constructor. The message names the block's kind; a link and a block with no options pass.
	template<typename Entry>
	static constexpr void CheckOptions() {
		if constexpr (Entry::kind == BlockKind::layer && !std::is_same_v<typename Entry::OptionsType, None> && !DeclaresConfigured<Entry>) {
			Require<"VUB: the layer cannot be built from its options: give it a constructor that takes them">(
				std::is_constructible_v<typename Entry::BlockType, const typename Entry::OptionsType&>);
		} else if constexpr (Entry::kind == BlockKind::transform && !std::is_same_v<typename Entry::OptionsType, None>
				&& !DeclaresConfigured<Entry>) {
			Require<"VUB: the transform cannot be built from its options: give it a constructor that takes them">(
				std::is_constructible_v<typename Entry::BlockType, const typename Entry::OptionsType&>);
		} else if constexpr (Entry::kind == BlockKind::framing && !std::is_same_v<typename Entry::OptionsType, None>
				&& !DeclaresConfigured<Entry>) {
			Require<"VUB: the framing cannot be built from its options: give it a constructor that takes them">(
				std::is_constructible_v<typename Entry::BlockType, const typename Entry::OptionsType&>);
		}
	}


	template<typename Entry>
	constexpr Builder<Policy, Entries..., Entry> Append(Entry entry) const {
		return Builder<Policy, Entries..., Entry>(ListAppend(entries, entry), settings);
	}


	// Adds the entry of a block and returns the builder after it. A block with a Step gets the Step, so its option methods follow.
	template<typename Block, typename Entry>
	constexpr BuilderAfter<Block, Entry> Extend(const Entry& entry) const {
		using Next = Builder<Policy, Entries..., Entry>;
		using AfterBlock = BuilderAfter<Block, Entry>;
		if constexpr (std::is_same_v<AfterBlock, Next>) {
			return Append(entry);
		} else {
			return AfterBlock(Append(entry));
		}
	}
};


// The builder of one hop, the chain a Port takes (design 2.3): no address above it, and the blocks of the hop after it.
inline constexpr Builder<> Hop() {
	return Builder<>();
}

}
