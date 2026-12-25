#pragma once
#include <Protocols/Vub/Address/Contract.h>
#include <Protocols/Vub/Address/Routes.h>
#include <Protocols/Vub/Address/Values.h>
#include <Protocols/Vub/Blocks.h>
#include <Protocols/Vub/Builder.h>
#include <Protocols/Vub/Chain.h>
#include <Protocols/Vub/Bytes.h>
#include <Protocols/Vub/Drops.h>
#include <Protocols/Vub/Hop.h>
#include <Protocols/Vub/LinkState.h>
#include <Protocols/Vub/LinkTraits.h>
#include <Protocols/Vub/Meta.h>
#include <Protocols/Vub/Outbox.h>
#include <Protocols/Vub/TimedRing.h>
#include <System/System.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/Buffer/PacketQueue.h>
#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/CompileTime/BuilderFunction.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/CompileTime/TypeList.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <span>
#include <tuple>
#include <type_traits>
#include <utility>

// winbase.h defines a Win16 GetFreeSpace macro. It is undefined here and not restored, so GetFreeSpace() stays callable after windows.h.
#undef GetFreeSpace

namespace Vub {


// Raises a high-water value to fill, saturating at 255. Called from the receive interrupt for the receive ring, so the value is volatile.
// It keeps its own clamp: it stores a maximum into a volatile uint8, and Common/Utilities has no such max-tracker to share.
inline void RaiseHighWater(volatile uint8& high, std::size_t fill) {
	uint8 level = fill > 255 ? static_cast<uint8>(255) : static_cast<uint8>(fill);
	if (level > high) {
		high = level;
	}
}


namespace Detail {


// The type of the hop of port Port: the stack's own type on a stack without ports, where the stack is the one hop, and the port's hop state
// on a stack with ports.
template<typename StackType, typename PortStates, std::size_t Port, bool HasPorts>
struct HopPick {
	using type = StackType;
};


template<typename StackType, typename PortStates, std::size_t Port>
struct HopPick<StackType, PortStates, Port, true> {
	using type = std::tuple_element_t<Port, PortStates>;
};


}


// A stack built from a chain. Make is a captureless lambda that returns the Builder of the chain:
//
//   using Link = Stack<+[] {
//       return Builder()
//           .Layer<Requests>()
//           .Transform<Crc>()
//           .Framing<Cobs>()
//           .Link<UartLink>()
//           .MaxPayload(64)
//           .OnReceive<&HandlePacket>()
//           .Clock<&MicrosecondClock>();
//   }>;
//
// The stack is given its link object: Link link(uart); Link stack(link);
//
// Send encodes a packet at once, through the layers and transforms. With a send queue (SendQueue(n), n of one or more) the packet is queued;
// without one (the default on a stream link and on a packet link with Ready()) the packet is given to the link in the call, and busy is
// returned, with nothing taken, while the link cannot take it. Process reads the clock, takes the bytes and packets received, decodes them
// up the chain, runs every layer's Process, and then sends: the layers' own packets first, then the control packets, then the bulk packets
// of a layer's Next, while the link accepts, at most PerProcess packets a call. A packet the link refuses is kept for the next call;
// nothing is dropped for a busy link. A layer may pass a packet up from its Process, through its outbox (Deliver): the packet goes through
// the blocks above the layer, and on to the receive handler.
//
// Feed (a byte-stream link) and FeedPacket (a packet link) are called from the receive interrupt. Send, Process and Drops run in one
// context. A concurrent stack (Concurrent()) also takes Send from another task: that Send copies the payload into a staging ring under a
// short critical section, and Process moves the staged packets on, in its own context. Nothing else of Process runs in a critical section.
//
// How a link hands its data over. A link with SetReceiver gets a Receiver in its constructor, and feeds it from its interrupt; the stack
// takes it back in its destructor, so such a stack is not copyable. A link with Poll is polled by Process ahead of the drain, and feeds the
// receiver what it reads, up to the receiver's Room. A link with neither is fed by the application through Feed or FeedPacket. A link with
// both is a compile error.
//
// The connection. A link with ReportsState() in its traits tells the stack up and down through the sink it is given; a layer that
// declares reportsPeer tells it the peer's state from Process. Each change is applied in Process, in this order: the framing's partial
// frame is reset, a down discards the bytes in the receive ring and the packets in flight, the layers' OnLink are called. The connection
// is up when the link is up and the peer is not declared down. While the link is down, Process offers nothing to the link. While only the
// peer is down, the layers' own packets still go out, and the application's packets and the bulk packets wait. A stack without either
// declaration is always connected and keeps no state.
//
// Sizes: the buffers are the packet size of the chain, computed at compile time. A block or a feature that the chain does not use
// has no member: the storage of a disabled part is an empty type, and its code is not instantiated.
template<auto Make> requires BuilderFunction<Make>
class Stack {
public:
	using Chain = Detail::ChainOf<Make>;
	using Builder = typename Chain::Builder;
	using Tuple = typename Chain::Tuple;
	using LinkType = typename Chain::LinkType;
	using Policy = typename Chain::Policy;


	static constexpr Builder built = Chain::built;
	static constexpr std::size_t count = Chain::count;
	static constexpr bool checked = Builder::Check(built.settings);
	static_assert(checked, "the chain was not checked");


	// The options of entry Index of the chain (see Detail::ChainOf).
	template<std::size_t Index>
	static constexpr auto OptionsAt = Chain::template OptionsAt<Index>;


	// The type stored for entry Index (see Detail::ChainOf).
	template<std::size_t Index>
	using StoredAt = typename Chain::template StoredAt<Index>;


	using Storage = typename Chain::Storage;


	// The packet the blocks from From up to To - 1 add to a packet: the layer headers and transform growths of those blocks. Framing and the
	// link add nothing, since a packet is measured ahead of framing.
	template<std::size_t From, std::size_t To>
	static consteval std::size_t BoundBetween(std::size_t bound) {
		if constexpr (From >= To) {
			return bound;
		} else {
			using Entry = std::tuple_element_t<From, Tuple>;
			return BoundBetween<From + 1, To>(Entry::PacketAdd(bound));
		}
	}


	// The smallest payload capacity of the blocks below the layer at Index, or the largest size when none of them declares one.
	template<std::size_t Index, std::size_t Below = Index + 1>
	static consteval std::size_t SmallestCapacityBelow() {
		if constexpr (Below >= count) {
			return static_cast<std::size_t>(-1);
		} else {
			using BelowType = StoredAt<Below>;
			constexpr std::size_t rest = SmallestCapacityBelow<Index, Below + 1>();
			if constexpr (requires { BelowType::payloadCapacity; }) {
				return std::min(rest, static_cast<std::size_t>(BelowType::payloadCapacity));
			} else {
				return rest;
			}
		}
	}


	// Whether a packet of size bound, handed to the block below the layer at Index, fits the payload capacity of every block below it that
	// declares one. Each such block takes the packet the blocks between the layer and it build from bound: a CRC transform between the layer
	// and Reliable grows the packet that Reliable takes. Packets only grow down the chain, so the test holds for every smaller bound too.
	template<std::size_t Index, std::size_t Below = Index + 1>
	static consteval bool FitsCapacitiesBelow(std::size_t bound) {
		if constexpr (Below >= count) {
			return true;
		} else {
			using BelowType = StoredAt<Below>;
			bool fits = FitsCapacitiesBelow<Index, Below + 1>(bound);
			if constexpr (requires { BelowType::payloadCapacity; }) {
				fits = fits && BoundBetween<Index + 1, Below>(bound) <= static_cast<std::size_t>(BelowType::payloadCapacity);
			}

			return fits;
		}
	}


	// The largest packet the layer at Index may hand to the block below it. It is the largest size for which every payload capacity below
	// the layer holds (see FitsCapacitiesBelow), and the packet the blocks build from it still fits the link's MaxPacket. The link has no
	// MaxPacket of 0, so a chain without a link limit is bounded by the capacities alone; a chain with neither gives the largest size.
	template<std::size_t Index>
	static consteval std::size_t RoomBelow() {
		constexpr std::size_t link = linkTraits.maxPacket;
		constexpr std::size_t linkLimit = link == 0 ? static_cast<std::size_t>(-1) : static_cast<std::size_t>(link);
		constexpr std::size_t limit = std::min(linkLimit, SmallestCapacityBelow<Index>());
		if constexpr (limit == static_cast<std::size_t>(-1)) {
			return limit;
		} else {
			std::size_t low = 0;
			std::size_t high = limit;
			while (low < high) {
				const std::size_t middle = low + (high - low + 1) / 2;
				const bool linkFits = link == 0 || BoundBetween<Index + 1, count>(middle) <= link;
				if (linkFits && FitsCapacitiesBelow<Index>(middle)) {
					low = middle;
				} else {
					high = middle - 1;
				}
			}

			return low;
		}
	}


	// The largest packet of a layer's transfers (its START, ASK or PART) must fit the room below the layer. A layer with no transfers has
	// nothing to check.
	template<std::size_t Index>
	static consteval void CheckTransferFit() {
		using LayerType = StoredAt<Index>;
		if constexpr (requires { LayerType::transferPacket; }) {
			constexpr std::size_t need = LayerType::transferPacket;
			constexpr std::size_t room = RoomBelow<Index>();
			RequireValue<"VUB: a transfer's packet is larger than the room below the requests layer: PartBytes must leave the PART header room; the room is shown", room>(
				need <= room);
		}
	}


	// The largest packet of the layer at Index is checked against the payload capacity of each block below it that declares one. The packet
	// that reaches a block is the one the blocks between the layer and it build from largestPacket, so a CRC transform above Reliable counts.
	// The message shows that packet, the value to set as the capacity.
	template<std::size_t Index, std::size_t Below = Index + 1>
	static consteval void CheckPayloadFit() {
		if constexpr (Index + 1 == Below) {
			CheckTransferFit<Index>();
		}

		if constexpr (Below < count) {
			using AboveType = StoredAt<Index>;
			using BelowType = StoredAt<Below>;
			if constexpr (requires { AboveType::largestPacket; } && requires { BelowType::payloadCapacity; }) {
				constexpr std::size_t need = BoundBetween<Index + 1, Below>(AboveType::largestPacket);
				constexpr std::size_t capacity = BelowType::payloadCapacity;
				RequireValue<"VUB: the largest requests packet does not fit Reliable's payload: raise PayloadCapacity to the value shown", need>(
					need <= capacity);
			}

			CheckPayloadFit<Index, Below + 1>();
		}
	}


	template<std::size_t... Index>
	static consteval bool CheckPayloadFits(std::index_sequence<Index...>) {
		(CheckPayloadFit<Index>(), ...);
		return true;
	}


	static constexpr bool payloadsFit = CheckPayloadFits(std::make_index_sequence<(count > 0 ? count - 1 : 0)>{});
	static_assert(payloadsFit, "the payloads of the chain were not checked");


	// Whether a layer of the chain resends its packets when the connection returns (see ResendsWanted). A chain without one has no code for it.
	static constexpr bool resendsWanted = Chain::resendsWanted;


	// Whether the layer at Index reads the stack's counters (usesCounters = true). It is read from the type the stack stores, since an
	// option can turn it on.
	template<std::size_t Index>
	static consteval bool LayerUsesCounters() {
		using LayerType = StoredAt<Index>;
		if constexpr (requires { LayerType::usesCounters; }) {
			return LayerType::usesCounters;
		} else {
			return false;
		}
	}


	// A layer that declares needsCounters = true sends the stack's counters on, so each of them must be kept: the stack must be HighWater(),
	// and a block below it that takes its owner (the Reliable layer) must be Counted(). It is read from the stored type too.
	template<std::size_t Index>
	static consteval void CheckCounters() {
		using LayerType = StoredAt<Index>;
		if constexpr (requires { LayerType::needsCounters; }) {
			if constexpr (LayerType::needsCounters) {
				Require<"VUB: a layer of the chain sends the drop counts (Requests with AnswerHealth does): add CountDrops() to the stack">(
					built.settings.countDrops);
				Require<"VUB: a layer of the chain sends the high-water marks (Requests with AnswerHealth does): add HighWater() to the stack">(
					built.settings.highWater);
				if constexpr (Index + 1 < count) {
					using Below = std::tuple_element_t<Index + 1, Tuple>;
					if constexpr (TakesOwnerOf<typename Below::BlockType, LayerType>) {
						Require<"VUB: a layer of the chain sends Reliable's counters (Requests with AnswerHealth does): add Counted() to the Reliable layer">(
							ReportsCounts<StoredAt<Index + 1>>);
					}
				}
			}
		}
	}


	template<std::size_t... Index>
	static consteval bool CheckAllCounters(std::index_sequence<Index...>) {
		(CheckCounters<Index>(), ...);
		return true;
	}


	static constexpr bool countersKept = CheckAllCounters(std::make_index_sequence<count>{});
	static_assert(countersKept, "the counters of the chain were not checked");


	static constexpr LinkTraits linkTraits = Builder::ChainLinkTraits();
	static constexpr bool streamLink = Chain::streamLink;
	static constexpr bool linkReports = Chain::linkReports;
	static constexpr bool linkReceives = Chain::linkReceives;
	static constexpr bool linkPolled = PollingLink<LinkType>;
	static constexpr bool peersReport = Chain::peersReport;
	static constexpr bool hasLinkState = Chain::hasLinkState;
	static constexpr Down whileDown = built.settings.whileDown;
	static constexpr std::size_t packetBytes = Chain::packetBytes;
	static constexpr std::size_t framedBytes = Chain::framedBytes;
	static constexpr std::size_t framingIndex = Chain::framingIndex;
	static constexpr bool hasFraming = Chain::hasFraming;
	static constexpr bool framesResent = Chain::framesResent;
	using FramingEntry = typename Chain::FramingEntry;
	static constexpr bool framingTimed = Chain::framingTimed;
	// A half-duplex addressed stream chain hears its own frames and drops them: its last encoded packet stays in the buffer of its last
	// step, and a new frame starts only after the echo or the turnaround time. A chain without an address keeps no echo code: a bus is
	// addressed, and a bare framing chain has no step buffer to hold the reference.
	static constexpr bool halfDuplex = streamLink && hasFraming && TraitsOf<LinkType>().duplex == Duplex::Half
		&& Builder::AddressCount() > 0;
	static constexpr std::size_t echoParity = Builder::LastStepParity();
	static constexpr uint32 turnaroundUs = built.settings.turnaroundUs;
	static constexpr bool hasBulk = Chain::bulkCount > 0;
	// Whether the stack keeps its storage in Memory::Inside, which is always ready: its Ready() is constant true.
	static constexpr bool inMemory = std::is_same_v<Policy, DefaultMemory> || std::is_same_v<Policy, Memory::Inside>;
	static constexpr std::size_t receiveBytes = Chain::receiveBytes;
	// The ports of the chain: one hop state each, in port order (design 7.3, option B). A chain with ports has no link of its own: its hops hold
	// the links, and its members of one hop are the hops' (hopMembers is false). A hop's type is the stack's own on a stack without ports.
	static constexpr std::size_t portCount = Builder::PortCount();
	static constexpr bool hasPorts = portCount > 0;
	static constexpr bool hopMembers = !hasPorts;
	using PortStates = typename PortStatesOf<typename Builder::PortTuple, packetBytes, built.settings.countDrops, built.settings.highWater>::type;
	template<std::size_t Port>
	using HopTypeOf = typename Detail::HopPick<Stack, PortStates, Port, hasPorts>::type;
	// Whether any port's hop reports its link state. A chain with ports has no link of its own, so the chain's own hasLinkState is false.
	template<std::size_t... Index>
	static constexpr bool AnyPortLinkState(std::index_sequence<Index...>) {
		return (false || ... || HopTypeOf<Index>::hasLinkState);
	}


	// Whether a port of the chain reports its link state: a layer above the address asks the ports per peer (design 4.7).
	static constexpr bool hasPortLinkState = hasPorts && AnyPortLinkState(std::make_index_sequence<(hasPorts ? portCount : 0)>{});
	// The route table of a chain with ports (design 4.2). Its addresses have the width of the chain's address block, and its idle time
	// is the builder's milliseconds in the clock's microseconds.
	static constexpr std::size_t routeCount = built.settings.routeCount;
	static constexpr bool hasRoutes = routeCount > 0;
	static constexpr uint32 routeIdleUs = static_cast<uint32>(static_cast<uint64>(built.settings.routeIdleMs) * 1000);
	using RouteTable = Vub::Routes<Builder::AddressWidth(), routeCount, routeIdleUs>;
	// The receive walk of a packet starts at the lowest block of the chain: on a stack with ports, that is the address, the last block.
	static constexpr std::size_t receiveStart = hasPorts ? count : (streamLink ? (count >= 2 ? count - 2 : 0) : (count >= 1 ? count - 1 : 0));
	static constexpr std::size_t sendQueue = Chain::sendQueue;
	static constexpr bool sendQueued = Chain::sendQueued;
	static constexpr uint16 sendCapacity = Chain::sendCapacity;
	static constexpr uint16 ringCapacity = Chain::ringCapacity;
	static constexpr uint16 receiveCapacity = Chain::receiveCapacity;
	static constexpr std::size_t perProcess = built.settings.perProcess;
	static constexpr void (*receiveFn)(const Meta&, std::span<const uint8>) = built.settings.receiveFn;
	static constexpr uint32 (*clockFn)() = built.settings.clockFn;
	static constexpr bool hasClock = built.settings.hasClock;
	static constexpr bool concurrent = built.settings.concurrent;
	// The staging ring exists only on a concurrent stack that has a StageQueue.
	static constexpr std::size_t stageQueue = built.settings.stageQueue;
	static constexpr bool stageQueued = concurrent && stageQueue > 0;
	static constexpr uint16 stageCapacity = static_cast<uint16>(stageQueue);
	// A chain with a layer keeps one bit per layer (HoldMask). A layer's send that the link refused as busy sets the layer's bit. While a bit
	// is set, the application's packets wait, and so do the sends of the layers above the layer of that bit. ProcessLayers clears a layer's
	// bit ahead of the layer's Process, so a bit holds for one Process at most.
	static constexpr bool layerHolds = Builder::LayerCount() > 0;
	static constexpr std::size_t layerCount = Builder::LayerCount();
	// The smallest unsigned type with a bit for each layer of the chain. The top layer has bit 0; the layers below a layer have higher bits.
	using HoldMask = std::conditional_t<(layerCount <= 8), uint8, std::conditional_t<(layerCount <= 16), uint16, uint32>>;
	static constexpr std::size_t stageBytes = built.settings.maxPayload;
	static constexpr bool highWater = Chain::highWater;
	static constexpr bool countDrops = Chain::countDrops;
	static constexpr bool wantsOwners = Builder::WantsOwners();
	static constexpr std::size_t requestsIndex = Builder::RequestsIndex();
	// The meta of the chain's packets: an AddressMeta when the chain has an address block, else the flags alone. A send or a receive keeps
	// the type it was given, so a peer is not cut off by a copy into a Meta. The count byte is filled only when the block carries it.
	static constexpr bool hasAddress = Builder::AddressCount() > 0;
	// A link whose connections are peers restarts the peer when it falls. The restart is the one a detected peer restart gives, and an address
	// block keeps a record per peer, so the trait is refused there, and on a chain with ports, which keep the peers apart by their links.
	static consteval bool CheckConnectionIsPeer() {
		Require<"VUB: a link with ConnectionIsPeer() on a chain with an address block or ports: remove the trait or the address block">(
			!(linkTraits.connectionIsPeer && (hasAddress || hasPorts)));
		return true;
	}


	static constexpr bool connectionPeerKept = CheckConnectionIsPeer();
	static_assert(connectionPeerKept, "the ConnectionIsPeer trait of the chain was not checked");
	static constexpr bool addressHasTtl = Builder::AddressHasTtl();
	using MetaType = std::conditional_t<hasAddress, AddressMeta, Meta>;
	// The bytes the stack keeps for the peer of a packet that waits at the top: one per staged slot and one for the pulled slot. A chain
	// without an address block keeps none.
	static constexpr std::size_t stagedPeerBytes = (hasAddress && stageQueued) ? stageCapacity : 0;
	static constexpr std::size_t pulledPeerBytes = (hasAddress && hasBulk) ? 1 : 0;
	// The index of the address block (count when the chain has none), and the receive handler of a chain with one.
	static constexpr std::size_t addressIndex = Builder::AddressIndex();
	// The no-peer index of the address block: the block's Expire returns it when no peer is freed.
	static constexpr uint8 noPeerIndex = 255;
	static constexpr void (*addressReceiveFn)(const AddressMeta&, std::span<const uint8>) = built.settings.addressReceiveFn;


	constexpr explicit Stack(LinkType& linkObject) requires (!hasPorts)
		: link(&linkObject)
		, detach(link)
		, receiverDetach(link)
		, blocks(MakeBlocks()) {
		if constexpr (hasLinkState) {
			LinkRecord& record = linkRecord.Get();
			record.reportedUp = !linkReports;
			record.linkUp = !linkReports;
			record.connected = !linkReports;
		}

		if constexpr (linkReports) {
			link->SetStateSink(StateSink(this, &Stack::template ReportLinkThunk<0>));
		}

		if constexpr (linkReceives) {
			link->SetReceiver(MakeReceiver());
		}

		if constexpr (wantsOwners) {
			SetOwners<0>();
		}
	}


	// A stack with ports: one link for each port, in port order. The links are the hops' links, and the stack has none of its own.
	template<typename... Links>
	constexpr explicit Stack(Links&... links) requires (hasPorts && sizeof...(Links) == portCount)
		: link(nullptr)
		, detach(link)
		, receiverDetach(link)
		, blocks(MakeBlocks())
		, ports(links...) {
		InitPorts(std::make_index_sequence<portCount>{});
		if constexpr (wantsOwners) {
			SetOwners<0>();
		}
	}


	// Gives each port's link its state sink and its receiver, and starts a port that does not report its state as up, as the one-link
	// constructor does.
	template<std::size_t... Index>
	void InitPorts(std::index_sequence<Index...>) {
		(InitPort<Index>(), ...);
	}


	template<std::size_t Port>
	void InitPort() {
		auto& hop = HopOf<Port>();
		if constexpr (HopTypeOf<Port>::hasLinkState) {
			LinkRecord& record = hop.linkRecord.Get();
			record.reportedUp = !HopTypeOf<Port>::linkReports;
			record.linkUp = !HopTypeOf<Port>::linkReports;
			record.connected = !HopTypeOf<Port>::linkReports;
		}

		if constexpr (HopTypeOf<Port>::linkReports) {
			hop.link->SetStateSink(StateSink(this, &Stack::template ReportLinkThunk<Port>));
		}

		if constexpr (HopTypeOf<Port>::linkReceives) {
			hop.link->SetReceiver(MakeReceiver<Port>());
		}
	}


	// Encodes one payload and queues it. Returns ok when it is queued, busy when the control queue is full (the payload is not queued and
	// nothing is counted: the caller sends it again), messageTooLong when it is larger than MaxPayload, noConnection while the
	// connection is down under the Fail option, or the status of a block that refused it.
	//
	// On a concurrent stack the call may come from another task. There ok means the payload is staged: the encode and the queueing happen
	// in Process, and a refusal there is counted in Drops() and not returned. Busy means the staging ring is full, and the payload is not
	// taken. The size and the connection are checked here as well.
	ResultStatus Send(std::span<const uint8> payload, const MetaType& meta = MetaType()) {
		if constexpr (!concurrent) {
			return SendLocked(payload, meta);
		} else if constexpr (stageQueued) {
			return StageSend(payload, meta);
		} else {
			// The message stands alone: no staging helper is instantiated without a staging ring.
			static_assert(stageQueued, "Send from another task needs StageQueue(n): add it to the builder");
			return ResultStatus::notSupported;
		}
	}


	// The address of this node: the block's own address. Only a chain with an address block has one.
	ResultStatus SetAddress(const auto& node) requires (hasAddress) {
		return AddressBlock().SetOwn(std::span<const uint8>(node.address));
	}


	// The peer table of the address block. A peer taken out of it (Forget, or Expire in Process) reaches every layer that keeps state per
	// peer (ResetPeer) before its index can be given to another address.
	class PeerHandle {
	public:
		explicit PeerHandle(Stack& owner) : stack(owner) {
		}


		auto Add(const auto& node) {
			Result<uint8> index = stack.AddressBlock().Add(std::span<const uint8>(node.address));
			if (index.IsErr()) {
				return Result<PeerRef<Builder::AddressWidth()>>(index.Error());
			}

			PeerRef<Builder::AddressWidth()> ref{};
			ref.index = index.Value();
			ref.address = node;
			return Result<PeerRef<Builder::AddressWidth()>>(ref);
		}


		ResultStatus Forget(const auto& ref) {
			using BlockType = std::remove_reference_t<decltype(stack.AddressBlock())>;
			Result<uint8> index = ResultStatus::notFound;
			if (ref.index < BlockType::peerCount) {
				Result<std::span<const uint8>> address = stack.AddressBlock().AddressOf(ref.index);
				if (address.IsOk() && SameAddress(address.Value(), ref.address.address)) {
					index = ref.index;
				}
			}

			if (index.IsErr()) {
				index = stack.AddressBlock().PeerOf(std::span<const uint8>(ref.address.address));
			}

			if (index.IsErr()) {
				return index.Error();
			}

			ResultStatus status = stack.AddressBlock().Remove(index.Value());
			if (status == ResultStatus::ok) {
				stack.FreePeer(index.Value());
			}

			return status;
		}


	private:
		// True when the bytes of an entry are the address of the reference.
		static bool SameAddress(std::span<const uint8> entry, const auto& address) {
			if (entry.size() != address.size()) {
				return false;
			}

			for (std::size_t index = 0; index < entry.size(); index++) {
				if (entry[index] != address[index]) {
					return false;
				}
			}

			return true;
		}


		Stack& stack;
	};


	PeerHandle Peers() requires (hasAddress) {
		return PeerHandle(*this);
	}


	// The main loop call. Reads the clock, moves the staged packets (a concurrent stack with a staging ring), polls the link if it has Poll,
	// applies the link's state, takes the received bytes and packets up the chain, runs the layers' Process, and sends. The receive handlers
	// and the layers run outside any critical section.
	template<std::size_t Port = 0>
	void Process() {
		if constexpr (!inMemory) {
			if (!Ready()) {
				return;
			}
		}

		uint32 now = 0;
		if constexpr (hasClock) {
			now = clockFn();
		}

		if constexpr (stageQueued && sendQueued) {
			DrainStaged(now);
		}

		if constexpr (linkPolled) {
			link->Poll(MakeReceiver());
		}

		if constexpr (hasPorts) {
			SamplePorts(now, std::make_index_sequence<portCount>{});
		} else if constexpr (hasLinkState) {
			SampleLink<0>(now);
		}

		// A stack with ports takes the packets and sends in the rotating order of design 4.5; a stack without them has one hop.
		if constexpr (hasPorts) {
			portCursor.Get() = static_cast<uint8>((static_cast<std::size_t>(portCursor.Get()) + 1) % portCount);
			DrainPortsRotating(now, std::make_index_sequence<portCount>{});
		} else if constexpr (streamLink) {
			DrainRing<0>(now);
		} else {
			DrainQueue<0>();
		}

		ProcessLayers<0>(now);
		// The address block frees the peers that were idle too long, after the layers above it ran (design H8). Each freed index reaches
		// the layers that keep state per peer (ResetPeer) before the index can be given to another address.
		if constexpr (hasAddress) {
			ExpirePeers(now);
		}

		if constexpr (hasPorts) {
			ApplyPorts(now, std::make_index_sequence<portCount>{});
		} else if constexpr (hasLinkState) {
			ApplyConnection<0>(now, false, HopOf<Port>().linkRecord.Get().linkUp);
		}

		// Without a send queue the staged packets go to the link in this call, so they wait for the connection as it is now applied.
		if constexpr (stageQueued && !sendQueued) {
			DrainStaged(now);
		}

		if constexpr (hasPorts) {
			EgressPortsRotating(now, std::make_index_sequence<portCount>{});
		} else {
			Egress(now);
		}
	}


	// The receive of each port, and the egress of each port, in the rotating order of design 4.5: one cursor advances on each Process, and
	// each port takes its turn from there, so no port waits for another port's whole queue.
	template<std::size_t... Index>
	void DrainPortsRotating(uint32 now, std::index_sequence<Index...>) {
		for (std::size_t offset = 0; offset < portCount; offset++) {
			const std::size_t port = (static_cast<std::size_t>(portCursor.Get()) + offset) % portCount;
			((port == Index ? DrainPort<Index>(now) : void()), ...);
		}
	}


	// Takes what one port received: polls its link when the link reads on request, then drains its ring through the framing or its
	// packet queue.
	template<std::size_t Port>
	void DrainPort(uint32 now) {
		if constexpr (HopTypeOf<Port>::linkPolled) {
			HopOf<Port>().link->Poll(MakeReceiver<Port>());
		}

		if constexpr (HopTypeOf<Port>::streamLink) {
			DrainRing<Port>(now);
		} else {
			DrainQueue<Port>();
		}
	}


	template<std::size_t... Index>
	void EgressPortsRotating(uint32 now, std::index_sequence<Index...>) {
		for (std::size_t offset = 0; offset < portCount; offset++) {
			const std::size_t port = (static_cast<std::size_t>(portCursor.Get()) + offset) % portCount;
			((port == Index ? Egress<Index>(now) : void()), ...);
		}
	}


	// Reads what each port's link reported, and applies the connection of each port after the layers have run (design 4.7).
	template<std::size_t... Index>
	void SamplePorts(uint32 now, std::index_sequence<Index...>) {
		(SamplePort<Index>(now), ...);
	}


	template<std::size_t Port>
	void SamplePort(uint32 now) {
		if constexpr (HopTypeOf<Port>::hasLinkState) {
			SampleLink<Port>(now);
		}
	}


	template<std::size_t... Index>
	void ApplyPorts(uint32 now, std::index_sequence<Index...>) {
		(ApplyPort<Index>(now), ...);
	}


	template<std::size_t Port>
	void ApplyPort(uint32 now) {
		if constexpr (HopTypeOf<Port>::hasLinkState) {
			ApplyConnection<Port>(now, false, HopOf<Port>().linkRecord.Get().linkUp);
		}
	}


	// Whether every storage of the stack and of its layers has its memory. A stack on Memory::Inside is always ready, so Ready() is constant
	// true there. While the stack is not ready, Send and every call that queues return notReady, Process does nothing, and the receive
	// calls drop what they are given. A storage with PinnedFromHeap memory is not ready when the heap has no block for it.
	constexpr bool Ready() const {
		if constexpr (inMemory) {
			return true;
		} else {
			return StorageReady() && LayersReady(std::make_index_sequence<count>{});
		}
	}


	// Takes one received byte. Called from the receive interrupt of a byte-stream link. A full ring drops the byte and counts it. A
	// framing that uses time gets the time of the byte from the clock, here, so the byte keeps the time it arrived at.
	template<std::size_t Port = 0>
	void Feed(uint8 byte) requires (HopTypeOf<Port>::streamLink) {
		if constexpr (!inMemory) {
			if (!Ready()) {
				return;
			}
		}

		auto& hop = HopOf<Port>();
		bool stored = false;
		if constexpr (HopTypeOf<Port>::framingTimed) {
			uint32 stamp = clockFn();
			stored = hop.timed.TryPush(byte, stamp);
		} else {
			stored = hop.ring.TryPush(byte);
		}

		if (stored) {
			NoteReceiveFill();
		} else {
			DropIsr(&DropState::ringFullIsr);
		}
	}


	// The block of type Block in the chain, for the settings it changes at run time (a baud rate). The chain must hold one block of the
	// type: a chain with two of them is a compile error, since Find would have to pick one. Only a block that is in the chain has a member
	// here, so a chain without it has no code.
	template<typename Block>
	StoredElement<TypeList::IndexWhere<Tuple>(BlockIs<Block>{}), Storage>& Find() {
		constexpr std::size_t index = TypeList::IndexWhere<Tuple>(BlockIs<Block>{});
		static_assert(index < count, "the chain has no block of this type");
		static_assert(TypeList::CountWhere<Tuple>(BlockIs<Block>{}) <= 1,
			"the chain has more than one block of this type: Find cannot tell them apart, so the chain holds each type once");
		return std::get<index>(blocks);
	}


	// Takes one received packet. Called from the receive interrupt of a packet link. A packet longer than the receive buffer counts as too
	// long; a packet that finds the queue full counts as queue full.
	template<std::size_t Port = 0>
	void FeedPacket(std::span<const uint8> packet) requires (!HopTypeOf<Port>::streamLink) {
		if constexpr (!inMemory) {
			if (!Ready()) {
				return;
			}
		}

		auto& hop = HopOf<Port>();
		ResultStatus status = hop.rxQueue.Push(packet, 0);
		if (status == ResultStatus::messageTooLong) {
			DropIsr(&DropState::tooLongIsr);
		} else if (status == ResultStatus::busy) {
			DropIsr(&DropState::queueFullIsr);
		}

		if (status == ResultStatus::ok) {
			NoteReceiveFill();
		}
	}


	// A copy of the counters. Present only when the stack counts its drops (CountDrops()). The forwarding counters are beside the drop
	// counters and are zero on a chain that cannot forward.
	DropReport Drops() const requires (countDrops) {
		DropReport report;
		static_cast<DropCounters&>(report) = DropCountersSnapshot();
		if constexpr (hasPorts) {
			report.forward = forwardCounts.Get();
		}

		report.replyNoPeer = noPeerReplies.Get();
		return report;
	}


	// The drop counters of the stack: the counts of every hop are summed (design H12). A stack without ports has one hop: its own counts.
	DropCounters DropCountersSnapshot() const {
		if constexpr (hasPorts) {
			DropCounters total;
			SumPortDrops(total, std::make_index_sequence<portCount>{});
			return total;
		} else {
			return SnapshotOf(HopOf<0>().drops.Get());
		}
	}


	static DropCounters SnapshotOf(const DropState& state) {
		DropCounters snapshot;
		static_cast<DropCounts&>(snapshot) = state;
		snapshot.ringFull = state.ringFullIsr;
		snapshot.queueFull = state.queueFullIsr;
		AddDrops(snapshot.tooLong, state.tooLongIsr);
		snapshot.linkDown = state.linkDown;
		return snapshot;
	}


	template<std::size_t... Index>
	void SumPortDrops(DropCounters& total, std::index_sequence<Index...>) const {
		(AddCounters(total, SnapshotOf(HopOf<Index>().drops.Get())), ...);
	}


	static void AddCounters(DropCounters& total, const DropCounters& part) {
		AddDrops(total.ringFull, part.ringFull);
		AddDrops(total.queueFull, part.queueFull);
		AddDrops(total.tooLong, part.tooLong);
		AddDrops(total.framingError, part.framingError);
		AddDrops(total.transformError, part.transformError);
		AddDrops(total.layerError, part.layerError);
		AddDrops(total.sendError, part.sendError);
		AddDrops(total.linkDown, part.linkDown);
	}


	// Whether the stack is connected: the link is up and no layer has declared the peer down, as of the last Process. Present only when the
	// link of that port reports its state or a layer of its hop reports its peer.
	template<std::size_t Port = 0>
	bool LinkUp() const requires (HopTypeOf<Port>::hasLinkState) {
		return HopOf<Port>().linkRecord.Get().connected;
	}


	// How many times the connection went from up to down. Present only when LinkUp is.
	template<std::size_t Port = 0>
	uint16 LinkDowns() const requires (HopTypeOf<Port>::hasLinkState) {
		return HopOf<Port>().linkRecord.Get().downs;
	}


	// The outbox of the layer at Index for the application, from its own context (not from Process). Its send enters the blocks below the
	// layer, at Index + 1, and runs them down to the control queue. A refusal goes back to the caller and is not counted as a drop, so the
	// caller keeps the packet and sends it again. The layer's Process gets its own outbox, which also has LinkUp.
	// On a concurrent stack a layer sends from its own Process, with the outbox that Process is given. The application-side outbox is for a
	// stack that is not concurrent: its send runs in the caller's context and takes the control queue, which Process uses without a lock,
	// so it is refused here. An application on a concurrent stack sends through Stack::Send.
	template<std::size_t Index>
	OutboxOf<MetaType> LayerOutbox() {
		static_assert(Index < count, "the chain has no block at this index");
		static_assert(std::tuple_element_t<(Index < count ? Index : 0), Tuple>::kind == BlockKind::layer,
			"LayerOutbox is for a layer: the block at this index is not a layer");
		static_assert(
			!concurrent,
			"LayerOutbox is for a stack that is not concurrent: on a concurrent stack a layer sends from its own Process, "
			"and the application sends through Stack::Send");
		return OutboxOf<MetaType>(this, &Stack::template AppSendThunk<Index + 1>, PeerFor<Index>(), DeliverFor<Index>(), LinkFor<Index>(),
			LinkPeerFor<Index>());
	}


	// The handle of the layer at Index: the layer's nested type Handle, built from the layer and an application-side outbox. On a stack
	// that is not concurrent the outbox is LayerOutbox. On a concurrent stack it refuses every send with notSupported: a layer on a
	// concurrent stack keeps what the application gives it and sends from its own Process. A layer declares Handle when the application
	// sends through it.
	template<std::size_t Index>
	auto HandleAt() {
		static_assert(Index < count, "the chain has no block at this index");
		static_assert(requires { typename StoredAt<(Index < count ? Index : 0)>::Handle; },
			"the layer has no Handle: declare a nested type Handle, constructible from the layer and its Outbox");
		using HandleType = typename StoredAt<(Index < count ? Index : 0)>::Handle;
		if constexpr (concurrent) {
			return HandleType(std::get<(Index < count ? Index : 0)>(blocks),
				OutboxOf<MetaType>(this, &Stack::RefusedSendThunk, PeerFor<Index>(), DeliverFor<Index>(), LinkFor<Index>(),
					LinkPeerFor<Index>()));
		} else {
			return HandleType(std::get<(Index < count ? Index : 0)>(blocks), LayerOutbox<(Index < count ? Index : 0)>());
		}
	}


	// The handle of the first layer that declares requestsLayer = true. Without one the chain is refused here.
	auto Requests() {
		static_assert(requestsIndex < count, "the chain has no requests layer: a layer declares static constexpr bool requestsLayer = true");
		return HandleAt<(requestsIndex < count ? requestsIndex : 0)>();
	}


private:
	// A byte the stack keeps for the peer of a packet that waits above the address block. A chain without an address block has none.
	struct PeerValue {
		uint8 value = 0;
	};


	// The bulk slot of the stack holds one packet at a time: the held packet, which waits for the link in the held buffer, or a pulled packet,
	// which a block below its producer refused as busy and which stays in the pulled buffer. The pulled packet keeps its length, flags and
	// peer here, and the slot holds pulledSlot plus the index of its producer, so the packet is offered again at its producer.
	struct HeldState {
		static constexpr uint8 emptySlot = 0;
		static constexpr uint8 heldSlot = 1;
		static constexpr uint8 pulledSlot = 2;


		uint16 length = 0;
		uint8 flags = 0;
		uint8 slot = emptySlot;
		[[no_unique_address]] State<hasAddress, PeerValue, 15> peer;
	};


	// The bits of the layers whose send from their Process was refused as busy, until each layer's next Process (see layerHolds).
	struct HoldState {
		HoldMask busy = 0;
	};


	// The peer of each packet in the staging ring, in the order the ring holds them. The array exists only on an addressed concurrent
	// stack: a chain without an address block stores no peer.
	struct StagePeers {
		std::array<uint8, stageCapacity> peers{};
		uint16 head = 0;
	};


	LinkType* link;
	[[no_unique_address]] Detach<linkReports, LinkType> detach;
	[[no_unique_address]] ReceiverDetach<linkReceives, LinkType> receiverDetach;
	[[no_unique_address]] Storage blocks;
	// The hop state of each port, in port order (design 7.3, option B). A chain without ports has an empty tuple, so it costs nothing.
	[[no_unique_address]] PortStates ports;
	// The first send buffer holds the packet last encoded, which is the echo reference of a half-duplex chain. An addressed chain has
	// an address step, so the buffer of its last step's parity exists.
	[[no_unique_address]] Buffer<Builder::HasStepOfParity(0), packetBytes, 1, Policy> sendA;
	[[no_unique_address]] Buffer<Builder::HasStepOfParity(1), packetBytes, 2, Policy> sendB;
	[[no_unique_address]] Buffer<hasBulk, packetBytes, 3, Policy> pulled;
	[[no_unique_address]] Buffer<hasBulk, packetBytes, 4, Policy> held;
	[[no_unique_address]] State<hasBulk, HeldState, 5> heldState;
	[[no_unique_address]] Buffer<streamLink && hasFraming, framedBytes, 6, Policy> framed;
	[[no_unique_address]] State<streamLink && hasFraming, FramedState, 7> framedState;
	[[no_unique_address]] std::conditional_t<framesResent, FrameMark, NoFrameMark> frameMark{};
	// The control and own queues are written and read by the main context only (the sends of the layers run in Process), so the caller holds
	// the serialization. The staging queue is written by any task inside StageSend's critical section, and read inside its own.
	[[no_unique_address]] std::conditional_t<hopMembers && sendQueued, PacketQueue<packetBytes, sendCapacity, Policy, RingAccess::callerLocked>, Disabled<8>> control;
	[[no_unique_address]] std::conditional_t<stageQueued, PacketQueue<stageBytes, stageCapacity, Policy, RingAccess::callerLocked>, Disabled<16>> staged;
	[[no_unique_address]] State<hasAddress && stageQueued, StagePeers, 16> stagePeers;
	[[no_unique_address]] std::conditional_t<
		peersReport && sendQueued,
		PacketQueue<packetBytes, sendCapacity, Policy, RingAccess::callerLocked>,
		Disabled<14>> ownQueue;
	[[no_unique_address]] Buffer<hopMembers, receiveBytes, 9, Policy> rx;
	// The receive ring and the receive queue are written by the receive interrupt and read by the main context.
	[[no_unique_address]] std::conditional_t<
		streamLink && !framingTimed,
		RingBuffer<uint8, ringCapacity, Policy, RingAccess::singleWriter>,
		Disabled<10>> ring;
	[[no_unique_address]] std::conditional_t<framingTimed, TimedRing<ringCapacity, Policy>, Disabled<13>> timed;
	[[no_unique_address]] std::conditional_t<
		hopMembers && !streamLink,
		PacketQueue<receiveBytes, receiveCapacity, Policy, RingAccess::singleWriter>,
		Disabled<11>> rxQueue;
	[[no_unique_address]] State<hasLinkState, LinkRecord, 12> linkRecord;
	[[no_unique_address]] State<halfDuplex, EchoState, 23> echo;
	[[no_unique_address]] State<hopMembers && countDrops, DropState, 17> drops;
	[[no_unique_address]] State<layerHolds, HoldState, 18> holdState;
	// The meta of the packet the receive walk is on, for a chain with an address block (the walk's signature keeps the code of a chain without one).
	[[no_unique_address]] State<hasAddress, MetaType, 19> walkMeta;
	[[no_unique_address]] State<hopMembers && highWater, HighWaterState, 15> highWaterState;
	// The routes of a chain with ports, keyed by address (design 4.2). A chain without a route table has none.
	[[no_unique_address]] State<hasRoutes, RouteTable, 20> routes;
	// The failures of a forwarded copy (design 4.6). Only a chain with ports and CountDrops() keeps them; a chain without ports forwards
	// nothing, and its Drops() reports zeros there.
	[[no_unique_address]] State<hasPorts && countDrops, ForwardCounts, 21> forwardCounts;
	// The replies to a broadcast whose source is not in the peer table, dropped because the stack has no address for them.
	[[no_unique_address]] State<countDrops, uint16, 24> noPeerReplies;
	// The port the next Process starts its receive and egress from (design 4.5). A chain without ports keeps none.
	[[no_unique_address]] State<hasPorts, uint8, 22> portCursor;


	// Whether the storage of the stack itself is ready. A storage that is not built has no memory to lack, and is ready.
	bool StorageReady() const {
		return sendA.Ready() && sendB.Ready() && pulled.Ready() && held.Ready() && framed.Ready() && control.Ready() && staged.Ready()
			&& ownQueue.Ready() && rx.Ready() && ring.Ready() && timed.Ready() && rxQueue.Ready();
	}


	// Whether the storage of every layer and transform is ready, given the index of each block. A block with no storage is ready.
	template<std::size_t... Index>
	bool LayersReady(std::index_sequence<Index...>) const {
		bool ready = true;
		((ready = ready && BlockReady(std::get<Index>(blocks))), ...);
		return ready;
	}


	template<typename Stored>
	static bool BlockReady(const Stored& stored) {
		if constexpr (requires { stored.Ready(); }) {
			return stored.Ready();
		} else {
			return true;
		}
	}


	// Counts one packet or byte the stack discarded, under its reason. A stack without CountDrops() counts nothing.
	template<std::size_t Port = 0>
	void Drop([[maybe_unused]] uint16 DropCounts::* field) {
		if constexpr (countDrops) {
			auto& hop = HopOf<Port>();
			CountDrop(hop.drops.Get().*field);
		}
	}


	// Counts one byte or packet that the receive interrupt could not store, under its reason. A stack without CountDrops() counts nothing.
	template<std::size_t Port = 0>
	void DropIsr([[maybe_unused]] volatile uint16 DropState::* field) {
		if constexpr (countDrops) {
			auto& hop = HopOf<Port>();
			CountIsr(hop.drops.Get().*field);
		}
	}


	// Counts the packets and bytes that a down discarded, or that were queued when the connection went down under Fail.
	template<std::size_t Port = 0>
	void DropLinkDown([[maybe_unused]] std::size_t amount) {
		if constexpr (countDrops) {
			auto& hop = HopOf<Port>();
			AddDrops(hop.drops.Get().linkDown, amount);
		}
	}


	// The time of the call, from the clock. Zero on a chain without one, which has no time to read.
	uint32 ReadNow() {
		if constexpr (hasClock) {
			return clockFn();
		} else {
			return 0;
		}
	}


	// Whether the port's hop may start a new frame: a half-duplex hop waits until the echo of its last frame has come back or its
	// turnaround time has passed, so its echo reference stays valid. A hop that is not half-duplex is always ready.
	template<std::size_t Port = 0>
	bool EchoReady(uint32 now) {
		if constexpr (HopTypeOf<Port>::halfDuplex) {
			EchoState& echo = HopOf<Port>().echo.Get();
			if (echo.pending && static_cast<uint32>(now - echo.sentUs) >= HopTypeOf<Port>::turnaroundUs) {
				echo.pending = false;
			}

			return !echo.pending;
		} else {
			return true;
		}
	}


	// The hop's buffer that holds the packet it encoded last: the buffer of its last step. A hop with no step keeps the reference in its
	// first buffer.
	template<std::size_t Port>
	std::span<uint8> EchoBuffer() {
		if constexpr (HopTypeOf<Port>::echoParity == 0) {
			return HopOf<Port>().sendA.Span();
		} else {
			return HopOf<Port>().sendB.Span();
		}
	}


	// Whether a de-framed packet is the echo of the hop's last frame: it is the same bytes as its last encoded packet, before any decode.
	// An echo is expected on a half-duplex line, so it is dropped at the hop and not counted.
	template<std::size_t Port = 0>
	bool EchoMatch(std::span<const uint8> packet) {
		if constexpr (HopTypeOf<Port>::halfDuplex) {
			EchoState& echo = HopOf<Port>().echo.Get();
			if (!echo.pending || packet.size() != echo.length) {
				return false;
			}

			std::span<const uint8> reference = EchoBuffer<Port>().first(echo.length);
			for (std::size_t index = 0; index < echo.length; index++) {
				if (packet[index] != reference[index]) {
					return false;
				}
			}

			echo.pending = false;
			return true;
		} else {
			return false;
		}
	}


	// Whether a packet with no queue may be given to the link now, checked before any layer runs on it: the connection, the framed packet
	// in progress and the gap of a stream link, and the link's Ready() of a packet link. An application packet waits for the connection
	// under Down::Wait and is refused with noConnection under Down::Fail. A layer's own packet goes while only the peer is down.
	template<std::size_t Port = 0>
	ResultStatus DirectAdmit(bool own, uint32 now) {
		if constexpr (HopTypeOf<Port>::hasLinkState) {
			const LinkRecord& record = HopOf<Port>().linkRecord.Get();
			bool up = own ? record.linkUp : record.connected;
			// What the link has reported counts as well: a fall that Process has not read, or a link that reports itself down, refuses
			// the packet at once. A return is not used until Process reads it. A link that does not report has nothing to read.
			bool reported = !HopTypeOf<Port>::linkReports || (record.reportedUp && record.reportedFalls == record.seenFalls);
			if (!up || !reported) {
				return whileDown == Down::Fail ? ResultStatus::noConnection : ResultStatus::busy;
			}
		}

		if constexpr (HopTypeOf<Port>::streamLink && HopTypeOf<Port>::hasFraming) {
			if (HopOf<Port>().framedState.Get().valid) {
				return ResultStatus::busy;
			}

			if constexpr (HopTypeOf<Port>::framingTimed) {
				if (!std::get<HopTypeOf<Port>::framingIndex>(HopOf<Port>().blocks).Ready(now)) {
					return ResultStatus::busy;
				}
			}
		} else if constexpr (ReadyLink<typename HopTypeOf<Port>::LinkType>) {
			if (!HopOf<Port>().link->Ready()) {
				return ResultStatus::busy;
			}
		}

		if (!EchoReady<Port>(now)) {
			return ResultStatus::busy;
		}

		return ResultStatus::ok;
	}


	// The check of a packet from the application (Send, AppSend) before any layer runs: the send queue when there is one, otherwise the
	// direct check.
	template<std::size_t Port = 0>
	ResultStatus AdmitApplication() {
		if constexpr (hasPorts) {
			// The queues of the ports are checked by the fan-out of the address, which admits the send as a whole (FanOut).
			return LayerHolding() ? ResultStatus::busy : ResultStatus::ok;
		} else if constexpr (sendQueued) {
			if constexpr (hasLinkState) {
				if (whileDown == Down::Fail && !LinkUp()) {
					return ResultStatus::noConnection;
				}
			}

			if (LayerHolding()) {
				return ResultStatus::busy;
			}

			// A half-duplex hop encodes no packet while its frame is being written or its echo is waited for; the reference must stay.
			if constexpr (HopTypeOf<Port>::halfDuplex) {
				if (HopOf<Port>().framedState.Get().valid || !EchoReady<Port>(ReadNow())) {
					return ResultStatus::busy;
				}
			}

			if (HopOf<Port>().control.Full()) {
				return ResultStatus::busy;
			}

			return ResultStatus::ok;
		} else {
			ResultStatus admit = DirectAdmit(false, ReadNow());
			if (admit != ResultStatus::ok) {
				return admit;
			}

			return LayerHolding() ? ResultStatus::busy : ResultStatus::ok;
		}
	}


	// The number of layers above entry Index of the chain. It is the layer's bit number.
	template<std::size_t Index>
	static constexpr std::size_t LayersAbove() {
		if constexpr (Index == 0) {
			return 0;
		} else {
			using Above = std::tuple_element_t<Index - 1, Tuple>;
			return LayersAbove<Index - 1>() + (Above::kind == BlockKind::layer ? 1 : 0);
		}
	}


	// The bit of the layer at entry Index.
	template<std::size_t Index>
	static constexpr HoldMask LayerBit() {
		return static_cast<HoldMask>(static_cast<uint32>(1) << LayersAbove<Index>());
	}


	// The bits of the layers below the layer at entry Index: the layers that come after it in the chain. A send of that layer waits while one
	// of these bits is set.
	template<std::size_t Index>
	static constexpr HoldMask LayersBelowBits() {
		uint64 all = (static_cast<uint64>(1) << layerCount) - 1;
		uint64 upTo = (static_cast<uint64>(1) << (LayersAbove<Index>() + 1)) - 1;
		return static_cast<HoldMask>(all & ~upTo);
	}


	// Whether a layer's bit is set: a send from its Process was refused as busy, and the application's packets wait for it (see layerHolds).
	bool LayerHolding() const {
		if constexpr (layerHolds) {
			return holdState.Get().busy != 0;
		} else {
			return false;
		}
	}


	// Gives a finished packet to the link in the call, with no send queue. A framed stream packet is written at once; the rest of it, when
	// the link takes part of it, is written by Process. A packet link refuses with busy when the link does.
	template<std::size_t Port = 0>
	ResultStatus SendDirect(std::span<const uint8> packet, uint8 flags, bool own) {
		uint32 now = ReadNow();
		if (!Offer<Port>(packet, flags, now, own)) {
			return ResultStatus::busy;
		}

		if constexpr (HopTypeOf<Port>::streamLink && HopTypeOf<Port>::hasFraming) {
			if (HopOf<Port>().framedState.Get().valid) {
				WriteFramed<Port>(now);
			}
		}

		return ResultStatus::ok;
	}


	// The step with index From is applied to packet and its result goes into a step buffer, alternating between the two buffers. The
	// packet reaches the end of the chain (the framing or the link) and is staged on the lane. A packet with a caller (caller true)
	// returns its failure to that caller and is not counted. A packet with no caller (a layer's own packet, a bulk packet) is counted
	// where it is refused: a layer's Add under layerError, a transform's Encode under transformError. A busy refusal is not counted: the
	// layer keeps the packet and sends it again.
	template<std::size_t From, typename Carried>
	ResultStatus SendFrom(std::span<const uint8> packet, const Carried& meta, Lane lane, bool caller) {
		if constexpr (From >= count) {
			return Stage(packet, meta, lane);
		} else {
			using Entry = std::tuple_element_t<From, Tuple>;
			if constexpr (Entry::kind == BlockKind::layer) {
				std::span<uint8> out = StepBuffer<From>();
				Result<std::size_t> added = std::get<From>(blocks).Add(meta, packet, out);
				if (added.IsErr()) {
					if (!caller && added.Error() != ResultStatus::busy) {
						Drop(&DropCounts::layerError);
					}

					return added.Error();
				}

				if (added.Value() > out.size()) {
					if (!caller) {
						Drop(&DropCounts::layerError);
					}

					return ResultStatus::messageTooLong;
				}

				return SendFrom<From + 1>(out.first(added.Value()), ResentMeta<From>(meta), lane, caller);
			} else if constexpr (Entry::kind == BlockKind::address) {
				// The address block writes the header for the peer the meta names, and the packet goes on below it with the same meta.
				// A broadcast reply whose source is not in the table has no peer to address: it is dropped and counted.
				if constexpr (IsAddressMeta<MetaType>) {
					if (PeerOf(meta) == NoPeerIndex && meta.reach == Reach::own && (meta.flags & Meta::NoAcknowledgeFlag) != 0) {
						CountNoPeerReply();
						return ResultStatus::notFound;
					}
				}

				std::span<uint8> out = StepBuffer<From>();
				Result<std::size_t> added = std::get<From>(blocks).Add(meta, packet, out);
				if (added.IsErr()) {
					if (!caller && added.Error() != ResultStatus::busy) {
						Drop(&DropCounts::layerError);
					}

					return added.Error();
				}

				if (added.Value() > out.size()) {
					if (!caller) {
						Drop(&DropCounts::layerError);
					}

					return ResultStatus::messageTooLong;
				}

				if constexpr (hasPorts) {
					// With ports the packet leaves the address for its target ports (design 4.4), each with its own hop below the address.
					return FanOut(out.first(added.Value()), meta, caller);
				} else {
					return SendFrom<From + 1>(out.first(added.Value()), meta, lane, caller);
				}
			} else if constexpr (Entry::kind == BlockKind::transform) {
				std::span<uint8> out = StepBuffer<From>();
				Result<std::size_t> encoded = std::get<From>(blocks).Encode(meta, packet, out);
				if (encoded.IsErr()) {
					if (!caller && encoded.Error() != ResultStatus::busy) {
						Drop(&DropCounts::transformError);
					}

					return encoded.Error();
				}

				if (encoded.Value() > out.size()) {
					if (!caller) {
						Drop(&DropCounts::transformError);
					}

					return ResultStatus::messageTooLong;
				}

				return SendFrom<From + 1>(out.first(encoded.Value()), meta, lane, caller);
			} else {
				return Stage(packet, meta, lane);
			}
		}
	}


	// The meta of a packet that the layer at From added. A packet of a layer that resends its packets when the connection returns is marked,
	// unless it needs no acknowledgement: such a packet is not kept by the layer, so it is not sent again by it.
	template<std::size_t From, typename Carried>
	static Carried ResentMeta(const Carried& meta) {
		Carried marked = meta;
		if constexpr (ResendsWanted<StoredAt<From>>) {
			if ((meta.flags & Meta::NoAcknowledgeFlag) == 0) {
				marked.flags = static_cast<uint8>(marked.flags | Meta::ResentBelowFlag);
			}
		}

		return marked;
	}


	// The buffer of a step above the ports is the stack's own (the blocks above the ports are the stack's). A one-link stack's steps are its hop's.
	template<std::size_t From, std::size_t Port = 0>
	std::span<uint8> StepBuffer() {
		if constexpr (hasPorts) {
			if constexpr (From % 2 == 0) {
				return sendA.Span();
			} else {
				return sendB.Span();
			}
		} else if constexpr (From % 2 == 0) {
			return HopOf<Port>().sendA.Span();
		} else {
			return HopOf<Port>().sendB.Span();
		}
	}


	// The fan-out at the address of a stack with ports (design 4.4). A control packet goes to every port that is up; a down port is
	// skipped and counted linkDown there. An application packet to a known destination goes to the port of its route; one whose route is
	// not known, and a broadcast or a mask, goes to every port that is up. When no port of the set is up, a control packet is skipped
	// everywhere, and an application packet waits on port 0 under Wait or is refused with noConnection under Fail. The admission is all
	// or nothing: the send queues of the ports that take a copy are checked before any copy is queued, so a busy port refuses the whole
	// send and the caller keeps the packet. The copies are not counted: the caller sees the status.
	ResultStatus FanOut(std::span<const uint8> packet, const MetaType& meta, bool caller) {
		const bool control = (meta.flags & Meta::ControlFlag) != 0;
		std::size_t target = portCount;
		if constexpr (hasRoutes) {
			if (!control && meta.reach == Reach::own) {
				Result<std::span<const uint8>> address = AddressBlock().AddressOf(meta.peer);
				if (address.IsOk()) {
					Result<uint8> port = routes.Get().Find(address.Value(), ReadNow());
					if (port.IsOk()) {
						target = port.Value();
					}
				}
			}
		}

		const std::size_t up = CountUp(target, std::make_index_sequence<portCount>{});
		if (up == 0) {
			if (control) {
				CountSkipped(target, std::make_index_sequence<portCount>{});
				return ResultStatus::ok;
			}

			if (whileDown == Down::Fail) {
				return ResultStatus::noConnection;
			}

			// Wait: one copy on port 0, which stays queued until the connection is up. A port without a send queue cannot keep it, so
			// the caller keeps the packet instead and the send is busy, as a one-link chain with no queue is.
			if constexpr (!HopTypeOf<0>::sendQueued) {
				return ResultStatus::busy;
			}

			if (!RoomOn(0, false, std::make_index_sequence<portCount>{})) {
				return ResultStatus::busy;
			}

			ResultStatus status = ResultStatus::ok;
			StageEach(packet, meta.flags, 0, false, portCount, caller, status, std::make_index_sequence<portCount>{});
			return status;
		}

		if (control) {
			CountSkipped(target, std::make_index_sequence<portCount>{});
		}

		if (!RoomOn(target, true, std::make_index_sequence<portCount>{})) {
			return ResultStatus::busy;
		}

		ResultStatus status = ResultStatus::ok;
		StageEach(packet, meta.flags, target, true, portCount, caller, status, std::make_index_sequence<portCount>{});
		return status;
	}


	// Whether a target port is the one a send names: the target is portCount for every port.
	static bool IsTarget(std::size_t target, std::size_t port) {
		return target == portCount || target == port;
	}


	// The ports of the target set that are up.
	template<std::size_t... Index>
	std::size_t CountUp(std::size_t target, std::index_sequence<Index...>) {
		std::size_t up = 0;
		((up += (IsTarget(target, Index) && PortLinkUp<Index>()) ? 1 : 0), ...);
		return up;
	}


	// Counts each skipped control copy on a down port under linkDown there (design 4.4).
	template<std::size_t... Index>
	void CountSkipped(std::size_t target, std::index_sequence<Index...>) {
		((IsTarget(target, Index) && !PortLinkUp<Index>() ? DropSkipped<Index>() : void()), ...);
	}


	// Counts a control copy skipped on a down port, under linkDown of that port.
	template<std::size_t Port>
	void DropSkipped() {
		if constexpr (countDrops) {
			CountDrop(HopOf<Port>().drops.Get().linkDown);
		}
	}


	// Whether every port that will take a copy has room for it: a full send queue has none. With upOnly, a down port takes no copy and is
	// not checked; a port without a queue sends in the call.
	template<std::size_t... Index>
	bool RoomOn(std::size_t target, bool upOnly, std::index_sequence<Index...>) {
		bool room = true;
		((room = room && (!IsTarget(target, Index) || (upOnly && !PortLinkUp<Index>()) || HopRoom<Index>())), ...);
		return room;
	}


	// Whether a port has room for one packet now: a port with a send queue that is full has none, and a port without a queue takes one
	// only when its hop is ready for it. The check comes before any copy is staged, so a busy port refuses the whole send.
	template<std::size_t Port>
	bool HopRoom() {
		if constexpr (HopTypeOf<Port>::sendQueued) {
			// A half-duplex hop encodes no packet while its frame is being written or its echo is waited for; the reference must stay.
			if constexpr (HopTypeOf<Port>::halfDuplex) {
				if (HopOf<Port>().framedState.Get().valid || !EchoReady<Port>(ReadNow())) {
					return false;
				}
			}

			return !HopOf<Port>().control.Full();
		} else {
			return DirectAdmit<Port>(false, ReadNow()) == ResultStatus::ok;
		}
	}


	// Gives the packet to every target port except the skipped one, and with upOnly only to a port that is up. The arrival port of a
	// forward is skipped; a fan-out from this node skips none (portCount).
	template<std::size_t... Index>
	void StageEach(std::span<const uint8> packet, uint8 flags, std::size_t target, bool upOnly, std::size_t skip, bool caller,
		ResultStatus& status, std::index_sequence<Index...>) {
		((IsTarget(target, Index) && Index != skip && (!upOnly || PortLinkUp<Index>())
				? StageInto<Index>(packet, flags, caller, status)
				: void()), ...);
	}


	template<std::size_t Port>
	void StageInto(std::span<const uint8> packet, uint8 flags, bool caller, ResultStatus& status) {
		ResultStatus result = StageHop<Port>(packet, flags, caller);
		if (status == ResultStatus::ok) {
			status = result;
		}
	}


	// The buffer of one step of the port's hop, chosen by the parity of its entry: the step at an even index writes the hop's first
	// buffer, the one at an odd index the second, as a one-link chain's steps do.
	template<std::size_t Port, std::size_t Parity>
	std::span<uint8> HopStepBuffer() {
		static_assert(Parity < 2, "a step's parity is zero or one");
		if constexpr (Parity == 0) {
			return HopOf<Port>().sendA.Span();
		} else {
			return HopOf<Port>().sendB.Span();
		}
	}


	// Applies the port's transforms to the packet, in chain order, and returns the encoded packet, which is in the hop's buffer that the
	// last transform wrote. status is ok, or the refusal of a transform, and the packet is then empty. A transform gets the packet's
	// flags; the peer does not go below the address block.
	template<std::size_t Port, std::size_t Index = 0>
	std::span<const uint8> EncodeHop(std::span<const uint8> packet, uint8 flags, ResultStatus& status) {
		if constexpr (Index >= HopTypeOf<Port>::count) {
			return packet;
		} else {
			using Entry = std::tuple_element_t<Index, typename HopTypeOf<Port>::Tuple>;
			if constexpr (Entry::kind == BlockKind::transform) {
				Meta meta{};
				meta.flags = flags;
				std::span<uint8> out = HopStepBuffer<Port, Index % 2>();
				Result<std::size_t> encoded = std::get<Index>(HopOf<Port>().blocks).Encode(meta, packet, out);
				if (encoded.IsErr()) {
					status = encoded.Error();
					return std::span<const uint8>();
				}

				if (encoded.Value() > out.size()) {
					status = ResultStatus::messageTooLong;
					return std::span<const uint8>();
				}

				return EncodeHop<Port, Index + 1>(out.first(encoded.Value()), flags, status);
			} else {
				return EncodeHop<Port, Index + 1>(packet, flags, status);
			}
		}
	}


	// Gives one finished packet to the port's hop: its transforms encode it, then its send queue takes it, or its link in the call when
	// the hop has no queue. A transform's refusal goes back to a caller; a packet with no caller counts it as a transform error.
	template<std::size_t Port>
	ResultStatus StageHop(std::span<const uint8> packet, uint8 flags, bool caller) {
		if constexpr (!HopTypeOf<Port>::sendQueued) {
			// A hop without a queue gives its packet to the link in the call. It takes no packet while a frame is being written or the
			// framing's gap has not passed, so the caller keeps it, as a one-link chain does.
			ResultStatus admit = DirectAdmit<Port>(false, ReadNow());
			if (admit != ResultStatus::ok) {
				return admit;
			}
		}

		ResultStatus status = ResultStatus::ok;
		std::span<const uint8> encoded = EncodeHop<Port>(packet, flags, status);
		if (status != ResultStatus::ok) {
			if (!caller && status != ResultStatus::busy) {
				Drop<Port>(&DropCounts::transformError);
			}

			return status;
		}

		if constexpr (HopTypeOf<Port>::sendQueued) {
			ResultStatus result = HopOf<Port>().control.Push(encoded, flags);
			NoteControlFill<Port>(result);
			return result;
		} else {
			return SendDirect<Port>(encoded, flags, false);
		}
	}


	// The body of Send. Runs in the critical section of a concurrent stack.
	ResultStatus SendLocked(std::span<const uint8> payload, const MetaType& meta) {
		if constexpr (!inMemory) {
			if (!Ready()) {
				return ResultStatus::notReady;
			}
		}

		if (payload.size() > built.settings.maxPayload) {
			return ResultStatus::messageTooLong;
		}

		ResultStatus admit = AdmitApplication();
		if (admit != ResultStatus::ok) {
			return admit;
		}

		return SendFrom<0>(payload, meta, Lane::control, true);
	}


	// The send of a handle's outbox on a concurrent stack: the layer keeps what it is given and sends from its own Process.
	static ResultStatus RefusedSendThunk(void*, std::span<const uint8>, const MetaType&) {
		return ResultStatus::notSupported;
	}


	// The application-side send into the blocks from From on: the packet enters at From, from the caller's context. A refusal goes back to
	// the caller and none is counted. Only a stack that is not concurrent has one (LayerOutbox).
	template<std::size_t From>
	static ResultStatus AppSendThunk(void* owner, std::span<const uint8> packet, const MetaType& meta) {
		Stack* self = static_cast<Stack*>(owner);
		return self->template AppSend<From>(packet, meta);
	}


	template<std::size_t From>
	ResultStatus AppSend(std::span<const uint8> packet, const MetaType& meta) {
		if constexpr (!inMemory) {
			if (!Ready()) {
				return ResultStatus::notReady;
			}
		}

		if (packet.size() > packetBytes) {
			return ResultStatus::messageTooLong;
		}

		ResultStatus admit = AdmitApplication();
		if (admit != ResultStatus::ok) {
			return admit;
		}

		return SendFrom<From>(packet, meta, Lane::control, true);
	}


	// The send of a concurrent stack. The payload is checked for its size, then copied into the staging ring under a short critical section:
	// the ring's head is written from any task, so the push cannot run beside another push. Busy when the ring is full.
	ResultStatus StageSend(std::span<const uint8> payload, const MetaType& meta) {
		if constexpr (!inMemory) {
			if (!Ready()) {
				return ResultStatus::notReady;
			}
		}

		if (payload.size() > built.settings.maxPayload) {
			return ResultStatus::messageTooLong;
		}

		System::CriticalSection(true);
		ResultStatus status = StagePush(payload, meta);
		System::CriticalSection(false);
		return status;
	}


	// The staging push, in the critical section of StageSend. Under Fail a down connection refuses the payload, as SendLocked does.
	ResultStatus StagePush(std::span<const uint8> payload, const MetaType& meta) {
		if constexpr (hasLinkState) {
			if (whileDown == Down::Fail && !LinkUp()) {
				return ResultStatus::noConnection;
			}
		}

		ResultStatus status = staged.Push(payload, meta.flags);
		if constexpr (hasAddress && stageQueued) {
			if (status == ResultStatus::ok) {
				uint32 slot = (static_cast<uint32>(stagePeers.Get().head) + staged.Count() - 1) % stageCapacity;
				stagePeers.Get().peers[slot] = PeerArgFrom(meta);
			}
		}

		return status;
	}


	// Moves the staged packets to the control queue, oldest first, from Process in its own context. A packet that the control queue or a
	// layer refuses as busy stays staged for the next call. Any other refusal is counted where it happens (SendFrom counts it, since the
	// packet has no caller), and the packet is taken out. Under Fail, a packet drained while the connection is down is dropped and counted.
	template<std::size_t Port = 0>
	void DrainStaged([[maybe_unused]] uint32 now) {
		std::span<const uint8> packet;
		uint8 flags = 0;
		uint8 peer = 0;
		while (StagedFront(packet, flags, peer)) {
			if (LayerHolding()) {
				return;
			}

			// A half-duplex hop encodes no packet while its frame is being written or its echo is waited for; the reference must stay.
			if constexpr (HopTypeOf<Port>::halfDuplex) {
				if (HopOf<Port>().framedState.Get().valid || !EchoReady<Port>(now)) {
					return;
				}
			}

			if constexpr (sendQueued) {
				if (HopOf<Port>().control.Full()) {
					return;
				}

				if constexpr (hasLinkState) {
					if (whileDown == Down::Fail && !LinkUp()) {
						StagedPop();
						DropLinkDown(1);
						continue;
					}
				}
			} else {
				// Without a send queue the connection is checked first: a packet staged before a down under Fail is dropped and counted.
				if constexpr (hasLinkState) {
					if (whileDown == Down::Fail && !HopOf<Port>().linkRecord.Get().connected) {
						StagedPop();
						DropLinkDown(1);
						continue;
					}
				}

				if (DirectAdmit(false, now) != ResultStatus::ok) {
					return;
				}
			}

			MetaType meta{};
			meta.flags = flags;
			if constexpr (hasAddress) {
				meta.peer = peer;
			}

			if (SendFrom<0>(packet, meta, Lane::control, false) == ResultStatus::busy) {
				return;
			}

			StagedPop();
		}
	}


	// The oldest staged packet, without taking it out. Its bytes stay valid until StagedPop: a slot that is held is not written by Send.
	// The read of the indexes is in a short critical section, since another task's push writes the head.
	bool StagedFront(std::span<const uint8>& packet, uint8& flags, uint8& peer) {
		System::CriticalSection(true);
		bool found = staged.Front(packet, flags) == ResultStatus::ok;
		if constexpr (hasAddress && stageQueued) {
			if (found) {
				peer = stagePeers.Get().peers[stagePeers.Get().head];
			}
		} else {
			(void)peer;
		}

		System::CriticalSection(false);
		return found;
	}


	// Drops the oldest staged packet, in a short critical section: the tail is one of the indexes a push reads. The peer ring advances
	// with it.
	void StagedPop() {
		System::CriticalSection(true);
		staged.Pop();
		if constexpr (hasAddress && stageQueued) {
			stagePeers.Get().head = static_cast<uint16>((static_cast<uint32>(stagePeers.Get().head) + 1) % stageCapacity);
		}

		System::CriticalSection(false);
	}


	// Gives each layer that declares wantsOwner the address of the layer, to the Reliable layer below it. The chain's options gave that
	// layer the owner handlers (WiredOptionsOf), so its outcomes and restarts reach the layer with the owner pointer.
	template<std::size_t Index>
	constexpr void SetOwners() {
		if constexpr (Index < count) {
			using Entry = std::tuple_element_t<Index, Tuple>;
			if constexpr (Entry::WantsOwner()) {
				static_assert(Index + 1 < count, "a layer that declares wantsOwner has no block below it: its owner goes to the layer below");
				if constexpr (Index + 1 < count) {
					using Below = std::tuple_element_t<Index + 1, Tuple>;
					static_assert(TakesOwnerOf<typename Below::BlockType, typename Entry::BlockType> || Entry::OwnerOptional(),
						"the block below a layer that declares wantsOwner must take its owner: use Vub::Reliable");
					if constexpr (TakesOwnerOf<typename Below::BlockType, typename Entry::BlockType>) {
						std::get<Index + 1>(blocks).SetOwner(static_cast<void*>(&std::get<Index>(blocks)));
					}
				}
			}

			SetOwners<Index + 1>();
		}
	}


	// The counters a layer reads through CountingOutbox::Counters. Only the outbox of a layer that declares usesCounters gets the function.
	static StackCounters CountersThunk(void* owner) {
		Stack* self = static_cast<Stack*>(owner);
		return self->Snapshot();
	}


	// The counters as one value: the drop counters, the resends and peer restarts of the Reliable layer (zero when the chain has none, or
	// it is not Counted), and the high-water marks (zero unless the stack is HighWater).
	template<std::size_t Port = 0>
	StackCounters Snapshot() const {
		StackCounters snapshot;
		if constexpr (countDrops) {
			snapshot.drops = DropCountersSnapshot();
		}

		CollectReliable<0>(snapshot);
		if constexpr (highWater) {
			snapshot.highWaterRing = HopOf<Port>().highWaterState.Get().ring;
			snapshot.highWaterControl = HopOf<Port>().highWaterState.Get().control;
		}

		return snapshot;
	}


	template<std::size_t Index>
	void CollectReliable(StackCounters& snapshot) const {
		if constexpr (Index < count) {
			if constexpr (ReportsCounts<StoredAt<Index>>) {
				snapshot.resends = std::get<Index>(blocks).Resends();
				snapshot.peerRestarts = std::get<Index>(blocks).PeerRestarts();
			}

			CollectReliable<Index + 1>(snapshot);
		}
	}


	// The high-water mark of the receive side: the fill of the receive ring on a byte-stream link, of the receive queue on a packet link.
	// Nothing is built when the stack is not HighWater().
	template<std::size_t Port = 0>
	void NoteReceiveFill() {
		if constexpr (highWater) {
			auto& hop = HopOf<Port>();
			if constexpr (HopTypeOf<Port>::streamLink) {
				RaiseHighWater(hop.highWaterState.Get().ring, ReceiveRingSize<Port>(hop));
			} else {
				RaiseHighWater(hop.highWaterState.Get().ring, hop.rxQueue.Count());
			}
		}
	}


	// The high-water mark of the control queue, after a packet was queued (status ok). Nothing is built when the stack is not HighWater().
	template<std::size_t Port = 0>
	void NoteControlFill(ResultStatus status) {
		if constexpr (highWater && HopTypeOf<Port>::sendQueued) {
			if (status == ResultStatus::ok) {
				auto& hop = HopOf<Port>();
				RaiseHighWater(hop.highWaterState.Get().control, hop.control.Count());
			}
		}
	}


	// Puts a finished packet on its lane: a queue, or the one bulk slot. The own lane is used only by a chain that has an own queue.
	template<std::size_t Port = 0>
	ResultStatus Stage(std::span<const uint8> packet, const Meta& meta, Lane lane) {
		if constexpr (sendQueued) {
			if constexpr (peersReport) {
				if (lane == Lane::own) {
					return HopOf<Port>().ownQueue.Push(packet, meta.flags);
				}
			}

			if (lane == Lane::control) {
				if constexpr (highWater) {
					ResultStatus status = HopOf<Port>().control.Push(packet, meta.flags);
					NoteControlFill(status);
					return status;
				} else {
					return HopOf<Port>().control.Push(packet, meta.flags);
				}
			}
		} else {
			if (lane == Lane::control) {
				return SendDirect(packet, meta.flags, false);
			}

			if (lane == Lane::own) {
				return SendDirect(packet, meta.flags, true);
			}
		}

		if constexpr (hasBulk) {
			auto& hop = HopOf<Port>();
			CopyBytes(hop.held.Span().data(), packet.data(), packet.size());
			hop.heldState.Get().length = static_cast<uint16>(packet.size());
			hop.heldState.Get().flags = meta.flags;
			hop.heldState.Get().slot = HeldState::heldSlot;
			return ResultStatus::ok;
		} else {
			return ResultStatus::notSupported;
		}
	}


	// The address block of the chain, and the helpers that free a peer's index: the block's Expire in Process, and the Forget of a peer.
	auto& AddressBlock() requires (hasAddress) {
		return std::get<addressIndex>(blocks);
	}


	// Frees each peer the block expires at this time, one per call of the block, and resets its index in the layers. A block without an
	// Expire member has no idle time, so nothing expires.
	void ExpirePeers(uint32 now) {
		if constexpr (requires { AddressBlock().Expire(now, nullptr); }) {
			for (;;) {
				Result<uint8> freed = AddressBlock().Expire(now, nullptr);
				if (freed.IsErr() || freed.Value() == noPeerIndex) {
					return;
				}

				FreePeer(freed.Value());
			}
		} else {
			(void)now;
		}
	}


	// The index of a freed peer reaches every layer that keeps state per peer, so the layer closes what it holds for the old peer.
	void FreePeer(uint8 peer) {
		ResetPeersAt<0>(peer);
	}


	template<std::size_t Index>
	void ResetPeersAt(uint8 peer) {
		if constexpr (Index < count) {
			using Entry = std::tuple_element_t<Index, Tuple>;
			if constexpr (Entry::kind == BlockKind::layer && requires(typename Entry::BlockType& layer) { layer.ResetPeer(uint8{0}); }) {
				std::get<Index>(blocks).ResetPeer(peer);
			}

			ResetPeersAt<Index + 1>(peer);
		}
	}


	// Runs the blocks below the chain's top on a received packet, bottom first. Layers and transforms: a decode error drops the packet
	// and counts it; a layer that keeps the packet ends the walk. An addressed chain keeps the packet's meta in walkMeta: the address block
	// sets the peer and the reach there, and the layers above it take them. The signature is the one of a chain without an address block:
	// its walk compiles to the same code.
	template<std::size_t Below, std::size_t Port = 0>
	ResultStatus ReceiveBelow(std::span<uint8> packet) {
		if constexpr (Below == 0) {
			if constexpr (hasAddress) {
				addressReceiveFn(walkMeta.Get(), packet);
			} else {
				Meta meta{};
				receiveFn(meta, packet);
			}

			return ResultStatus::ok;
		} else {
			using Entry = std::tuple_element_t<Below - 1, Tuple>;
			MetaType meta{};
			if constexpr (hasAddress) {
				meta = walkMeta.Get();
			}

			if constexpr (Entry::kind == BlockKind::address) {
				// The header is read here: a packet for another node is refused (counted) or ignored, and the block's peer is the sender's.
				// The arrival port is the port the packet came in on (Port): the route is learned from it, and a forward leaves by the others.
				Result<Arrival> arrival = std::get<Below - 1>(blocks).Read(static_cast<uint8>(Port), packet, ReadNow());
				if (arrival.IsErr()) {
					Drop<Port>(&DropCounts::layerError);
					return arrival.Error();
				}

				const Arrival& read = arrival.Value();
				if constexpr (addressHasTtl) {
					walkMeta.Get().ttl = read.ttl;
				}

				if (read.verdict == Verdict::ignore) {
					return ResultStatus::ok;
				}

				if constexpr (hasRoutes) {
					if (read.verdict == Verdict::own || read.verdict == Verdict::forward || read.verdict == Verdict::ownAndForward) {
						routes.Get().Learn(read.source, static_cast<uint8>(Port), ReadNow());
					}
				}

				if constexpr (hasPorts) {
					// A forward goes to the other ports (design 4.3). A packet that is also for this node is delivered below, after the copies.
					if (read.verdict == Verdict::forward || read.verdict == Verdict::ownAndForward) {
						ResultStatus forwarded = ForwardFrom<Port>(packet, read);
						if (read.verdict == Verdict::forward) {
							return forwarded;
						}
					}
				}

				bool delivered = read.verdict == Verdict::own || read.verdict == Verdict::ownAndForward;
				if (!delivered || read.consumed > packet.size()) {
					Drop<Port>(&DropCounts::layerError);
					return ResultStatus::invalidData;
				}

				MetaType& carried = walkMeta.Get();
				SetPeerOf(carried, read.peer);
				carried.reach = read.reach;
				return ReceiveBelow<Below - 1, Port>(packet.subspan(read.consumed));
			} else if constexpr (Entry::kind == BlockKind::transform) {
				Result<std::size_t> decoded = std::get<Below - 1>(blocks).Decode(meta, packet);
				if (decoded.IsErr()) {
					Drop<Port>(&DropCounts::transformError);
					return decoded.Error();
				}

				if (decoded.Value() > packet.size()) {
					Drop<Port>(&DropCounts::transformError);
					return ResultStatus::invalidData;
				}

				return ReceiveBelow<Below - 1, Port>(packet.first(decoded.Value()));
			} else if constexpr (Entry::kind == BlockKind::layer) {
				Result<Taken> taken = std::get<Below - 1>(blocks).Take(meta, packet);
				if (taken.IsErr()) {
					Drop<Port>(&DropCounts::layerError);
					return taken.Error();
				}

				if (!taken.Value().deliver) {
					return ResultStatus::ok;
				}

				if (taken.Value().consumed > packet.size()) {
					Drop<Port>(&DropCounts::layerError);
					return ResultStatus::invalidData;
				}

				return ReceiveBelow<Below - 1, Port>(packet.subspan(taken.Value().consumed));
			} else {
				return ReceiveBelow<Below - 1, Port>(packet);
			}
		}
	}


	// Walks one received packet of the port Port up the chain. The walk of a stack with ports starts at the address, its last block.
	template<std::size_t Port = 0>
	void ReceivePacket(std::span<uint8> packet) {
		if constexpr (hasAddress) {
			walkMeta.Get() = MetaType{};
		}

		(void)ReceiveBelow<receiveStart, Port>(packet);
	}


	// Forwards a packet that arrived on port Port (design 4.3). The count is lowered in place, then the copies go to the target ports: the
	// route's port for a unicast with a known route (Forward and a route to another port), else every port but the arrival port. A unicast
	// whose route is the arrival port is refused, counted as a layer error, since the destination is behind the port it came from.
	template<std::size_t Port>
	ResultStatus ForwardFrom(std::span<uint8> packet, const Arrival& read) {
		AddressBlock().Forwarded(packet);
		std::size_t target = portCount;
		if (read.verdict == Verdict::forward && read.reach == Reach::own) {
			if constexpr (hasRoutes) {
				Result<uint8> port = routes.Get().Find(read.destination, ReadNow());
				if (port.IsOk()) {
					if (port.Value() == Port) {
						Drop<Port>(&DropCounts::layerError);
						return ResultStatus::invalidData;
					}

					target = port.Value();
				}
			}
		}

		ResultStatus status = ResultStatus::ok;
		ForwardEach<Port>(packet, target, status, std::make_index_sequence<portCount>{});
		return status;
	}


	// Queues one copy of a forwarded packet on each target port, except the arrival port and the ports that are down. A port that is down
	// under Fail takes no copy and counts forwardLinkDown; under Wait the copy waits in its queue like any other (design 4.3 step 3).
	template<std::size_t ArrivalPort, std::size_t... Index>
	void ForwardEach(std::span<const uint8> packet, std::size_t target, ResultStatus& status, std::index_sequence<Index...>) {
		((IsTarget(target, Index) && Index != ArrivalPort ? ForwardTo<Index>(packet, status) : void()), ...);
	}


	template<std::size_t Port>
	void ForwardTo(std::span<const uint8> packet, ResultStatus& status) {
		// A half-duplex hop encodes no packet while its frame is being written or its echo is waited for; the reference must stay.
		if constexpr (HopTypeOf<Port>::halfDuplex) {
			if (HopOf<Port>().framedState.Get().valid || !EchoReady<Port>(ReadNow())) {
				CountForward(&ForwardCounts::forwardQueueFull);
				return;
			}
		}

		// The copy goes through the outgoing port's own transforms before it is measured or queued (design 4.3 step 3).
		ResultStatus encodedStatus = ResultStatus::ok;
		std::span<const uint8> encoded = EncodeHop<Port>(packet, 0, encodedStatus);
		if (encodedStatus != ResultStatus::ok) {
			CountForward(&ForwardCounts::forwardEncodeError);
			if (status == ResultStatus::ok) {
				status = encodedStatus;
			}

			return;
		}

		if (encoded.size() > PortMaxPacket<Port>()) {
			CountForward(&ForwardCounts::forwardTooLong);
			return;
		}

		if constexpr (HopTypeOf<Port>::sendQueued) {
			if (!PortLinkUp<Port>() && whileDown == Down::Fail) {
				CountForward(&ForwardCounts::forwardLinkDown);
				return;
			}

			ResultStatus result = HopOf<Port>().control.Push(encoded, 0);
			NoteControlFill<Port>(result);
			if (result == ResultStatus::busy) {
				CountForward(&ForwardCounts::forwardQueueFull);
			} else if (result != ResultStatus::ok) {
				CountForward(&ForwardCounts::forwardTooLong);
			}

			if (status == ResultStatus::ok) {
				status = result;
			}
		} else {
			// A copy that waits for the link in the call is dropped and counted while the hop is not ready: a down port under Fail, or a
			// frame that is still being written or a framing's gap.
			if (!PortLinkUp<Port>() && whileDown == Down::Fail) {
				CountForward(&ForwardCounts::forwardLinkDown);
				return;
			}

			if (DirectAdmit<Port>(false, ReadNow()) != ResultStatus::ok) {
				CountForward(&ForwardCounts::forwardQueueFull);
				return;
			}

			ResultStatus result = SendDirect<Port>(encoded, 0, false);
			if (result == ResultStatus::busy) {
				CountForward(&ForwardCounts::forwardQueueFull);
			}

			if (status == ResultStatus::ok) {
				status = result;
			}
		}
	}


	// The largest packet the port's link takes.
	template<std::size_t Port>
	static constexpr std::size_t PortMaxPacket() {
		return TraitsOf<typename HopTypeOf<Port>::LinkType>().maxPacket;
	}


	// Counts one failure of a forwarded copy (design 4.6). A chain without CountDrops or without ports keeps no forwarding counter.
	void CountForward(uint16 ForwardCounts::*counter) {
		if constexpr (hasPorts && countDrops) {
			CountDrop(forwardCounts.Get().*counter);
		}
	}


	// Counts a reply to a broadcast whose source is not in the peer table. A stack without CountDrops counts nothing.
	void CountNoPeerReply() {
		if constexpr (countDrops) {
			CountDrop(noPeerReplies.Get());
		}
	}


	// The state of a port, the one a per-link function works on. A one-link chain has no port of its own: its state is the stack, so the
	// function reads the members of the stack through an alias the compiler knows is *this (section 7.3, H1). A chain with ports
	// returns the port's Hop here.
	template<std::size_t Port>
	Stack& HopOf() requires (!hasPorts && Port == 0) {
		return *this;
	}


	template<std::size_t Port>
	const Stack& HopOf() const requires (!hasPorts && Port == 0) {
		return *this;
	}


	// The hop of a port: its state, in port order.
	template<std::size_t Port>
	auto& HopOf() requires (hasPorts) {
		static_assert(Port < portCount, "the stack has no port with this index");
		return std::get<(Port < portCount ? Port : 0)>(ports);
	}


	template<std::size_t Port>
	const auto& HopOf() const requires (hasPorts) {
		static_assert(Port < portCount, "the stack has no port with this index");
		return std::get<(Port < portCount ? Port : 0)>(ports);
	}


	// Whether one port's link is up. A port whose link cannot report is always up. The port's own state is the one Process sampled last.
	template<std::size_t Port>
	bool PortLinkUp() {
		if constexpr (HopTypeOf<Port>::hasLinkState) {
			return HopOf<Port>().linkRecord.Get().linkUp;
		} else {
			return true;
		}
	}


	template<std::size_t... Index>
	bool AnyPortLinkUp(std::index_sequence<Index...>) {
		return (false || ... || PortLinkUp<Index>());
	}


	// Whether the port with a runtime index is up: a chain with ports picks the port by index at run time.
	template<std::size_t... Index>
	bool PortLinkUpAt(std::size_t port, std::index_sequence<Index...>) {
		bool up = false;
		((port == Index ? (up = PortLinkUp<Index>(), true) : false), ...);
		return up;
	}


	// The link state of a peer: the state of the port its route names, or any port that is up when no route is known.
	bool PeerLinkUp(uint8 peer) {
		if constexpr (hasPorts) {
			if constexpr (hasRoutes) {
				Result<std::span<const uint8>> address = AddressBlock().AddressOf(peer);
				if (address.IsOk()) {
					Result<uint8> port = routes.Get().Find(address.Value(), ReadNow());
					if (port.IsOk()) {
						return PortLinkUpAt(port.Value(), std::make_index_sequence<portCount>{});
					}
				}
			}

			return AnyPortLinkUp(std::make_index_sequence<portCount>{});
		} else {
			return HopOf<0>().linkRecord.Get().linkUp;
		}
	}


	// Takes the received bytes out of the ring, through the framing. A byte-stream link only. A framing that uses time gets each byte with
	// its time, and is then polled with the time of this call, so a frame that ends in silence comes out.
	template<std::size_t Port>
	void DrainRing(uint32 now) {
		auto& hop = HopOf<Port>();
		if constexpr (HopTypeOf<Port>::streamLink) {
			if constexpr (HopTypeOf<Port>::framingTimed) {
				uint8 value = 0;
				uint32 stamp = 0;
				while (hop.timed.TryPop(value, stamp)) {
					std::size_t length = 0;
					FrameStatus state = std::get<HopTypeOf<Port>::framingIndex>(hop.blocks).Push(value, stamp, hop.rx.Span(), length);
					HandleFrame<Port>(state, length);
				}

				std::size_t length = 0;
				FrameStatus state = std::get<HopTypeOf<Port>::framingIndex>(hop.blocks).Poll(now, hop.rx.Span(), length);
				HandleFrame<Port>(state, length);
			} else {
				using FramingType = std::remove_reference_t<decltype(std::get<HopTypeOf<Port>::framingIndex>(hop.blocks))>;
				if constexpr (requires(FramingType& framing, std::span<const uint8> bytes, std::span<uint8> out, std::size_t& length, FrameStatus& state) {
					framing.Push(bytes, out, length, state);
				}) {
					// The framing takes a run of the ring in place. Each run is dropped from the ring before its packet is handled, so the
					// ring holds what it holds at the packet in the byte form.
					std::span<const uint8> run = hop.ring.ContiguousRun();
					while (!run.empty()) {
						std::size_t length = 0;
						FrameStatus state = FrameStatus::pending;
						std::size_t taken = std::get<HopTypeOf<Port>::framingIndex>(hop.blocks).Push(run, hop.rx.Span(), length, state);
						hop.ring.Drop(static_cast<uint16>(taken));
						HandleFrame<Port>(state, length);
						run = hop.ring.ContiguousRun();
					}
				} else {
					uint8 value = 0;
					while (hop.ring.TryPop(value)) {
						std::size_t length = 0;
						FrameStatus state = std::get<HopTypeOf<Port>::framingIndex>(hop.blocks).Push(value, hop.rx.Span(), length);
						HandleFrame<Port>(state, length);
					}
				}
			}
		}
	}


	// Applies the port's transforms to a received packet, from the link upward, in place. The span is the decoded packet; a refusal is
	// counted as a transform error and ends the walk. A chain without ports decodes its transforms in the receive walk instead.
	template<std::size_t Port, std::size_t Below>
	ResultStatus DecodeHop(std::span<uint8>& packet) {
		if constexpr (Below == 0) {
			return ResultStatus::ok;
		} else {
			using Entry = std::tuple_element_t<Below - 1, typename HopTypeOf<Port>::Tuple>;
			if constexpr (Entry::kind == BlockKind::transform) {
				Meta meta{};
				Result<std::size_t> decoded = std::get<Below - 1>(HopOf<Port>().blocks).Decode(meta, packet);
				if (decoded.IsErr()) {
					Drop<Port>(&DropCounts::transformError);
					return decoded.Error();
				}

				if (decoded.Value() > packet.size()) {
					Drop<Port>(&DropCounts::transformError);
					return ResultStatus::invalidData;
				}

				packet = packet.first(decoded.Value());
			}

			return DecodeHop<Port, Below - 1>(packet);
		}
	}


	// Acts on what the framing reports for a byte: a packet goes up the chain, a broken frame and a frame too long are counted.
	template<std::size_t Port>
	void HandleFrame(FrameStatus state, std::size_t length) {
		auto& hop = HopOf<Port>();
		switch (state) {
			case FrameStatus::packet: {
				std::span<uint8> packet = hop.rx.Span().first(length);
				// An echo is the hop's own last frame, before any decode: it is dropped here and not counted.
				if constexpr (HopTypeOf<Port>::halfDuplex) {
					if (EchoMatch<Port>(packet)) {
						break;
					}
				}

				if constexpr (hasPorts) {
					// The port's own transforms decode the packet before the address block reads it.
					if (DecodeHop<Port, HopTypeOf<Port>::count>(packet) == ResultStatus::ok) {
						ReceivePacket<Port>(packet);
					}
				} else {
					ReceivePacket<Port>(packet);
				}
				break;
			}
			case FrameStatus::broken:
				Drop<Port>(&DropCounts::framingError);
				break;
			case FrameStatus::tooLong:
				Drop<Port>(&DropCounts::tooLong);
				break;
			case FrameStatus::pending:
				break;
		}
	}


	// The stored blocks, built in chain order with the chain's wired options.
	static constexpr Storage MakeBlocks() {
		return Chain::MakeStorage();
	}


	// Takes the received packets out of the queue. A packet link only.
	template<std::size_t Port>
	void DrainQueue() {
		auto& hop = HopOf<Port>();
		if constexpr (!HopTypeOf<Port>::streamLink) {
			std::span<const uint8> packet;
			uint8 flags = 0;
			while (hop.rxQueue.Front(packet, flags) == ResultStatus::ok) {
				std::size_t length = packet.size();
				std::span<uint8> slot = hop.rx.Span();
				CopyBytes(slot.data(), packet.data(), length);
				hop.rxQueue.Pop();
				if constexpr (hasPorts) {
					// The port's own transforms decode the packet before the address block reads it.
					std::span<uint8> received = slot.first(length);
					if (DecodeHop<Port, HopTypeOf<Port>::count>(received) == ResultStatus::ok) {
						ReceivePacket<Port>(received);
					}
				} else {
					ReceivePacket<Port>(slot.first(length));
				}
			}
		}
	}


	using PeerFunction = void (*)(void*, bool);
	using DeliverFunction = ResultStatus (*)(void*, std::span<const uint8>);
	using LinkFunction = bool (*)(void*);


	template<std::size_t Index>
	void ProcessLayers(uint32 now) {
		if constexpr (Index < count) {
			using Entry = std::tuple_element_t<Index, Tuple>;
			if constexpr (Entry::kind == BlockKind::layer) {
				// The layer's bit is cleared ahead of its Process: a layer that does not send again releases the layers above it and the application.
				if constexpr (layerHolds) {
					holdState.Get().busy = static_cast<HoldMask>(holdState.Get().busy & ~LayerBit<Index>());
				}

				if constexpr (LayerUsesCounters<Index>()) {
					CountingOutboxOf<MetaType> outbox(
						this,
						&Stack::template SendThunk<Index>,
						PeerFor<Index>(),
						DeliverFor<Index>(),
						LinkFor<Index>(),
						&Stack::CountersThunk,
						LinkPeerFor<Index>()
					);
					std::get<Index>(blocks).Process(now, outbox);
				} else {
					OutboxOf<MetaType> outbox(this, &Stack::template SendThunk<Index>, PeerFor<Index>(), DeliverFor<Index>(), LinkFor<Index>(),
						LinkPeerFor<Index>());
					std::get<Index>(blocks).Process(now, outbox);
				}
			}

			ProcessLayers<Index + 1>(now);
		}
	}


	// The peer function of a layer. A layer that does not declare its peer gets none, so no code for one is made.
	template<std::size_t Index>
	static PeerFunction PeerFor() {
		using Entry = std::tuple_element_t<Index, Tuple>;
		if constexpr (Entry::ReportsPeer()) {
			return &Stack::PeerThunk;
		} else {
			return nullptr;
		}
	}


	// The deliver function of a layer. A layer that does not declare passesUp gets none, so no code for one is made.
	template<std::size_t Index>
	static DeliverFunction DeliverFor() {
		using Entry = std::tuple_element_t<Index, Tuple>;
		if constexpr (Entry::PassesUp()) {
			return &Stack::template DeliverThunk<Index>;
		} else {
			return nullptr;
		}
	}


	// The link query of a layer. Only a layer that declares usesLinkState on a chain with a reporting link, or with a port whose link reports,
	// gets one; any other layer gets none, and its outbox answers that the link is up.
	template<std::size_t Index>
	static LinkFunction LinkFor() {
		using Entry = std::tuple_element_t<Index, Tuple>;
		if constexpr (linkReports && Entry::UsesLinkState()) {
			return &Stack::LinkUpThunk;
		} else if constexpr (hasPortLinkState && Entry::UsesLinkState()) {
			return &Stack::PortsLinkUpThunk;
		} else {
			return nullptr;
		}
	}


	// The per-peer link query of a layer on a chain with an address block: the same rule as LinkFor. A chain without an address block has
	// none, and the value is empty.
	template<std::size_t Index>
	static PeerLinkOf<MetaType> LinkPeerFor() {
		using Entry = std::tuple_element_t<Index, Tuple>;
		if constexpr (IsAddressMeta<MetaType> && (linkReports || hasPortLinkState) && Entry::UsesLinkState()) {
			return &Stack::LinkPeerThunk;
		} else {
			return {};
		}
	}


	// The deliver function of the layer at Index. The packet is copied into the receive buffer, since the blocks above decode in place. The
	// receive buffer is free in Process: the bytes and packets were taken ahead of the layers running. The walk starts at the block just above
	// the layer, ReceiveBelow<Index>, and runs to the handler, as it does for a packet the layer took.
	template<std::size_t Index>
	static ResultStatus DeliverThunk(void* owner, std::span<const uint8> packet) {
		Stack* self = static_cast<Stack*>(owner);
		if (packet.size() > receiveBytes) {
			self->Drop(&DropCounts::layerError);
			return ResultStatus::messageTooLong;
		}

		std::span<uint8> slot = self->rx.Span();
		CopyBytes(slot.data(), packet.data(), packet.size());
		if constexpr (hasAddress) {
			self->walkMeta.Get() = MetaType{};
		}

		return self->template ReceiveBelow<Index>(slot.first(packet.size()));
	}


	// The outbox of a layer. The packet is at the layer's level, so it starts at the step after the layer. A packet with no caller: one
	// the layer could not send is counted, and busy is not, since the layer keeps the packet and sends it again. Under Fail, a layer's
	// packet is refused only while the link is down: a down peer does not stop it.
	template<std::size_t Index>
	static ResultStatus SendThunk(void* owner, std::span<const uint8> packet, const MetaType& meta) {
		Stack* self = static_cast<Stack*>(owner);
		ResultStatus result = self->template LayerSend<Index>(packet, meta);
		if constexpr (layerHolds) {
			// A busy send sets the bit of the sending layer (see layerHolds).
			if (result == ResultStatus::busy) {
				self->holdState.Get().busy = static_cast<HoldMask>(self->holdState.Get().busy | LayerBit<Index>());
			}
		}

		return result;
	}


	// The send of a layer's packet, from its outbox. The check comes before the layers below run on it: a busy queue, a frame in progress,
	// the gap or Ready refuse the packet with nothing taken. In a chain with a layer that declares its peer (peersReport), every layer's
	// packets go on the own lane, which is the chain's property; in any other chain they go on the control lane.
	template<std::size_t Index, std::size_t Port = 0>
	ResultStatus LayerSend(std::span<const uint8> packet, const MetaType& meta) {
		if constexpr (!inMemory) {
			if (!Ready()) {
				return ResultStatus::notReady;
			}
		}

		// A layer below that holds its packet goes first: this layer's packet is refused with nothing taken (see layerHolds).
		if constexpr (layerHolds) {
			if ((holdState.Get().busy & LayersBelowBits<Index>()) != 0) {
				return ResultStatus::busy;
			}
		}

		if (packet.size() > packetBytes) {
			Drop(&DropCounts::layerError);
			return ResultStatus::messageTooLong;
		}

		if constexpr (hasLinkState) {
			if (whileDown == Down::Fail && !HopOf<Port>().linkRecord.Get().linkUp) {
				return ResultStatus::noConnection;
			}
		}

		if constexpr (hopMembers && sendQueued) {
			// A half-duplex hop encodes no packet while its frame is being written or its echo is waited for; the reference must stay.
			if constexpr (HopTypeOf<Port>::halfDuplex) {
				if (HopOf<Port>().framedState.Get().valid || !EchoReady<Port>(ReadNow())) {
					return ResultStatus::busy;
				}
			}

			if constexpr (peersReport) {
				if (HopOf<Port>().ownQueue.Full()) {
					return ResultStatus::busy;
				}
			} else {
				if (HopOf<Port>().control.Full()) {
					return ResultStatus::busy;
				}
			}
		} else if constexpr (hopMembers) {
			ResultStatus admit = DirectAdmit(peersReport, ReadNow());
			if (admit != ResultStatus::ok) {
				return admit;
			}
		}

		if constexpr (peersReport) {
			return SendFrom<Index + 1>(packet, meta, Lane::own, false);
		} else {
			return SendFrom<Index + 1>(packet, meta, Lane::control, false);
		}
	}


	// The peer's state, as a layer declares it from its Process. The change is applied after the layers have run.
	static void PeerThunk(void* owner, bool up) {
		Stack* self = static_cast<Stack*>(owner);
		self->template HopOf<0>().linkRecord.Get().peerUp = up;
	}


	// The link's state of one port, as its link reports it. It only records the state; Process acts on it.
	template<std::size_t Port = 0>
	static void ReportLinkThunk(void* owner, bool up) {
		Stack* self = static_cast<Stack*>(owner);
		self->template HopOf<Port>().linkRecord.Get().Report(up);
	}


	// The physical link's state as of the last Process: the state the link reports, not the connection.
	static bool LinkUpThunk(void* owner) {
		Stack* self = static_cast<Stack*>(owner);
		return self->template HopOf<0>().linkRecord.Get().linkUp;
	}


	// The same for a chain with ports: whether any of its ports is up. A chain without ports does not use it, so its code is not built there.
	static bool PortsLinkUpThunk(void* owner) {
		Stack* self = static_cast<Stack*>(owner);
		return self->AnyPortLinkUp(std::make_index_sequence<portCount>{});
	}


	// The link state of a peer: the port its route names, or any port that is up when no route is known.
	static bool LinkPeerThunk(void* owner, uint8 peer) {
		Stack* self = static_cast<Stack*>(owner);
		return self->PeerLinkUp(peer);
	}


	// The receiver of this stack, for a link that receives in an interrupt or is polled. Its functions are the stack's Feed and FeedPacket
	// of that port, and its room, so a byte or a packet that does not fit counts as it does for the application.
	template<std::size_t Port = 0>
	Receiver MakeReceiver() {
		if constexpr (HopTypeOf<Port>::streamLink) {
			return Receiver(this, &Stack::template ReceiveBytesThunk<Port>, nullptr, &Stack::template RoomThunk<Port>);
		} else {
			return Receiver(this, nullptr, &Stack::template ReceivePacketThunk<Port>, &Stack::template RoomThunk<Port>);
		}
	}


	// Feeds the bytes of a byte-stream link. A link with a receive ring and no timed framing gives the run to the ring in one copy; a timed
	// framing keeps the time of each byte, so its bytes go through Feed one by one.
	template<std::size_t Port = 0>
	static void ReceiveBytesThunk(void* owner, std::span<const uint8> bytes) {
		Stack* self = static_cast<Stack*>(owner);
		if constexpr (HopTypeOf<Port>::framingTimed) {
			for (uint8 value : bytes) {
				self->template Feed<Port>(value);
			}
		} else {
			self->template FeedRun<Port>(bytes);
		}
	}


	// Takes a run of received bytes into the receive ring of a byte-stream link without timed framing. The ring takes the bytes it has room
	// for in one copy. The bytes it has no room for are counted as Feed counts them, one per byte, so the drop counts are those of Feed.
	template<std::size_t Port>
	void FeedRun(std::span<const uint8> bytes) {
		if constexpr (!inMemory) {
			if (!Ready()) {
				return;
			}
		}

		auto& hop = HopOf<Port>();
		std::size_t stored = hop.ring.Push(bytes);
		if (stored > 0) {
			NoteReceiveFill();
		}

		for (std::size_t index = stored; index < bytes.size(); index++) {
			DropIsr(&DropState::ringFullIsr);
		}
	}


	// Feeds one packet of a packet link through FeedPacket.
	template<std::size_t Port = 0>
	static void ReceivePacketThunk(void* owner, std::span<const uint8> packet) {
		Stack* self = static_cast<Stack*>(owner);
		self->template FeedPacket<Port>(packet);
	}


	// The room of the receive ring (a byte-stream link) or of the receive queue (a packet link).
	template<std::size_t Port = 0>
	static std::size_t RoomThunk(void* owner) {
		Stack* self = static_cast<Stack*>(owner);
		if constexpr (HopTypeOf<Port>::streamLink) {
			return ReceiveRingFree<Port>(self->template HopOf<Port>());
		} else {
			return static_cast<std::size_t>(receiveCapacity - self->template HopOf<Port>().rxQueue.Count());
		}
	}


	// Reads what the link reported since the last Process: whether it fell, and the state it reports. The falls are read first. The report
	// writes the state ahead of counting a fall, so a state read after the count is at least as recent as the fall. A fall reported after the
	// count is read is seen by the next Process.
	template<std::size_t Port>
	void SampleLink(uint32 now) {
		auto& hop = HopOf<Port>();
		LinkRecord& record = hop.linkRecord.Get();
		uint16 falls = record.reportedFalls;
		bool fallen = falls != record.seenFalls;
		record.seenFalls = falls;
		record.linkUp = record.reportedUp;
		ApplyConnection<Port>(now, fallen, record.linkUp);
	}


	// Applies the connection: the link's state and the peer's. A fall of the link is a down even when the link came back up ahead of this
	// Process. A fall while the stack is already down is not a down: the framing and the receive ring are left as they are. A change in
	// either direction resets the framing. On a down the queued packets and the receive ring are dropped as DropOnDown says. The layers are
	// told of each change, in chain order.
	template<std::size_t Port>
	void ApplyConnection(uint32 now, bool fallen, bool linkUpNow) {
		auto& hop = HopOf<Port>();
		LinkRecord& record = hop.linkRecord.Get();
		bool next = linkUpNow && record.peerUp;
		bool wentDown = record.connected && (fallen || !next);
		if (!wentDown && next == record.connected) {
			return;
		}

		if (wentDown) {
			record.connected = false;
			CountDrop(record.downs);
			if (fallen || !linkUpNow) {
				if constexpr (hasAddress) {
					// The block's optional hook (design 4.7, the contract's PortDown): this port's link went down. A block without the member
					// compiles and keeps no code for it.
					if constexpr (HasPortDown<std::remove_reference_t<decltype(AddressBlock())>>) {
						AddressBlock().PortDown(static_cast<uint8>(Port));
					}
				}

				if constexpr (hasRoutes) {
					// A link that goes down takes the routes of its port with it, so the next arrival for the address learns another port at
					// once (design 4.7). A peer that only went quiet does not: its port is still up.
					routes.Get().PortDown(static_cast<uint8>(Port));
				}
			}

			DropOnDown<Port>();
			ResetFraming<Port>();
			TellLayers<0, Port>(false, now);
			if constexpr (linkTraits.connectionIsPeer && !hasPorts) {
				PeerLostLayers<0>();
			}
		}

		if (next && !record.connected) {
			record.connected = true;
			if constexpr (resendsWanted) {
				DropResent<Port>();
			}

			ResetFraming<Port>();
			TellLayers<0, Port>(true, now);
		}
	}


	// On a down. The receive ring's bytes are dropped: a partial frame is useless after a disconnect. The frame being written starts again
	// from its first byte under Wait, and is dropped under Fail; a layer's own frame under a peer-only down is kept, since its packets
	// still go out. The packets queued for the link wait under Wait, and are dropped under Fail. A layer's own packets are kept while the
	// link is up. The packets the receive queue holds are kept: they are whole and still go up.
	template<std::size_t Port>
	void DropOnDown() {
		auto& hop = HopOf<Port>();
		LinkRecord& record = hop.linkRecord.Get();
		if constexpr (HopTypeOf<Port>::halfDuplex) {
			// A down line returns no echo.
			hop.echo.Get().pending = false;
		}

		if constexpr (HopTypeOf<Port>::streamLink) {
			DropLinkDown<Port>(ReceiveRingClear<Port>(hop));
		}

		if constexpr (HopTypeOf<Port>::streamLink && HopTypeOf<Port>::hasFraming) {
			FramedState& state = hop.framedState.Get();
			if (state.valid) {
				bool dropFrame = whileDown == Down::Fail;
				if constexpr (HopTypeOf<Port>::peersReport) {
					dropFrame = dropFrame && (!state.own || !record.linkUp);
				}

				if (dropFrame) {
					state.valid = false;
					DropLinkDown<Port>(1);
				} else {
					state.sent = 0;
				}
			}
		}

		if (whileDown == Down::Fail) {
			if constexpr (HopTypeOf<Port>::sendQueued) {
				DropQueued<Port>(hop.control);
				if constexpr (HopTypeOf<Port>::peersReport) {
					if (!record.linkUp) {
						DropQueued<Port>(hop.ownQueue);
					}
				}
			}

			if constexpr (hasBulk) {
				if (HopOf<Port>().heldState.Get().slot != HeldState::emptySlot) {
					HopOf<Port>().heldState.Get().slot = HeldState::emptySlot;
					DropLinkDown<Port>(1);
				}
			}
		}
	}


	// On the connection's return, ahead of the layers' OnLink. The copies that a layer below sends again are dropped from the queues, and
	// the other packets keep their order. The layer resends each one still wanted when it is told of the return, so the copy of a packet that
	// its requester has closed does not reach the link. A copy dropped here is not counted: the layer keeps the packet.
	template<std::size_t Port>
	void DropResent() {
		auto& hop = HopOf<Port>();
		if constexpr (HopTypeOf<Port>::sendQueued) {
			hop.control.DropFlagged(Meta::ResentBelowFlag);
			if constexpr (HopTypeOf<Port>::peersReport) {
				hop.ownQueue.DropFlagged(Meta::ResentBelowFlag);
			}
		}

		// A frame part written when the connection was lost is written again from its start under Wait. A marked one is dropped instead.
		if constexpr (HopTypeOf<Port>::framesResent) {
			if (hop.framedState.Get().valid && hop.frameMark.resent) {
				hop.framedState.Get().valid = false;
				if constexpr (HopTypeOf<Port>::halfDuplex) {
					// The marked frame is dropped before its echo, so the hop need not wait for it.
					hop.echo.Get().pending = false;
				}
			}
		}
	}


	// Drops every packet a queue holds, and counts each one as dropped.
	template<std::size_t Port, typename Queue>
	void DropQueued(Queue& queue) {
		DropLinkDown<Port>(queue.Drop(queue.Count()));
	}


	// The bytes the receive ring holds, of a byte-stream link. A snapshot, for the high-water mark and the room the link sees.
	template<std::size_t Port, typename HopStateType>
	static uint16 ReceiveRingSize(const HopStateType& hop) {
		if constexpr (HopTypeOf<Port>::framingTimed) {
			return hop.timed.Size();
		} else {
			return hop.ring.Size();
		}
	}


	// The room of the receive ring, of a byte-stream link.
	template<std::size_t Port, typename HopStateType>
	static std::size_t ReceiveRingFree(const HopStateType& hop) {
		if constexpr (HopTypeOf<Port>::framingTimed) {
			return hop.timed.GetFreeSpace();
		} else {
			return hop.ring.GetFreeSpace();
		}
	}


	// Drops the bytes the receive ring holds at the call, of a byte-stream link, and returns how many there were. Drop reads the held
	// count once, so a byte the receive interrupt stores after the call stays in the ring for the next frame.
	template<std::size_t Port, typename HopStateType>
	static std::size_t ReceiveRingClear(HopStateType& hop) {
		if constexpr (HopTypeOf<Port>::framingTimed) {
			return hop.timed.Drop(HopTypeOf<Port>::ringCapacity);
		} else {
			return hop.ring.Drop(HopTypeOf<Port>::ringCapacity);
		}
	}


	// Resets the framing of the port's hop, when the framing has a Reset.
	template<std::size_t Port>
	void ResetFraming() {
		if constexpr (HopTypeOf<Port>::streamLink && HopTypeOf<Port>::hasFraming) {
			using FramingType = std::remove_reference_t<decltype(std::get<HopTypeOf<Port>::framingIndex>(HopOf<Port>().blocks))>;
			if constexpr (requires(FramingType& framing) { framing.Reset(); }) {
				std::get<HopTypeOf<Port>::framingIndex>(HopOf<Port>().blocks).Reset();
			}
		}
	}


	// The link of a chain with ConnectionIsPeer fell: each layer that has PeerLost runs it, in chain order. A layer without it keeps no code.
	template<std::size_t Index>
	void PeerLostLayers() {
		if constexpr (Index < count) {
			using Entry = std::tuple_element_t<Index, Tuple>;
			if constexpr (Entry::kind == BlockKind::layer) {
				using LayerType = typename Entry::BlockType;
				if constexpr (requires(LayerType& layer) { layer.PeerLost(); }) {
					std::get<Index>(blocks).PeerLost();
				}
			}

			PeerLostLayers<Index + 1>();
		}
	}


	// Tells each layer that has an OnLink, in chain order, that the connection is up or down. A chain with ports gives the port index, so a
	// layer can tell which port changed; a layer of such a chain that takes only the old form without the port still works, and a one-link
	// chain keeps the old form and its rows.
	template<std::size_t Index, std::size_t Port = 0>
	void TellLayers(bool up, uint32 now) {
		if constexpr (Index < count) {
			using Entry = std::tuple_element_t<Index, Tuple>;
			if constexpr (Entry::kind == BlockKind::layer) {
				using LayerType = typename Entry::BlockType;
				if constexpr (hasPorts && requires(LayerType& layer, uint8 port, bool value, uint32 time) { layer.OnLink(port, value, time); }) {
					std::get<Index>(blocks).OnLink(static_cast<uint8>(Port), up, now);
				} else if constexpr (requires(LayerType& layer, bool value, uint32 time) { layer.OnLink(value, time); }) {
					std::get<Index>(blocks).OnLink(up, now);
				}
			}

			TellLayers<Index + 1, Port>(up, now);
		}
	}


	// Gives one packet to the link. On a byte-stream link the packet is framed into the framed buffer, and WriteFramed sends it; own says
	// whether the packet is a layer's own, which may go on while the peer is down. A framing that uses time may first ask to wait for the
	// gap: then the packet stays where it is, and the call returns false. Returns false too when a packet link is busy.
	template<std::size_t Port = 0>
	bool Offer(std::span<const uint8> packet, uint8 flags, uint32 now, [[maybe_unused]] bool own) {
		if constexpr (HopTypeOf<Port>::streamLink) {
			if constexpr (HopTypeOf<Port>::hasFraming) {
				// A half-duplex hop starts no frame while its last frame is unanswered; the caller keeps the packet.
				if (!EchoReady<Port>(now)) {
					return false;
				}

				if constexpr (HopTypeOf<Port>::framingTimed) {
					if (!std::get<HopTypeOf<Port>::framingIndex>(HopOf<Port>().blocks).Ready(now)) {
						return false;
					}
				}

				Meta meta{};
				meta.flags = flags;
				Result<std::size_t> length = std::get<HopTypeOf<Port>::framingIndex>(HopOf<Port>().blocks)
					.Frame(meta, packet, HopOf<Port>().framed.Span());
				if (length.IsErr()) {
					Drop<Port>(&DropCounts::sendError);
					return true;
				}

				auto& hop = HopOf<Port>();
				if constexpr (HopTypeOf<Port>::halfDuplex) {
					// The encoded packet is the echo reference: it stays in the hop's first send buffer until the echo came back or the
					// turnaround time passed. The buffer holds the packet already when a transform wrote it there.
					EchoState& echo = hop.echo.Get();
					std::span<uint8> reference = EchoBuffer<Port>();
					if (packet.data() != reference.data()) {
						CopyBytes(reference.data(), packet.data(), packet.size());
					}

					echo.length = static_cast<uint16>(packet.size());
					echo.sentUs = now;
					echo.pending = true;
				}

				hop.framedState.Get().length = static_cast<uint16>(length.Value());
				hop.framedState.Get().sent = 0;
				hop.framedState.Get().valid = true;
				if constexpr (HopTypeOf<Port>::framesResent) {
					hop.frameMark.resent = (flags & Meta::ResentBelowFlag) != 0;
				}

				if constexpr (HopTypeOf<Port>::peersReport) {
					hop.framedState.Get().own = own;
				}
			}

			return true;
		} else {
			ResultStatus status = HopOf<Port>().link->Send(packet);
			if (status == ResultStatus::busy) {
				return false;
			}

			if (status != ResultStatus::ok) {
				Drop<Port>(&DropCounts::sendError);
			}

			return true;
		}
	}


	// Writes the rest of the framed packet. Returns true when the packet is complete, false when the link took less than the rest. A framing
	// that uses time is told how many bytes the link took, so it can keep the gap after them.
	template<std::size_t Port = 0>
	bool WriteFramed(uint32 now) {
		if constexpr (HopTypeOf<Port>::streamLink && HopTypeOf<Port>::hasFraming) {
			auto& hop = HopOf<Port>();
			FramedState& state = hop.framedState.Get();
			std::span<const uint8> rest = std::span<const uint8>(hop.framed.Span()).subspan(state.sent, state.length - state.sent);
			Result<std::size_t> written = hop.link->Write(rest);
			if (written.IsErr()) {
				Drop<Port>(&DropCounts::sendError);
				state.valid = false;
				if constexpr (HopTypeOf<Port>::halfDuplex) {
					// Nothing reached the line, so no echo will come.
					hop.echo.Get().pending = false;
				}

				return true;
			}

			std::size_t taken = written.Value() < rest.size() ? written.Value() : rest.size();
			if constexpr (HopTypeOf<Port>::framingTimed) {
				std::get<HopTypeOf<Port>::framingIndex>(HopOf<Port>().blocks).Sent(now, taken);
			}

			state.sent = static_cast<uint16>(state.sent + taken);
			if (state.sent < state.length) {
				return false;
			}

			state.valid = false;
			if constexpr (HopTypeOf<Port>::halfDuplex) {
				// The turnaround time runs from the last byte of the frame.
				hop.echo.Get().sentUs = now;
			}

			return true;
		} else {
			return true;
		}
	}


	// Asks the layers in chain order for their next bulk packet, at most room of them. A packet that is staged stays in the held slot,
	// and the call returns 0 for it. A packet that a block below its producer refused as busy waits in the pulled slot, and the call offers
	// it again first: no layer is asked for another packet while one waits. The call returns the number of packets it dropped (each one
	// counted by SendFrom or here).
	std::size_t PullBulk(std::size_t room) {
		return PullFrom<0>(room);
	}


	template<std::size_t Index, std::size_t Port = 0>
	std::size_t PullFrom(std::size_t room) {
		if constexpr (Index >= count) {
			return 0;
		} else {
			if constexpr (Chain::template StoredMakesBulk<StoredAt<Index>>()) {
				static_assert(Index + HeldState::pulledSlot <= 255, "the chain has too many layers for the bulk slot to keep a producer's index");
				if (HopOf<Port>().heldState.Get().slot >= HeldState::pulledSlot) {
					// The walk passes the layers below the producer of the waiting packet without asking them, and offers the packet at the producer.
					if (HopOf<Port>().heldState.Get().slot == HeldState::pulledSlot + Index) {
						return OfferPulled<Index>(room);
					}
				} else {
					MetaType meta{};
					std::span<uint8> out = HopOf<Port>().pulled.Span();
					// A bulk layer's packet is cut to the room below it, so its packets (a download's START and PARTs) all fit what the blocks below take.
					constexpr std::size_t bulkRoom = RoomBelow<Index>();
					if (out.size() > bulkRoom) {
						out = out.first(bulkRoom);
					}

					Result<std::size_t> produced = std::get<Index>(blocks).Next(meta, out);
					if (produced.IsOk()) {
						if (produced.Value() > out.size()) {
							Drop(&DropCounts::layerError);
						} else {
							ResultStatus status = SendFrom<Index + 1>(out.first(produced.Value()), meta, Lane::bulk, false);
							if (status == ResultStatus::ok) {
								return 0;
							}

							if (status == ResultStatus::busy) {
								HeldState& waiting = HopOf<Port>().heldState.Get();
								waiting.length = static_cast<uint16>(produced.Value());
								waiting.flags = meta.flags;
								if constexpr (hasAddress) {
									waiting.peer.Get().value = meta.peer;
								}

								waiting.slot = static_cast<uint8>(HeldState::pulledSlot + Index);
								return 0;
							}
						}

						// The packet was dropped and counted. The layers below may still have data in this call, within the room left.
						return room > 1 ? 1 + PullFrom<Index + 1>(room - 1) : 1;
					}

					if (produced.Error() != ResultStatus::noDataAvailable) {
						Drop(&DropCounts::layerError);
					}
				}
			}

			return PullFrom<Index + 1>(room);
		}
	}


	// Offers the packet that waits in the pulled slot to the blocks below its producer. Busy keeps it for the next call. Any other answer takes
	// it out: ok puts it in the held slot, and a refusal was counted by the block that gave it, so the packet is dropped.
	template<std::size_t Index, std::size_t Port = 0>
	std::size_t OfferPulled(std::size_t room) {
		HeldState& waiting = HopOf<Port>().heldState.Get();
		MetaType meta{};
		meta.flags = waiting.flags;
		if constexpr (hasAddress) {
			meta.peer = waiting.peer.Get().value;
		}

		ResultStatus status = SendFrom<Index + 1>(HopOf<Port>().pulled.Span().first(waiting.length), meta, Lane::bulk, false);
		if (status == ResultStatus::busy) {
			return 0;
		}

		// An ok answer has put the packet in the held slot, which the send above set; any other answer drops the packet, and it was counted.
		if (status == ResultStatus::ok) {
			return 0;
		}

		waiting.slot = HeldState::emptySlot;
		return room > 1 ? 1 + PullFrom<Index + 1>(room - 1) : 1;
	}


	// Sends from the queues while the link accepts: the layers' own packets, then the control packets, then the held bulk packet, then one
	// bulk packet from a layer. Every packet taken from a queue or a layer counts toward PerProcess, whether the link took it or
	// refused it, so one call stops within PerProcess packets. Nothing is offered while the link is down. While only the peer is down, the
	// layers' own packets go, and the control and bulk packets wait. A framed packet that is partly written goes on only when it is a
	// layer's own while the peer is down.
	template<std::size_t Port = 0>
	void Egress(uint32 now) {
		std::size_t sentPackets = 0;
		while (sentPackets < perProcess) {
			// Without a peer report the connection is the link, so one state is read.
			bool connected = true;
			if constexpr (HopTypeOf<Port>::peersReport) {
				if (!HopOf<Port>().linkRecord.Get().linkUp) {
					return;
				}

				connected = HopOf<Port>().linkRecord.Get().connected;
			} else if constexpr (HopTypeOf<Port>::hasLinkState) {
				if (!HopOf<Port>().linkRecord.Get().connected) {
					return;
				}
			}

			if constexpr (HopTypeOf<Port>::streamLink && HopTypeOf<Port>::hasFraming) {
				if (HopOf<Port>().framedState.Get().valid) {
					if (!connected && !HopOf<Port>().framedState.Get().own) {
						return;
					}

					if (!WriteFramed<Port>(now)) {
						return;
					}

					continue;
				}
			}

			std::span<const uint8> packet;
			uint8 flags = 0;
			if constexpr (HopTypeOf<Port>::sendQueued) {
				if constexpr (HopTypeOf<Port>::peersReport) {
					if (HopOf<Port>().ownQueue.Front(packet, flags) == ResultStatus::ok) {
						if (!Offer<Port>(packet, flags, now, true)) {
							return;
						}

						HopOf<Port>().ownQueue.Pop();
						sentPackets++;
						continue;
					}
				}
			}

			if (!connected) {
				return;
			}

			if constexpr (HopTypeOf<Port>::sendQueued) {
				if (HopOf<Port>().control.Front(packet, flags) == ResultStatus::ok) {
					if (!Offer<Port>(packet, flags, now, false)) {
						return;
					}

					HopOf<Port>().control.Pop();
					sentPackets++;
					continue;
				}
			}

			// A half-duplex hop encodes no packet while its frame is being written or its echo is waited for.
			if constexpr (HopTypeOf<Port>::halfDuplex) {
				if (HopOf<Port>().framedState.Get().valid || !EchoReady<Port>(now)) {
					return;
				}
			}

			if constexpr (hasBulk) {
				if (HopOf<Port>().heldState.Get().slot == HeldState::heldSlot) {
					std::span<const uint8> bulk(HopOf<Port>().held.Span().data(), HopOf<Port>().heldState.Get().length);
					if (!Offer<Port>(bulk, HopOf<Port>().heldState.Get().flags, now, false)) {
						return;
					}

					HopOf<Port>().heldState.Get().slot = HeldState::emptySlot;
					sentPackets++;
					continue;
				}

				std::size_t dropped = PullBulk(perProcess - sentPackets);
				if (dropped == 0 && HopOf<Port>().heldState.Get().slot != HeldState::heldSlot) {
					return;
				}

				sentPackets += dropped;
			} else {
				return;
			}
		}
	}
};

}
