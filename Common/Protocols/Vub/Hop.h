#pragma once
#include <Protocols/Vub/Builder.h>
#include <Protocols/Vub/Chain.h>
#include <Protocols/Vub/Drops.h>
#include <Protocols/Vub/LinkState.h>
#include <Protocols/Vub/Receiver.h>
#include <Protocols/Vub/TimedRing.h>
#include <Utilities/Buffer/PacketQueue.h>
#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/CompileTime/BuilderFunction.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <tuple>
#include <type_traits>
#include <utility>

namespace Vub {


// The high-water marks of a link. Only the receive interrupt writes the ring's mark, and only the send side writes the control queue's.
struct HighWaterState {
	volatile uint8 ring = 0;
	volatile uint8 control = 0;
};


struct FramedState {
	uint16 length = 0;
	uint16 sent = 0;
	bool valid = false;
	bool own = false;
};


// The echo reference of a half-duplex hop: the packet it encoded last is in the hop's first send buffer, and this is its length and the
// time its frame was completed. A new frame starts only after the echo has come back or the turnaround time has passed.
struct EchoState {
	uint32 sentUs = 0;
	uint16 length = 0;
	bool pending = false;
};


// Whether the frame being written carries a packet that a layer below sends again (see ResentBelowFlag). Only a stream chain with such a
// layer keeps the mark; any other chain has an empty member.
struct FrameMark {
	bool resent = false;
};


struct NoFrameMark {
};


// The drop counts of a link, with the counts the receive interrupt writes. Only a stack with CountDrops() has them.
struct DropState : DropCounts {
	uint16 linkDown = 0;
	volatile uint16 ringFullIsr = 0;
	volatile uint16 queueFullIsr = 0;
	volatile uint16 tooLongIsr = 0;
};


// The state of one link of a chain, the state a per-link function works on (section 7.3, H1 of the stage 4 design). A stack with one link
// has no Hop: its stack holds the same members under the same names, so the layout of a one-link chain is unchanged. A stack with ports
// keeps one Hop per port. The members are those of section 4.1 of the design that are per link: the link and its detach, the transforms'
// and framing's buffers, the receive buffer, ring or queue, the control and own queues, the link record and the drop counts.
//
// PacketBytes is the packet bound of the chain above the hop: a port's packet holds the address header, which the hop's own chain does
// not add (the Lead amendments, "Ports as built"). The framed bound comes from it and the hop's own framing, and a stream link's receive
// bound is the same packet bound (the top chain's MaxReceive is not on the hop). A state with no port above it takes its own packet bound.
//
// CountsDrops and Marks are the chain's CountDrops() and HighWater() flags: those settings stay on the chain, so a port takes them from it.
// A state with no port above it takes its own chain's flags.
template<
	auto Make,
	std::size_t PacketBytes = Detail::ChainOf<Make>::packetBytes,
	bool CountsDrops = Detail::ChainOf<Make>::countDrops,
	bool Marks = Detail::ChainOf<Make>::highWater>
requires BuilderFunction<Make>
class HopState {
public:
	using Chain = Detail::ChainOf<Make>;
	using Builder = typename Chain::Builder;
	using Tuple = typename Chain::Tuple;
	using Blocks = typename Chain::Storage;
	using LinkType = typename Chain::LinkType;
	using Policy = typename Chain::Policy;


	static constexpr std::size_t count = Chain::count;
	static constexpr bool streamLink = Chain::streamLink;
	static constexpr bool linkReports = Chain::linkReports;
	static constexpr bool linkReceives = Chain::linkReceives;
	static constexpr bool linkPolled = Chain::linkPolled;
	static constexpr bool peersReport = Chain::peersReport;
	static constexpr bool hasLinkState = Chain::hasLinkState;
	static constexpr bool hasFraming = Chain::hasFraming;
	static constexpr std::size_t framingIndex = Chain::framingIndex;
	static constexpr bool framesResent = Chain::framesResent;
	static constexpr bool framingTimed = Chain::framingTimed;
	// A half-duplex stream hop hears its own frames and drops them: its last encoded packet is kept for the compare, and a new frame
	// starts only after the echo or the turnaround time. A port is under an address, so its hop always matches an echo.
	static constexpr bool halfDuplex = streamLink && hasFraming && TraitsOf<LinkType>().duplex == Duplex::Half;
	static constexpr bool hasSteps = Builder::HasSteps();
	static constexpr std::size_t echoParity = Builder::LastStepParity();
	static constexpr uint32 turnaroundUs = Chain::built.settings.turnaroundUs;
	static constexpr bool sendQueued = Chain::sendQueued;
	static constexpr bool countDrops = CountsDrops;
	static constexpr bool highWater = Marks;
	static constexpr std::size_t packetBytes = PacketBytes;
	static constexpr std::size_t framedBytes = Builder::FramedBoundOf(PacketBytes);
	static constexpr std::size_t receiveBytes = streamLink ? PacketBytes : Chain::receiveBytes;
	static constexpr uint16 sendCapacity = Chain::sendCapacity;
	static constexpr uint16 ringCapacity = Chain::ringCapacity;
	static constexpr uint16 receiveCapacity = Chain::receiveCapacity;


	constexpr explicit HopState(LinkType& linkObject)
		: link(&linkObject)
		, detach(link)
		, receiverDetach(link)
		, blocks(Chain::MakeStorage()) {
	}


	LinkType* link;
	[[no_unique_address]] Detach<linkReports, LinkType> detach;
	[[no_unique_address]] ReceiverDetach<linkReceives, LinkType> receiverDetach;
	// The hop's stored blocks: its transforms and its framing, with the chain's wired options. A chain without a port above its state
	// holds its own blocks here too; the link itself is the user's object and is not stored.
	[[no_unique_address]] Blocks blocks;
	// The first send buffer holds the packet last encoded, which is the echo reference of a half-duplex hop. A hop with no transform
	// has no step buffer, so it keeps the reference here; its bytes stay until the next encode, which the echo wait allows only after
	// the echo came back or the turnaround time passed.
	[[no_unique_address]] Buffer<Builder::HasStepOfParity(0) || (halfDuplex && !hasSteps), packetBytes, 1, Policy> sendA;
	[[no_unique_address]] Buffer<Builder::HasStepOfParity(1), packetBytes, 2, Policy> sendB;
	[[no_unique_address]] Buffer<streamLink && hasFraming, framedBytes, 6, Policy> framed;
	[[no_unique_address]] State<streamLink && hasFraming, FramedState, 7> framedState;
	[[no_unique_address]] std::conditional_t<framesResent, FrameMark, NoFrameMark> frameMark{};
	// The control and own queues are written and read by the main context only (the sends of the layers run in Process), so the caller holds
	// the serialization.
	[[no_unique_address]] std::conditional_t<sendQueued, PacketQueue<packetBytes, sendCapacity, Policy, RingAccess::callerLocked>, Disabled<8>> control;
	[[no_unique_address]] std::conditional_t<
		peersReport && sendQueued,
		PacketQueue<packetBytes, sendCapacity, Policy, RingAccess::callerLocked>,
		Disabled<14>> ownQueue;
	[[no_unique_address]] Buffer<true, receiveBytes, 9, Policy> rx;
	// The receive ring and the receive queue are written by the receive interrupt and read by the main context.
	[[no_unique_address]] std::conditional_t<
		streamLink && !framingTimed,
		RingBuffer<uint8, ringCapacity, Policy, RingAccess::singleWriter>,
		Disabled<10>> ring;
	[[no_unique_address]] std::conditional_t<framingTimed, TimedRing<ringCapacity, Policy>, Disabled<13>> timed;
	[[no_unique_address]] std::conditional_t<
		!streamLink,
		PacketQueue<receiveBytes, receiveCapacity, Policy, RingAccess::singleWriter>,
		Disabled<11>> rxQueue;
	[[no_unique_address]] State<hasLinkState, LinkRecord, 12> linkRecord;
	[[no_unique_address]] State<halfDuplex, EchoState, 18> echo;
	[[no_unique_address]] State<countDrops, DropState, 17> drops;
	[[no_unique_address]] State<highWater, HighWaterState, 15> highWaterState;
};


// The hop state of one block of a chain: a port gives a HopState of its own chain, typed by the port's link, with the packet bound of the
// chain above it (PacketBytes); any other block gives none.
template<
	typename Entry,
	std::size_t PacketBytes,
	bool CountsDrops = false,
	bool Marks = false,
	bool IsPort = (Entry::kind == BlockKind::port)>
struct PortStateEntry {
	using type = std::tuple<>;
};


template<typename Entry, std::size_t PacketBytes, bool CountsDrops, bool Marks>
struct PortStateEntry<Entry, PacketBytes, CountsDrops, Marks, true> {
	using Hop = typename Entry::BlockType::Hop;
	// The hop's buffers hold the packet after its own transforms, so the state takes the chain's bound grown by them.
	using type = std::tuple<HopState<Entry::BlockType::make, Hop::PacketBoundOf(PacketBytes), CountsDrops, Marks>>;
};


// The hop states of the ports of a chain, in port order (design 7.3, option B). The stack keeps this tuple as its runtime storage, and
// PacketBytes is the packet bound of the stack's chain, with its CountDrops() and HighWater() flags. A chain without ports has an empty
// tuple, and a chain's builder value never holds it (the states are not constants).
template<typename Tuple, std::size_t PacketBytes, bool CountsDrops = false, bool Marks = false>
struct PortStatesOf;


template<std::size_t PacketBytes, bool CountsDrops, bool Marks, typename... Entries>
struct PortStatesOf<std::tuple<Entries...>, PacketBytes, CountsDrops, Marks> {
	using type = decltype(std::tuple_cat(std::declval<typename PortStateEntry<Entries, PacketBytes, CountsDrops, Marks>::type>()...));
};


}
