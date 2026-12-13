#pragma once
#include <Protocols/Vub/Bytes.h>
#include <Protocols/Vub/Drops.h>
#include <Protocols/Vub/Layer/Reliable.h>
#include <Protocols/Vub/Meta.h>
#include <Protocols/Vub/Outbox.h>
#include <Protocols/Vub/Requests/Body.h>
#include <Protocols/Vub/Requests/BuiltIn.h>
#include <Protocols/Vub/Requests/Commands.h>
#include <Protocols/Vub/Requests/Concurrent.h>
#include <Protocols/Vub/Requests/Handlers.h>
#include <Protocols/Vub/Requests/Receive.h>
#include <Protocols/Vub/Requests/TransferReceiver.h>
#include <Protocols/Vub/Requests/Sender.h>
#include <Protocols/Vub/Requests/Ticket.h>
#include <Protocols/Vub/Requests/Transfer.h>
#include <Protocols/Vub/Requests/Wire.h>
#include <Utilities/CompileTime/TypeList.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>


namespace Vub {


// The stage of a requester slot: free, open (the request is waiting for its final), ready (a final or an outcome is recorded, and the
// handler is still to be called), or queued (a ping that the next Process sends).
enum class RequestStage : uint8 {
	free,
	open,
	ready,
	queued
};


// The handler of a final on a chain with an address block: the result, the status and the body of the final packet, and the peer that
// answered (255 when no node did). A handler that is called ready (a deadline, an outcome, a link loss) gets no status and no body.
using PeeredRequestFinalFn = void (*)(ResultStatus, uint8, std::span<const uint8>, uint8);


// The handler of a final on a chain without an address block: the same, with no peer. The peer argument is compiled out there, so such a
// chain pays nothing for it.
using RequestFinalFn = void (*)(ResultStatus, uint8, std::span<const uint8>);


// The handler of an interim: the result and the status of the interim reply. A refused cancel is a progress with result notSupported, and its
// status is not given.
using RequestInterimFn = void (*)(ResultStatus, uint8);


// The interim state of a requester slot: the handler and the last index. A set without interim commands has none.
struct RequestInterimSlot {
	RequestInterimFn interimFn = nullptr;
	uint8 lastIndex = 0;
};


// The cancel state of a requester slot. requested is set by a cancel call (held or sent); sent is set when the CANCEL packet is accepted by
// the stack; acked is set when Reliable reports the REQUEST as delivered. With no Reliable below, acked is not used.
struct RequestCancelSlot {
	bool requested = false;
	bool sent = false;
	bool acked = false;
};


// The data-changed state of a requester slot: the request ends with the data-changed error. Only a chain with transfers keeps one.
struct RequestDataChangedSlot {
	bool dataChanged = false;
};


// One request on the requester side. The handlers are the call site's, so the slot holds the function of its Send. The interim part is a
// member only when the set has interim commands, and the cancel part only when the requester can cancel. The await part is a member only when
// the layer is awaitable. A ping and a health request are slots with the command indexes PingSlotCommand and HealthSlotCommand: their final
// handler is the request's own, and while a ping is queued its number field holds the padding. The slot's own calls take no command type: a
// Send site adds only its encoding and its final handler.
// The peer a request was sent to. Only a slot of a chain with an address block keeps one; any other slot reads peer 0.
struct RequestPeer {
	uint8 peer = 0;
};


// The stand-in of RequestPeer for a slot with no address block: its own type, so it takes no byte of the slot.
struct NoRequestPeer {
};


template<bool Interim, bool Cancel, bool Waits, bool Peered, bool Changes>
struct RequestSlot {
	using FinalFn = std::conditional_t<Peered, PeeredRequestFinalFn, RequestFinalFn>;
	FinalFn finalFn = nullptr;
	[[no_unique_address]] std::conditional_t<Interim, RequestInterimSlot, NoStorage> interim{};
	[[no_unique_address]] std::conditional_t<Cancel, RequestCancelSlot, NoStorage> cancel{};
	[[no_unique_address]] std::conditional_t<Waits, AwaitSlot, NoAwaitSlot> await{};
	[[no_unique_address]] std::conditional_t<Peered, RequestPeer, NoRequestPeer> target{};
	// dataChangedState: the request ends with the data-changed error, so its final carries CodeDataChanged. Set by Settle; cleared when it opens.
	[[no_unique_address]] std::conditional_t<Changes, RequestDataChangedSlot, NoStorage> dataChangedState{};
	uint32 deadlineUs = 0;
	uint16 number = 0;
	ResultStatus result = ResultStatus::ok;
	RequestStage stage = RequestStage::free;
	uint8 tag = 0;
	uint8 command = 0;
	bool armNeeded = false;


	// The peer the request was sent to: NoPeer in a slot of a chain without an address block.
	std::conditional_t<Peered, uint8, NoPeer> Peer() const {
		if constexpr (Peered) {
			return target.peer;
		} else {
			return NoPeer{};
		}
	}


	void SetPeer(std::conditional_t<Peered, uint8, NoPeer> peer) {
		if constexpr (Peered) {
			target.peer = peer;
		} else {
			(void)peer;
		}
	}


	// Ends a request that is waiting for its handler: the first result wins, and the handler is called once, in Process.
	void Settle(ResultStatus status, bool changed = false) {
		if (stage == RequestStage::open) {
			stage = RequestStage::ready;
			result = status;
			if constexpr (Changes) {
				dataChangedState.dataChanged = changed;
			} else {
				(void)changed;
			}
		}
	}


	// True when the request ends with the data-changed error. A slot of a chain without transfers has no such state: always false.
	bool DataChanged() const {
		if constexpr (Changes) {
			return dataChangedState.dataChanged;
		} else {
			return false;
		}
	}


	// Clears the data-changed state as the slot opens a request. A slot of a chain without transfers has none.
	void ClearDataChanged() {
		if constexpr (Changes) {
			dataChangedState.dataChanged = false;
		}
	}
};


// The next request number and tag. A layer that sends nothing has none.
struct RequestNumbers {
	uint16 nextNumber = 1;
	uint8 nextTag = 1;
};


// The session of a layer with no Reliable below: a sending layer is not ready until its session value is given.
struct RequestSession {
	bool given = false;
};


// The link state of a layer with a FailWhileDown command: down while the connection is not up.
struct RequestLink {
	bool down = false;
};


// The replies that matched no open request, counted by a layer that is Counted(). A layer that is not counted has none.
struct LateReplyCount {
	uint16 lateReplies = 0;
};


// The empty stand-in of LateReplyCount for a layer that is not Counted().
struct NoLateReply {
};


// The empty stand-in of the transfer entries for a layer that receives no transfer. Its own type, so it takes no byte beside the other
// empty members, which are of NoStorage.
struct NoTransferEntries {
};


// The requester side of the requests layer: the open requests, their numbers and tags, and the link state of a FailWhileDown command. The
// layer gives its plan (the counts and flags it was built with), so a part that is off has no member of its own and takes no storage.
// A concurrent layer keeps the packets it sends in a queue that Process drains; the application's calls only add to the queue and to the slots.
template<typename Commands, typename Plan, typename MetaType = Meta>
class RequesterOf {
private:
	// A requester of a chain with an address block (its meta is an AddressMeta) keeps the peer of each slot and sends each packet to it.
	static constexpr bool addressed = !std::is_same_v<MetaType, Meta>;
	using PeerArg = PeerArgOf<MetaType>;
	using Slot = RequestSlot<Plan::anyInterim, Plan::requesterCancels, Plan::awaitable, addressed, Plan::receiving || Plan::uploading>;
	using ReceiveEntry = ReceiveTransfer<Plan::transferWindow, Plan::transferCrc, typename Plan::TransferCrcType>;
	[[no_unique_address]] std::conditional_t<(Plan::openCount > 0), std::array<Slot, Plan::openCount>, NoStorage> slots{};
	[[no_unique_address]] std::conditional_t<Plan::receiving, TransferReceiver<Commands, Plan, TransferDirection::download>, NoTransferEntries> transfers{};
	[[no_unique_address]] std::conditional_t<Plan::uploading, std::array<UploadEntry<Plan>, Plan::transferCount>, NoTransferEntries> uploads{};
	[[no_unique_address]] std::conditional_t<Plan::sends, RequestNumbers, NoStorage> numbers{};
	[[no_unique_address]] std::conditional_t<Plan::usesLink, RequestLink, NoStorage> link{};
	[[no_unique_address]] std::conditional_t<(Plan::sends && !Plan::ownerBelow), RequestSession, NoStorage> session{};
	[[no_unique_address]] std::conditional_t<Plan::counted, LateReplyCount, NoLateReply> late{};
	[[no_unique_address]] std::conditional_t<Plan::queued, OutgoingQueue<Plan::largestPacket, Plan::pendingCount>, NoOutgoing> outgoing{};
	// The peer of each queued packet, in step with outgoing: only an addressed concurrent layer has it.
	[[no_unique_address]] std::conditional_t<(addressed && Plan::queued), PeerQueue<Plan::pendingCount>, NoPeerQueue> peerQueue{};
	// The largest request: its header, its body, and the START tail of an upload when the set has an upload command.
	static constexpr std::size_t requestBytes = RequestWire::RequestHeader + Commands::largestRequest + (Commands::hasUpload ? (Plan::transferCrc ? RequestWire::UploadTailCrcSize : RequestWire::UploadTailSize) : 0);


	// The calls the receiver makes on its requester: the request of a slot, the deadline's time, the sends, and the start of a request. The
	// receiver is templated on this host, so it keeps no pointer of its own to the requester.
	struct ReceiverHost {
		using Slot = typename RequesterOf::Slot;
		using PeerArg = typename RequesterOf::PeerArg;
		using Outbox = OutboxOf<MetaType>;

		RequesterOf& requester;


		Slot* FindOpen(PeerArg peer, uint16 number, uint8 tag) {
			return requester.FindOpen(peer, number, tag);
		}


		std::size_t SlotIndexOf(const Slot& slot) const {
			return requester.SlotIndexOf(slot);
		}


		bool IsOpen(std::size_t index) const {
			return index < requester.slots.size() && requester.slots[index].stage == RequestStage::open;
		}


		Slot& SlotAt(std::size_t index) {
			return requester.slots[index];
		}


		// Ends the request in the slot with the status, as its own Settle does.
		void Settle(std::size_t index, ResultStatus status) {
			requester.slots[index].Settle(status);
		}


		// Ends the request in the slot with the data-changed error: its final reports DataChanged.
		void SettleDataChanged(std::size_t index) {
			requester.slots[index].Settle(ResultStatus::invalidData, true);
		}


		uint32 LossTimeoutUsOf(uint8 command) const {
			return requester.TimeoutUsOf(command);
		}


		// The guard of the FINAL after every part is held: the command's ReplyTimeoutMs, as for any request.
		uint32 DoneTimeoutUsOf(uint8 command) const {
			return requester.TimeoutUsOf(command);
		}


		ResultStatus Transmit(PeerArg peer, std::span<const uint8> packet, uint8 flags, const Outbox& outbox) {
			return requester.Transmit(peer, packet, flags, outbox);
		}


		template<auto Id, auto OnFinal, auto OnInterim>
		Result<RequestId> StartAt(PeerArg peer, const typename CommandOf<Commands, Id>::BodyType& body, const Outbox& outbox, ReceiveEntry* transfer) {
			return requester.template StartAt<Id, OnFinal, OnInterim>(peer, body, outbox, transfer);
		}
	};


public:
	// Counts a FINAL or an INTERIM that matches no open request. A layer that is not Counted() builds no code for it.
	void CountLate() {
		if constexpr (Plan::counted) {
			CountDrop(late.lateReplies);
		}
	}


	// The replies that matched no open request (see CountLate).
	uint16 LateReplies() const requires (Plan::counted) {
		RequestSection<Plan::concurrent> section;
		return late.lateReplies;
	}


	// Sets the first number and the first tag of the session, for a layer with no Reliable below. Each boot gives a different value. The first
	// number is the value times SessionStep, an odd factor: different values give different first numbers, and the first numbers of values
	// that follow each other are far apart. The first tag is the low byte of the value. The number and the tag advance together, so the
	// requests of two boots whose values follow each other never have the same number and tag. Number 0 is never sent, so a value of 0
	// starts at number 1.
	void SetSession(uint16 value) {
		RequestSection<Plan::concurrent> section;
		if constexpr (Plan::sends && !Plan::ownerBelow) {
			numbers.nextNumber = static_cast<uint16>(static_cast<uint32>(value) * SessionStep);
			numbers.nextTag = static_cast<uint8>(value & 0xFF);
			session.given = true;
		} else {
			(void)value;
		}
	}


	// The requester's send, from the caller's context. The body is encoded here; the rest of the request is Launch, which takes no command
	// types. A refusal of the send (busy, or a refusal of the stack) returns at once with no slot taken and no number used. With no Reliable
	// below, a send while no session is given returns noInit. A concurrent layer queues the request for Process (see Launch). A chain with an
	// address block sends to the peer it names (the overload below).
	template<auto Id, auto OnFinal, auto OnInterim>
	Result<RequestId> Start(const typename CommandOf<Commands, Id>::BodyType& body, const OutboxOf<MetaType>& outbox) requires (!addressed) {
		return StartAt<Id, OnFinal, OnInterim>(NoPeer{}, body, outbox);
	}


	// The send to a peer of the address block: the request is taken from that peer's final.
	template<auto Id, auto OnFinal, auto OnInterim>
	Result<RequestId> Start(uint8 peer, const typename CommandOf<Commands, Id>::BodyType& body, const OutboxOf<MetaType>& outbox) requires (addressed) {
		return StartAt<Id, OnFinal, OnInterim>(peer, body, outbox);
	}


	// The send to every node of the address block: a broadcast request. It carries no acknowledgement, so it has no delivery; a command
	// with a reply is Gathered(), and the slot takes a final from each answering node until its deadline.
	template<auto Id, auto OnFinal, auto OnInterim>
	Result<RequestId> StartEveryone(const typename CommandOf<Commands, Id>::BodyType& body, const OutboxOf<MetaType>& outbox) requires (addressed) {
		return StartAt<Id, OnFinal, OnInterim, Reach::everyone>(NoPeerIndex, body, outbox);
	}


	// The request of an Await: the same as Start, with the waiter of the task in place of a final handler. The waiter's deliver writes the final.
	template<auto Id, auto OnInterim>
	Result<RequestId> StartAwaited(const typename CommandOf<Commands, Id>::BodyType& body, const OutboxOf<MetaType>& outbox, AwaitWaiter* waiter) {
		using CommandType = CommandOf<Commands, Id>;
		static_assert(!addressed, "an await of a layer with an address block is not built yet: it has no peer");
		static_assert(Plan::openCount > 0, "Await needs requester slots: give the layer Open(n) with n of at least 1");
		static_assert(CommandType::level != 1, "a Fire command has no reply: it cannot be awaited");
		static_assert(CommandType::level != 2 || Plan::ownerBelow, "Await of a command with no reply needs Reliable below Requests");
		static_assert(CheckReplyDeadline<Id>());
		if constexpr (!std::is_same_v<decltype(OnInterim), std::nullptr_t>) {
			static_assert(CheckProgress<Commands, Id, OnInterim>());
		}

		constexpr std::size_t commandIndex = CommandIndexOf<Id>();
		constexpr CommandInfo info = Commands::commandTable[commandIndex];
		std::array<uint8, requestBytes> packet{};
		std::size_t bodyLength = 0;
		ResultStatus encodeStatus = EncodeBody<Id>(body, packet, bodyLength);
		if (encodeStatus != ResultStatus::ok) {
			return encodeStatus;
		}

		return Launch<info.failWhileDown>(NoPeer{}, commandIndex, packet, bodyLength, nullptr, InterimOf<Id, OnInterim>(), waiter, outbox);
	}


	// The fire of a command with no reply: one packet, with the no-acknowledgement flag, so it has no slot and no outcome. It needs no session.
	template<auto Id>
	ResultStatus Fire(const typename CommandOf<Commands, Id>::BodyType& body, const OutboxOf<MetaType>& outbox) requires (!addressed) {
		return FireAt<Id>(NoPeer{}, body, outbox);
	}


	// The fire to a peer of the address block.
	template<auto Id>
	ResultStatus Fire(uint8 peer, const typename CommandOf<Commands, Id>::BodyType& body, const OutboxOf<MetaType>& outbox) requires (addressed) {
		return FireAt<Id>(peer, body, outbox);
	}


	// The fire to every node of the address block.
	template<auto Id>
	ResultStatus FireEveryone(const typename CommandOf<Commands, Id>::BodyType& body, const OutboxOf<MetaType>& outbox) requires (addressed) {
		return FireAt<Id, Reach::everyone>(NoPeerIndex, body, outbox);
	}


	// A ping: a slot takes the request, and the next Process sends it. A full table returns busy with no number used. A padding above the
	// layer's maximum returns messageTooLong. Without Reliable below, a ping while no session is given returns noInit.
	template<auto Handler>
	ResultStatus Ping(uint16 padding) requires (!addressed) {
		RequestSection<Plan::concurrent> section;
		static_assert(Plan::sendsPing, "Ping needs the layer's Step .Ping(maxPadding)");
		static_assert(Plan::openCount > 0, "Ping needs requester slots: give the layer Open(n) with n of at least 1");
		static_assert(std::is_same_v<decltype(Handler), PingFn>, "a ping handler has the signature void (ResultStatus, uint32)");
		if (padding > Plan::pingPadding) {
			return ResultStatus::messageTooLong;
		}

		return QueueBuiltIn(BuiltInWire::PingSlotCommand, &RunPing<Handler>, NoPeer{}, padding);
	}


	// A ping to a peer of the address block: the slot names the peer, and only that peer's final settles it.
	template<auto Handler>
	ResultStatus Ping(uint8 peer, uint16 padding) requires (addressed) {
		RequestSection<Plan::concurrent> section;
		static_assert(Plan::sendsPing, "Ping needs the layer's Step .Ping(maxPadding)");
		static_assert(Plan::openCount > 0, "Ping needs requester slots: give the layer Open(n) with n of at least 1");
		static_assert(std::is_same_v<decltype(Handler), PingFn>, "a ping handler has the signature void (ResultStatus, uint32)");
		if (padding > Plan::pingPadding) {
			return ResultStatus::messageTooLong;
		}

		return QueueBuiltIn(BuiltInWire::PingSlotCommand, &RunPingPeered<Handler>, peer, padding);
	}


	// A health request: a slot takes it, and the next Process sends it. The reply is decoded in Take, and its handler runs there, with the slot
	// freed. A local end (a deadline, a link loss, a restart) gives the handler a report with only the result set. The session, the slots and
	// the deadline are those of Ping.
	template<auto Handler>
	ResultStatus Health() requires (!addressed) {
		using UserType = typename HealthHandlerOf<decltype(Handler)>::UserType;
		static_assert(Plan::asksHealth, "Health needs the layer's Step .Health<U>()");
		static_assert(Plan::openCount > 0, "Health needs requester slots: give the layer Open(n) with n of at least 1");
		static_assert(HealthHandlerOf<decltype(Handler)>::valid, "a health handler has the signature void (const Vub::HealthReport<U>&)");
		static_assert(BodyViewOf<UserType>.maxSize == Plan::healthBytes, "the health handler's user body is not the body of the layer's Step .Health<U>()");
		return QueueBuiltIn(BuiltInWire::HealthSlotCommand, &RunHealth<Handler>, NoPeer{}, 0);
	}


	// A health request to a peer of the address block: the slot names the peer, and only that peer's final settles it.
	template<auto Handler>
	ResultStatus Health(uint8 peer) requires (addressed) {
		using UserType = typename HealthHandlerOf<decltype(Handler)>::UserType;
		static_assert(Plan::asksHealth, "Health needs the layer's Step .Health<U>()");
		static_assert(Plan::openCount > 0, "Health needs requester slots: give the layer Open(n) with n of at least 1");
		static_assert(HealthHandlerOf<decltype(Handler)>::valid, "a health handler has the signature void (const Vub::HealthReport<U>&)");
		static_assert(BodyViewOf<UserType>.maxSize == Plan::healthBytes, "the health handler's user body is not the body of the layer's Step .Health<U>()");
		return QueueBuiltIn(BuiltInWire::HealthSlotCommand, &RunHealthPeered<Handler>, peer, 0);
	}


	// The download of a request with a sink: a free transfer entry takes the sink, and the request is sent as Start sends it. The entry is
	// claimed before the send, so a request is not sent when no transfer is free; busy then. The START of the request comes later, into Take.
	template<auto Id, auto OnFinal, auto OnInterim>
	Result<RequestId> StartDownload(const typename CommandOf<Commands, Id>::BodyType& body, ISink& sink, const OutboxOf<MetaType>& outbox, const ResumeAt* resume) requires (!addressed) {
		if constexpr (Plan::receiving) {
			ReceiverHost host{*this};
			return transfers.template Start<Id, OnFinal, OnInterim>(host, body, sink, outbox, resume);
		} else {
			(void)body;
			(void)sink;
			(void)outbox;
			(void)resume;
			return ResultStatus::notSupported;
		}
	}


	// Takes the START of a download, from the peer of the request it opens. A START that the receiver cannot take ends the transfer at once,
	// with invalidParameter, and a CANCEL of the request goes out from the next Process. A START that opens no download of this layer is dropped.
	ResultStatus TakeStart(PeerArg peer, std::span<const uint8> packet) {
		if constexpr (Plan::receiving) {
			ReceiverHost host{*this};
			return transfers.TakeStart(host, peer, packet);
		} else {
			(void)peer;
			(void)packet;
			return ResultStatus::notSupported;
		}
	}


	// Takes a PART of a download. A part is written to the sink at its offset when it is in the window and not held; a busy sink drops it
	// unmarked and pauses the next ask; any other error ends the transfer with a CANCEL. A part of a closed request, or a duplicate, is dropped.
	ResultStatus TakePart(PeerArg peer, std::span<const uint8> packet) {
		if constexpr (Plan::receiving) {
			ReceiverHost host{*this};
			return transfers.TakePart(host, peer, packet);
		} else {
			(void)peer;
			(void)packet;
			return ResultStatus::notSupported;
		}
	}


	// The upload of a request with a source: a free upload entry takes the source, and the request is sent with the START tail after its body.
	// Busy when no entry is free, and invalidParameter for a source larger than the largest transfer; no request is sent then.
	template<auto Id, auto OnFinal, auto OnInterim>
	Result<RequestId> StartUpload(const typename CommandOf<Commands, Id>::BodyType& body, ISource& source, const OutboxOf<MetaType>& outbox) requires (!addressed) {
		if constexpr (Plan::uploading) {
			UploadEntry<Plan>* entry = nullptr;
			{
				RequestSection<Plan::concurrent> section;
				if (source.Size() > Plan::maxTransferBytes) {
					return ResultStatus::invalidParameter;
				}

				entry = FreeUpload();
				if (entry == nullptr) {
					return ResultStatus::busy;
				}

				entry->Claim(source);
				Result<std::size_t> length = entry->sender.TailPacket(entry->tail, Plan::largestPacket);
				if (length.IsErr()) {
					entry->Release();
					return ResultStatus::invalidParameter;
				}

				entry->tailLength = length.Value();
			}

			Result<RequestId> sent = StartAt<Id, OnFinal, OnInterim, Reach::own, UploadEntry<Plan>>(NoPeer{}, body, outbox, entry);
			if (sent.IsErr()) {
				RequestSection<Plan::concurrent> section;
				entry->Release();
			}

			return sent;
		} else {
			(void)body;
			(void)source;
			(void)outbox;
			return ResultStatus::notSupported;
		}
	}


	// Takes an UPLOAD ASK, from the responder. The ranges it asks for join the sender's queue, and the ask that says done ends the parts. An ask
	// that matches an open request re-arms its deadline, from the next Process. An ask of a request that is not an upload of this layer is dropped.
	ResultStatus TakeUploadAsk(PeerArg peer, std::span<const uint8> packet) {
		if constexpr (Plan::uploading) {
			if (packet.size() < RequestWire::AskHeader) {
				return ResultStatus::invalidData;
			}

			RequestSection<Plan::concurrent> section;
			Slot* slot = FindOpen(peer, GetLe16(packet.data() + 1), packet[3]);
			if (slot == nullptr) {
				return ResultStatus::ok;
			}

			UploadEntry<Plan>* entry = UploadOf(SlotIndexOf(*slot));
			if (entry == nullptr || entry->ending) {
				return ResultStatus::ok;
			}

			typename TransferSender<Plan, TransferDirection::upload>::AskOutcome outcome = TransferSender<Plan, TransferDirection::upload>::AskOutcome::ignored;
			ResultStatus status = entry->sender.TakeAsk(packet, outcome);
			if (status != ResultStatus::ok) {
				return status;
			}

			slot->armNeeded = true;
			if (outcome == TransferSender<Plan, TransferDirection::upload>::AskOutcome::done) {
				entry->ending = true;
			}

			return ResultStatus::ok;
		} else {
			(void)peer;
			(void)packet;
			return ResultStatus::notSupported;
		}
	}


	// The next bulk packet of the uploads: the first part of the first asked range of an upload whose request is open, read from its source. A
	// busy source, or no range asked, answers noDataAvailable, and the stack asks again.
	Result<std::size_t> NextUploadPart(MetaType& meta, std::span<uint8> out) {
		if constexpr (Plan::uploading) {
			for (UploadEntry<Plan>& entry : uploads) {
				RequestSection<Plan::concurrent> section;
				if (!entry.claimed || entry.ending || entry.sender.failure != 0 || entry.sender.queued == 0 || !UploadBoundOpen(entry)) {
					continue;
				}

				const Slot& slot = slots[entry.slot];
				Result<std::size_t> part = entry.sender.PartPacket(slot.number, slot.tag, out);
				if (part.IsOk()) {
					meta.flags = static_cast<uint8>(meta.flags | Meta::NoAcknowledgeFlag);
				}

				return part;
			}

			return ResultStatus::noDataAvailable;
		} else {
			(void)meta;
			(void)out;
			return ResultStatus::noDataAvailable;
		}
	}


	// The uploads' work, from Process: the END that goes out after the ask that says done, once, and the failure of a source, which cancels its
	// request and ends it with the error of its code. A busy stack keeps the END for the next Process. The deadline then guards the FINAL, from the next Process.
	void SendUploads(const OutboxOf<MetaType>& outbox) {
		if constexpr (Plan::uploading) {
			for (UploadEntry<Plan>& entry : uploads) {
				if (SendSourceFailure(entry, outbox)) {
					continue;
				}

				std::array<uint8, Plan::transferCrc ? RequestWire::EndCrcSize : RequestWire::EndSize> end{};
				std::size_t length = 0;
				PeerArg peer{};
				{
					RequestSection<Plan::concurrent> section;
					if (!entry.claimed || !UploadBoundOpen(entry)) {
						continue;
					}

					Slot& slot = slots[entry.slot];
					if (!entry.ending || entry.endSent) {
						continue;
					}

					if constexpr (Plan::transferCrc) {
						// The END goes out with the whole CRC: after the catch-up, when the source is read to its end.
						if (!entry.sender.CrcReady()) {
							continue;
						}
					}

					RequestWire::EndFields finish{};
					finish.number = slot.number;
					finish.tag = slot.tag;
					finish.code = RequestWire::CodeOk;
					if constexpr (Plan::transferCrc) {
						finish.hasCrc = true;
						finish.crc = entry.sender.CrcValue();
					}

					length = RequestWire::EncodeEnd(finish, end);
					peer = slot.Peer();
				}

				if (length == 0 || Transmit(peer, std::span<const uint8>(end.data(), length), 0, outbox) != ResultStatus::ok) {
					continue;
				}

				RequestSection<Plan::concurrent> section;
				if (entry.claimed && UploadBoundOpen(entry)) {
					entry.endSent = true;
					slots[entry.slot].armNeeded = true;
				}
			}
		} else {
			(void)outbox;
		}
	}


	// The catch-up of the CRC of each upload whose ask said done: the source is read up to its end, a part's length per Process, and the END goes
	// out with the whole CRC. Called from Process, before the uploads' END.
	void CatchUpUploads() {
		if constexpr (Plan::uploading && Plan::transferCrc) {
			for (UploadEntry<Plan>& entry : uploads) {
				RequestSection<Plan::concurrent> section;
				if (entry.claimed && entry.ending && !entry.endSent && UploadBoundOpen(entry)) {
					entry.sender.CatchUp();
				}
			}
		}
	}


	// The receiver's work of each transfer, from Process: its deadline, the CANCEL that waits, the ASK with the done flag, and the ASK of the
	// parts that the window asks for. A send the stack refuses is kept for the next Process.
	void ReceiveTransfers(uint32 nowUs, const OutboxOf<MetaType>& outbox) {
		if constexpr (Plan::receiving) {
			ReceiverHost host{*this};
			transfers.Serve(host, nowUs, outbox);
		} else {
			(void)nowUs;
			(void)outbox;
		}
	}


	// Pauses or resumes the download of the request with the number. notFound when no open request with the number has a transfer that runs.
	ResultStatus SetDownloadPaused(uint16 number, bool paused) {
		RequestSection<Plan::concurrent> section;
		if constexpr (Plan::receiving) {
			Slot* slot = FindOpenByNumber(number);
			if (slot == nullptr || !transfers.SetPaused(SlotIndexOf(*slot), paused)) {
				return ResultStatus::notFound;
			}

			return ResultStatus::ok;
		} else {
			(void)number;
			(void)paused;
			return ResultStatus::notFound;
		}
	}


	// Arms the deadline of each request whose packet was sent since the last Process.
	void Arm(uint32 nowUs) {
		RequestSection<Plan::concurrent> section;
		if constexpr (Plan::openCount > 0) {
			for (Slot& slot : slots) {
				if (slot.stage == RequestStage::open && slot.armNeeded) {
					slot.armNeeded = false;
					slot.deadlineUs = nowUs + ArmUsOf(slot);
				}
			}
		} else {
			(void)nowUs;
		}
	}


	// Sends each queued built-in request: its number and tag are taken in this call, and a ping's stamp is the clock of this Process. A busy send
	// keeps it queued for the next Process. A request sent here arms its deadline from this Process's clock.
	void SendBuiltIns(uint32 nowUs, const OutboxOf<MetaType>& outbox) {
		RequestSection<Plan::concurrent> section;
		if constexpr (Plan::openCount > 0 && Plan::sendsBuiltIn) {
			for (Slot& slot : slots) {
				if (slot.stage == RequestStage::queued) {
					SendBuiltIn(slot, nowUs, outbox);
				}
			}
		} else {
			(void)nowUs;
			(void)outbox;
		}
	}


	// Settles each open request whose deadline has passed: operationCancelled when a cancel was made for it (a held one counts), otherwise
	// timeout. A command with no ReplyTimeoutMs has no deadline.
	void Expire(uint32 nowUs) {
		RequestSection<Plan::concurrent> section;
		if constexpr (Plan::openCount > 0) {
			for (Slot& slot : slots) {
				bool timed = TimedSlot(slot);
				if (slot.stage == RequestStage::open && timed && !slot.armNeeded && Ticks::Reached(nowUs, slot.deadlineUs) && !ReceivingNow(slot)) {
					slot.Settle(DeadlineResultOf(slot));
				}
			}
		} else {
			(void)nowUs;
		}
	}


	// Sends each held CANCEL that can go at once: its request is acknowledged, or the layer has no Reliable below. A CANCEL the stack does
	// not take at once stays held, and is tried again at the next call.
	void SendHeldCancels(const OutboxOf<MetaType>& outbox) {
		RequestSection<Plan::concurrent> section;
		if constexpr (Plan::requesterCancels) {
			for (Slot& slot : slots) {
				if (slot.stage == RequestStage::open) {
					TrySendCancel(slot, outbox);
				}
			}
		} else {
			(void)outbox;
		}
	}


	// The cancel of the request with the number, made for the command with the id Id. It sends the CANCEL at once when the request can take it, and
	// otherwise holds it. A second cancel changes nothing. Returns notFound when no open request has the number.
	template<auto Id>
	ResultStatus Cancel(uint16 number, const OutboxOf<MetaType>& outbox) requires (!addressed) {
		return CancelAt<Id>(NoPeer{}, number, outbox);
	}


	// The cancel of the request of a peer of the address block with the number: the CANCEL goes to that peer.
	template<auto Id>
	ResultStatus Cancel(uint8 peer, uint16 number, const OutboxOf<MetaType>& outbox) requires (addressed) {
		return CancelAt<Id>(peer, number, outbox);
	}


	// Cancels every open request of a cancellable command. Each request gets its own CANCEL, sent at once or held, as Cancel does.
	void CancelAll(const OutboxOf<MetaType>& outbox) {
		RequestSection<Plan::concurrent> section;
		if constexpr (Plan::requesterCancels) {
			for (Slot& slot : slots) {
				if (slot.stage != RequestStage::open || IsBuiltIn(slot) || slot.cancel.requested) {
					continue;
				}

				if (Commands::commandTable[slot.command].cancellable) {
					slot.cancel.requested = true;
					TrySendCancel(slot, outbox);
				}
			}
		} else {
			(void)outbox;
		}
	}


	// The handlers of the ready requests. Each slot is freed, and then its handler runs. A ping's round trip is this Process's clock minus the
	// stamp its reply echoed.
	void Deliver(uint32 nowUs) {
		if constexpr (Plan::openCount > 0) {
			for (Slot& slot : slots) {
				DeliverSlot(slot, nowUs);
			}
		} else {
			(void)nowUs;
		}
	}


	// The connection changed. While it is down a request of a FailWhileDown command is closed with noConnection; the others wait for it.
	void OnLink(bool up) {
		RequestSection<Plan::concurrent> section;
		if constexpr (Plan::usesLink) {
			link.down = !up;
			if (!up) {
				FailDownRequests();
			}
		} else {
			(void)up;
		}
	}


	// The peer restarted: every open request of the peer is closed with reset. A chain without an address block has one peer, so every open
	// request is closed there.
	void OnRestart(PeerArg peer) {
		RequestSection<Plan::concurrent> section;
		if constexpr (Plan::openCount > 0) {
			for (Slot& slot : slots) {
				if (slot.stage == RequestStage::open && SamePeer(slot, peer)) {
					slot.Settle(ResultStatus::reset);
				}
			}
		} else {
			(void)peer;
		}
	}


	// The address block freed the peer index: every request sent to that index, open or queued, is closed with noConnection, and the packets
	// queued for that index are dropped unsent, whatever their kind. A chain whose requests are not queued has no queue to drop from.
	void ResetPeer(uint8 peer) requires (addressed) {
		RequestSection<Plan::concurrent> section;
		if constexpr (Plan::openCount > 0) {
			for (Slot& slot : slots) {
				if (slot.stage == RequestStage::queued && SamePeer(slot, peer)) {
					slot.stage = RequestStage::ready;
					slot.result = ResultStatus::noConnection;
				} else if (slot.stage == RequestStage::open && SamePeer(slot, peer)) {
					slot.Settle(ResultStatus::noConnection);
				}
			}
		}

		if constexpr (addressed && Plan::queued) {
			peerQueue.DropPeer(peer);
		}
	}


	// The outcome of a REQUEST: a failure settles its request, and a command with no reply settles it with ok. A command with a reply waits for
	// its final, and the outcome ok is only the delivery.
	void OnOutcome(const Outcome& outcome) {
		RequestSection<Plan::concurrent> section;
		if constexpr (Plan::openCount > 0) {
			std::span<const uint8> payload = outcome.payload;
			if (payload.size() < RequestWire::RequestHeader || payload[0] != RequestWire::KindRequest) {
				return;
			}

			// The outcome names the peer of its record, so the request is the one that was sent to that peer.
			Slot* slot = FindOpen(PeerArgAt<MetaType>(outcome.peer), GetLe16(payload.data() + 2), payload[4]);
			if (slot == nullptr) {
				return;
			}

			if (IsBuiltIn(*slot)) {
				if (outcome.status != ResultStatus::ok) {
					slot->Settle(outcome.status);
				}

				return;
			}

			if (outcome.status != ResultStatus::ok || Commands::commandTable[slot->command].level == 2) {
				slot->Settle(outcome.status);
			} else if constexpr (Plan::requesterCancels) {
				slot->cancel.acked = true;
			}
		} else {
			(void)outcome;
		}
	}


	// True while the request of a peer, a number and a tag is open on the requester side. Reliable asks it through DeliveryWanted.
	bool IsOpen(PeerArg peer, uint16 number, uint8 tag) const {
		return IsOpenAt(peer, number, tag);
	}


	// Takes a FINAL of one of this layer's requests. A FINAL closes its request, and its handler is called here, with the body the packet has.
	// A bad body or status closes it as invalidData; a late or duplicate final is dropped. The packet has its error size at least, and its status
	// when its code is ok.
	void TakeFinal(std::span<const uint8> packet) requires (!addressed) {
		TakeFinalAt(NoPeer{}, packet);
	}


	// Takes the FINAL of a peer of the address block: only the request that peer's number and tag name is closed.
	void TakeFinal(uint8 peer, std::span<const uint8> packet) requires (addressed) {
		TakeFinalAt(peer, packet);
	}


	// Takes an INTERIM of an open request: the index must rise, and the status must be a user status. The handler is called here, at once,
	// so no reply waits in a queue. The deadline of the request is re-armed in Process. The packet has its size at least.
	ResultStatus TakeInterim(std::span<const uint8> packet) requires (!addressed) {
		return TakeInterimAt(NoPeer{}, packet);
	}


	// The same for an INTERIM of a peer of the address block.
	ResultStatus TakeInterim(uint8 peer, std::span<const uint8> packet) requires (addressed) {
		return TakeInterimAt(peer, packet);
	}


	// The concurrent part: the packets of the layer wait here for Process, oldest first. Enqueue adds one, from any task; a full queue
	// returns busy and the packet is not taken. Only a concurrent layer has the queue.
	// The concurrent part: the packets of the layer wait here for Process, oldest first. Enqueue adds one, from any task; a full queue
	// returns busy and the packet is not taken. Only a concurrent layer has the queue.
	ResultStatus Enqueue(std::span<const uint8> packet, uint8 flags) requires (!addressed) {
		return EnqueueAt(NoPeer{}, packet, flags);
	}


	// The same for a packet to a peer of the address block.
	ResultStatus Enqueue(uint8 peer, std::span<const uint8> packet, uint8 flags) requires (addressed) {
		return EnqueueAt(peer, packet, flags);
	}


	// Sends the queued packets in order, from Process, outside every section. A packet the outbox refuses as busy stays first in the queue, and
	// the ones behind it wait. Any other refusal is final: a request the packet names is settled with that result.
	void DrainOutgoing(const OutboxOf<MetaType>& outbox) {
		if constexpr (Plan::queued) {
			while (true) {
				OutgoingPacket front;
				PeerArg peer{};
				{
					RequestSection<true> section;
					if (outgoing.Empty()) {
						return;
					}

					front = outgoing.Front();
					peer = QueuedPeer();
					if (QueuedDropped() || PacketWanted(peer, front) == false) {
						PopQueued();
						continue;
					}
				}

				MetaType meta{};
				meta.flags = front.flags;
				SetPeerOf(meta, peer);
				if constexpr (addressed) {
					// A queued packet to the no-peer index is a packet to everyone: it has no acknowledgement, and the address block
					// writes the all-ones destination.
					if (peer == NoPeerIndex) {
						meta.reach = Reach::everyone;
						meta.flags = static_cast<uint8>(meta.flags | Meta::NoAcknowledgeFlag);
					}
				}

				ResultStatus status = outbox.Send(front.bytes, meta);
				if (status == ResultStatus::busy) {
					return;
				}

				RequestSection<true> section;
				if (status != ResultStatus::ok) {
					SettleRefused(peer, front, status);
				}

				PopQueued();
			}
		} else {
			(void)outbox;
		}
	}


	// The handler's side of an awaited final: the typed final of the waiter gets the result, the status and the body. Only a waiter's deliver calls
	// it. The waiter is written inside a section, so an abandoned wait is never written into.
	template<auto Id>
	static void DeliverAwait(AwaitWaiter& waiter, ResultStatus result, uint8 status, std::span<const uint8> body) {
		using CommandType = CommandOf<Commands, Id>;
		if constexpr (CommandType::level == 2) {
			waiter.result = result;
		} else {
			using FinalType = Final<typename CommandType::StatusType, typename CommandType::ReplyType>;
			AwaitWaiterOf<FinalType>& typed = static_cast<AwaitWaiterOf<FinalType>&>(waiter);
			FinalType reply{};
			reply.result = result;
			if constexpr (Plan::receiving || Plan::uploading) {
				if (result == ResultStatus::ok) {
					reply.status = static_cast<typename CommandType::StatusType>(status);
					ResultStatus decoded = Decode(body, reply.body);
					if (decoded != ResultStatus::ok) {
						reply.result = decoded;
					}
				} else {
					reply.dataChangedFinal = status == RequestWire::CodeDataChanged;
				}
			} else {
				reply.status = static_cast<typename CommandType::StatusType>(status);
				if (result == ResultStatus::ok) {
					ResultStatus decoded = Decode(body, reply.body);
					if (decoded != ResultStatus::ok) {
						reply.result = decoded;
					}
				}
			}

			typed.value = reply;
		}

		waiter.done = true;
	}


	// True when the waiter has its final. Read inside a section, since Process writes the final in one.
	bool AwaitDone(const AwaitWaiter& waiter) const {
		RequestSection<true> section;
		return waiter.done;
	}


	// Abandons a wait that gave up: the request's pointer to the waiter is cleared, so a final that arrives after the abandon is not written into the waiter.
	// Returns false when the final was already written; the wait then returns that final.
	bool Abandon(AwaitWaiter& waiter) {
		RequestSection<true> section;
		if (waiter.done) {
			return false;
		}

		if constexpr (Plan::awaitable) {
			for (Slot& slot : slots) {
				if (slot.await.waiter == &waiter) {
					slot.await.waiter = nullptr;
				}
			}
		}

		return true;
	}


private:
	// The request of Start with the peer it goes to. An addressed chain passes its peer, and the others pass NoPeer, so the code is the same
	// as before the peer existed.
	template<auto Id, auto OnFinal, auto OnInterim, Reach PacketReach = Reach::own, typename Binding = ReceiveEntry>
	[[gnu::always_inline]] Result<RequestId> StartAt(
		PeerArg peer,
		const typename CommandOf<Commands, Id>::BodyType& body,
		const OutboxOf<MetaType>& outbox,
		Binding* transfer = nullptr)
	{
		using CommandType = CommandOf<Commands, Id>;
		static_assert(Plan::openCount > 0, "Send needs requester slots: give the layer Open(n) with n of at least 1");
		static_assert(CommandType::level != 1, "a Fire command has no reply: send it with Fire()");
		static_assert(CommandType::level != 2 || Plan::ownerBelow,
			"a command with a delivery outcome needs Reliable below Requests; use .Fire() for no delivery at all");
		static_assert(!CommandInfoOf<Commands, Id>().broadcastable || CommandType::level != 2,
			"VUB: a delivered command has no outcome on a broadcast: call Fire, not Send");
		static_assert(CheckFinal<Commands, Id, OnFinal>());
		static_assert(CheckReplyDeadline<Id>());

		if constexpr (!std::is_same_v<decltype(OnInterim), std::nullptr_t>) {
			static_assert(CheckProgress<Commands, Id, OnInterim>());
		}

		constexpr std::size_t commandIndex = CommandIndexOf<Id>();
		constexpr CommandInfo info = Commands::commandTable[commandIndex];
		std::array<uint8, requestBytes> packet{};
		std::size_t bodyLength = 0;
		ResultStatus encodeStatus = EncodeBody<Id>(body, packet, bodyLength);
		if (encodeStatus != ResultStatus::ok) {
			return encodeStatus;
		}

		if constexpr (std::is_same_v<Binding, UploadEntry<Plan>>) {
			// The START tail of an upload follows the user body, so the responder cuts it off before it checks the body.
			for (std::size_t index = 0; index < transfer->tailLength; index++) {
				packet[RequestWire::RequestHeader + bodyLength + index] = transfer->tail[index];
			}

			bodyLength += transfer->tailLength;
		}

		return Launch<info.failWhileDown, PacketReach>(peer, commandIndex, packet, bodyLength, Ending<Id, OnFinal>(), InterimOf<Id, OnInterim>(), nullptr, outbox, transfer);
	}


	// The fire of Fire with the peer it goes to (see StartAt).
	template<auto Id, Reach PacketReach = Reach::own>
	[[gnu::always_inline]] ResultStatus FireAt(
		PeerArg peer,
		const typename CommandOf<Commands, Id>::BodyType& body,
		const OutboxOf<MetaType>& outbox)
	{
		using CommandType = CommandOf<Commands, Id>;
		static_assert(CommandType::level == 1, "Fire takes a command with no reply: a command with a reply is sent with Send");
		constexpr std::size_t commandIndex = CommandIndexOf<Id>();
		constexpr CommandInfo info = Commands::commandTable[commandIndex];
		std::array<uint8, requestBytes> packet{};
		std::size_t bodyLength = 0;
		ResultStatus encodeStatus = EncodeBody<Id>(body, packet, bodyLength);
		if (encodeStatus != ResultStatus::ok) {
			return encodeStatus;
		}

		return LaunchFire<info.failWhileDown, PacketReach>(peer, commandIndex, packet, bodyLength, outbox);
	}


	// The FINAL of a request, from the peer it came from (see TakeFinal). A FINAL closes its request, and its handler is called here, with the
	// body the packet has. A bad body or status closes it as invalidData; a late or duplicate final is dropped.
	[[gnu::always_inline]] void TakeFinalAt(PeerArg peer, std::span<const uint8> packet) {
		if constexpr (Plan::openCount > 0) {
			typename Slot::FinalFn handler = nullptr;
			ResultStatus result = ResultStatus::ok;
			uint8 status = 0;
			uint8 from = 0;
			std::span<const uint8> body;
			{
				RequestSection<Plan::concurrent> section;
				Slot* slot = FindFinalSlot(peer, GetLe16(packet.data() + 1), packet[3]);
				if (slot == nullptr) {
					CountLate();
					return;
				}

				uint8 code = packet[4];
				if (code != RequestWire::CodeOk) {
					result = RequestWire::ResultOfCode(code);
					// An error final has no status: the data-changed code rides in the status argument, for the final's DataChanged. A chain
					// without transfers keeps no such code: it maps through ResultOfCode alone.
					if constexpr (Plan::receiving || Plan::uploading) {
						if (code == RequestWire::CodeDataChanged) {
							status = code;
						}
					}
				} else if (packet[5] >= RequestWire::StatusReservedFrom) {
					result = ResultStatus::invalidData;
				} else {
					status = packet[5];
					body = packet.subspan(RequestWire::FinalHeader);
				}

				if constexpr (Plan::transferCrc && Plan::receiving) {
					// A download's FINAL of code ok carries the sender's CRC-32 after its status when the sender has the option. The CRC is checked
					// against the transfer, and the body is the user's alone. A mismatch ends the request with invalidData. A ping or health slot
					// holds a command index outside the table, so it is checked first.
					if (code == RequestWire::CodeOk && result == ResultStatus::ok && !IsBuiltIn(*slot) && Commands::commandTable[slot->command].transfer == CommandTransfer::download) {
						const bool present = packet.size() == RequestWire::FinalCrcSize;
						if (present) {
							body = packet.subspan(RequestWire::FinalHeader, 0);
						}

						const uint32 crcValue = present ? GetLe32(packet.data() + RequestWire::FinalHeader) : 0;
						result = transfers.CheckEndCrc(static_cast<std::size_t>(slot - slots.data()), present, crcValue);
					}
				}

				if constexpr (Plan::sendsPing) {
					if (IsPing(*slot)) {
						if (result == ResultStatus::ok && (status != 0 || body.size() < BuiltInWire::PingStamp)) {
							result = ResultStatus::invalidData;
						}

						if (result == ResultStatus::ok) {
							slot->deadlineUs = GetLe32(body.data());
						}

						slot->Settle(result);
						return;
					}
				}

				// A gathered slot takes one final from each answering node and stays open until its deadline. The handler is called here
				// for each of them, with the answering peer. A set with no gathered command closes its slot as it always has.
				if constexpr (addressed) {
					from = PeerValue(peer);
				}

				bool closes = true;
				if constexpr (Plan::anyGathered) {
					closes = !IsGathered(*slot);
				}

				if (closes) {
					slot->stage = RequestStage::free;
					if constexpr (Plan::receiving || Plan::uploading) {
						CloseTransfer(static_cast<std::size_t>(slot - slots.data()), result);
					}

					if constexpr (Plan::awaitable) {
						if (slot->await.waiter != nullptr) {
							AwaitWaiter* waiter = slot->await.waiter;
							slot->await.waiter = nullptr;
							waiter->deliver(*waiter, result, status, body);
							return;
						}
					}
				}

				handler = slot->finalFn;
			}

			if constexpr (addressed) {
				if constexpr (Plan::concurrent) {
					if (handler != nullptr) {
						handler(result, status, body, from);
					}
				} else {
					handler(result, status, body, from);
				}
			} else {
				if constexpr (Plan::concurrent) {
					if (handler != nullptr) {
						handler(result, status, body);
					}
				} else {
					handler(result, status, body);
				}
			}
		} else {
			(void)peer;
			(void)packet;
		}
	}


	// The INTERIM of a request, from the peer it came from (see TakeInterim). The handler is called here, at once.
	[[gnu::always_inline]] ResultStatus TakeInterimAt(PeerArg peer, std::span<const uint8> packet) {
		if constexpr (Plan::openCount > 0 && Plan::anyInterim) {
			RequestInterimFn handler = nullptr;
			bool refused = false;
			uint8 status = packet[5];
			{
				RequestSection<Plan::concurrent> section;
				Slot* slot = FindOpen(peer, GetLe16(packet.data() + 1), packet[3]);
				uint8 index = packet[4];
				if (slot == nullptr) {
					CountLate();
					return ResultStatus::ok;
				}

				if (IsBuiltIn(*slot)) {
					return ResultStatus::ok;
				}

				if constexpr (Plan::cancellable) {
					refused = status == RequestWire::StatusCancelRefused;
				}

				if (status >= RequestWire::StatusReservedFrom && !refused) {
					return ResultStatus::invalidData;
				}

				if (index == 0 || index <= slot->interim.lastIndex) {
					return ResultStatus::ok;
				}

				slot->interim.lastIndex = index;
				slot->armNeeded = true;
				handler = slot->interim.interimFn;
			}

			if (handler != nullptr) {
				if (refused) {
					handler(ResultStatus::notSupported, 0);
				} else {
					handler(ResultStatus::ok, status);
				}
			}
		} else {
			(void)peer;
		}

		(void)packet;
		return ResultStatus::ok;
	}


	// The cancel of a request of a peer (see Cancel): the CANCEL is sent at once when the request can take it, and otherwise held.
	template<auto Id>
	[[gnu::always_inline]] ResultStatus CancelAt(PeerArg peer, uint16 number, const OutboxOf<MetaType>& outbox) {
		RequestSection<Plan::concurrent> section;
		if constexpr (Plan::requesterCancels) {
			Slot* slot = FindOpenOfCommand<Id>(peer, number);
			if (slot == nullptr) {
				return ResultStatus::notFound;
			}

			if (!slot->cancel.requested) {
				slot->cancel.requested = true;
				TrySendCancel(*slot, outbox);
			}

			return ResultStatus::ok;
		} else {
			(void)peer;
			(void)number;
			(void)outbox;
			return ResultStatus::notFound;
		}
	}


	// The check of the reply's deadline that Start and StartAwaited share: a command with a reply needs ReplyTimeoutMs.
	template<auto Id>
	static constexpr bool CheckReplyDeadline() {
		static_assert(CommandOf<Commands, Id>::level == 2 || CommandInfoOf<Commands, Id>().replyTimeoutMs > 0,
			"a command with a reply needs ReplyTimeoutMs: the requester's deadline");
		return true;
	}


	// The interim handler of a request: the function that runs RunInterim for the command, or null when the set has no interim or the call has none.
	template<auto Id, auto OnInterim>
	static constexpr RequestInterimFn InterimOf() {
		if constexpr (Plan::anyInterim && !std::is_same_v<decltype(OnInterim), std::nullptr_t>) {
			return &RunInterim<Id, OnInterim>;
		} else {
			return nullptr;
		}
	}


	// Encodes the body of a request of the command with the id Id, after the header of the packet, and sets bodyLength to the length of the
	// body on the wire: its largest form, or for a body with a Tail the bytes the tail holds. A Tail too long for its array is refused, and
	// nothing is sent.
	template<auto Id>
	static ResultStatus EncodeBody(
		const typename CommandOf<Commands, Id>::BodyType& body,
		std::array<uint8, requestBytes>& packet,
		std::size_t& bodyLength)
	{
		using BodyType = typename CommandOf<Commands, Id>::BodyType;
		constexpr std::size_t maxLength = BodyViewOf<BodyType>.maxSize;
		if constexpr (BodyHasTail<BodyType>) {
			Result<std::size_t> encoded = Encode(body, std::span<uint8>(packet.data() + RequestWire::RequestHeader, maxLength));
			if (!encoded.IsOk()) {
				return encoded.Error();
			}
		} else {
			(void)Encode(body, std::span<uint8>(packet.data() + RequestWire::RequestHeader, maxLength));
		}

		bodyLength = EncodedSizeOf(body);
		return ResultStatus::ok;
	}


	// True when a FailWhileDown command is refused because the connection is down. The check is made in a section of a concurrent layer.
	template<bool FailWhileDown>
	bool LinkRefuses(PeerArg peer, const OutboxOf<MetaType>& outbox) const {
		if constexpr (Plan::usesLink && FailWhileDown) {
			if constexpr (addressed) {
				return link.down || !outbox.LinkUp(peer);
			} else {
				(void)peer;
				return link.down || !outbox.LinkUp();
			}
		} else {
			(void)peer;
			(void)outbox;
			return false;
		}
	}


	// The request of a command with a reply, from its encoded packet: the slot, the number and the packet are taken in one section. The packet
	// goes out through Transmit: a plain layer sends it at once, and a concurrent layer queues it for Process, which arms the deadline. A
	// refusal of the send returns at once with no slot taken and no number used.
	template<bool FailWhileDown, Reach PacketReach = Reach::own, typename Binding = ReceiveEntry>
	Result<RequestId> Launch(
		PeerArg peer,
		std::size_t commandIndex,
		std::array<uint8, requestBytes>& packet,
		std::size_t bodyLength,
		typename Slot::FinalFn finalFn,
		RequestInterimFn interimFn,
		AwaitWaiter* waiter,
		const OutboxOf<MetaType>& outbox,
		Binding* transfer = nullptr)
	{
		RequestSection<Plan::concurrent> section;
		if constexpr (!Plan::ownerBelow) {
			if (!session.given) {
				return ResultStatus::noInit;
			}
		}

		if (LinkRefuses<FailWhileDown>(peer, outbox)) {
			return ResultStatus::noConnection;
		}

		Slot* slot = FreeRequest();
		if (slot == nullptr) {
			return ResultStatus::busy;
		}

		uint16 number = FreeNumber();
		uint8 tag = numbers.nextTag;
		WriteHeader(Commands::commandTable[commandIndex].id, number, tag, packet);
		if constexpr (!Plan::receiving && !Plan::uploading) {
			(void)transfer;
			ResultStatus status = Transmit<PacketReach>(peer, std::span<const uint8>(packet.data(), RequestWire::RequestHeader + bodyLength), 0, outbox);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		// In a layer that receives, the slot is open, and its transfer entry bound to it, before the REQUEST goes out: a packet that comes during
		// the send (a START of this request by a loopback) finds both. A send that fails takes them back.
		slot->SetPeer(peer);
		slot->number = number;
		slot->tag = tag;
		slot->command = static_cast<uint8>(commandIndex);
		slot->result = ResultStatus::ok;
		slot->ClearDataChanged();
		slot->stage = RequestStage::open;
		slot->armNeeded = true;
		slot->finalFn = finalFn;
		if constexpr (Plan::requesterCancels) {
			slot->cancel = RequestCancelSlot{};
		}

		if constexpr (Plan::anyInterim) {
			slot->interim.lastIndex = 0;
			slot->interim.interimFn = interimFn;
		}

		if constexpr (Plan::awaitable) {
			slot->await.waiter = waiter;
		} else {
			(void)waiter;
		}

		if constexpr (Plan::receiving || Plan::uploading) {
			if (transfer != nullptr) {
				transfer->Bind(static_cast<uint8>(SlotIndexOf(*slot)));
			}

			ResultStatus status = Transmit<PacketReach>(peer, std::span<const uint8>(packet.data(), RequestWire::RequestHeader + bodyLength), 0, outbox);
			if (status != ResultStatus::ok) {
				slot->stage = RequestStage::free;
				if (transfer != nullptr) {
					transfer->Unbind();
				}

				return status;
			}
		}

		Advance(number);
		return RequestId{number};
	}


	// The send of one packet of the layer: queued in a concurrent layer, or sent through the outbox of the layer. A packet to everyone
	// carries no acknowledgement, so it has no delivery. A queued packet to everyone is marked by the no-peer index in its peer slot. The
	// reach is a compile-time constant, so a unicast send builds none of this.
	template<Reach PacketReach = Reach::own>
	ResultStatus Transmit(PeerArg peer, std::span<const uint8> packet, uint8 flags, const OutboxOf<MetaType>& outbox) {
		if constexpr (addressed && PacketReach != Reach::own && !Plan::concurrent) {
			flags = static_cast<uint8>(flags | Meta::NoAcknowledgeFlag);
		}

		if constexpr (Plan::concurrent) {
			return EnqueueAt(peer, packet, flags);
		} else {
			MetaType meta{};
			meta.flags = flags;
			if constexpr (addressed) {
				meta.reach = PacketReach;
			}

			SetPeerOf(meta, peer);
			return outbox.Send(packet, meta);
		}
	}


	// Adds a packet to the queue of a concurrent layer, with the peer it goes to. A full queue returns busy and takes no packet.
	ResultStatus EnqueueAt(PeerArg peer, std::span<const uint8> packet, uint8 flags) {
		RequestSection<true> section;
		if (outgoing.Full()) {
			return ResultStatus::busy;
		}

		if constexpr (addressed) {
			peerQueue.Push(peer);
		} else {
			(void)peer;
		}

		return outgoing.Push(packet, flags);
	}


	// True when a queued packet still has to go out. A REQUEST with a slot is wanted while its request is open, and so is a CANCEL while its
	// request is open: a request closed by its deadline, by a cancel or by a restart, while its packet waited, is not sent. A fire and an event
	// have no slot and no acknowledgement, and are always wanted. Called in a section.
	bool PacketWanted(PeerArg peer, const OutgoingPacket& packet) const {
		if ((packet.flags & Meta::NoAcknowledgeFlag) != 0) {
			return true;
		}

		if (packet.bytes.size() >= RequestWire::CancelSize && packet.bytes[0] == RequestWire::KindCancel) {
			return IsOpenAt(peer, GetLe16(packet.bytes.data() + 1), packet.bytes[3]);
		}

		if (packet.bytes.size() >= RequestWire::RequestHeader && packet.bytes[0] == RequestWire::KindRequest) {
			return IsOpenAt(peer, GetLe16(packet.bytes.data() + 2), packet.bytes[4]);
		}

		return true;
	}


	// The peer of the front packet of the queue. A chain without an address block has one peer, so it names NoPeer. Called in a section.
	PeerArg QueuedPeer() const {
		if constexpr (addressed) {
			return peerQueue.Front();
		} else {
			return NoPeer{};
		}
	}


	// True when the front packet was dropped with its peer by ResetPeer. A chain without an address block drops none. Called in a section.
	bool QueuedDropped() const {
		if constexpr (addressed && Plan::queued) {
			return peerQueue.FrontDropped();
		} else {
			return false;
		}
	}


	// Removes the front packet with its peer, once it has been sent or is no longer wanted. Called in a section.
	void PopQueued() {
		outgoing.Pop();
		if constexpr (addressed) {
			peerQueue.Pop();
		}
	}


	// Handles a queued packet that the outbox refused for good. A REQUEST settles its request with the refusal. A CANCEL of an open request is
	// held again: its mark is cleared, so the next Process queues it once more. Called in a section.
	void SettleRefused(PeerArg peer, const OutgoingPacket& packet, ResultStatus status) {
		if (packet.bytes.size() >= RequestWire::RequestHeader && packet.bytes[0] == RequestWire::KindRequest) {
			Slot* slot = FindOpen(peer, GetLe16(packet.bytes.data() + 2), packet.bytes[4]);
			if (slot != nullptr) {
				slot->Settle(status);
			}
		}

		if constexpr (Plan::requesterCancels) {
			if (packet.bytes.size() >= RequestWire::CancelSize && packet.bytes[0] == RequestWire::KindCancel) {
				Slot* slot = FindOpen(peer, GetLe16(packet.bytes.data() + 1), packet.bytes[3]);
				if (slot != nullptr) {
					slot->cancel.sent = false;
				}
			}
		}
	}


	// The handler of a ready request. The slot is freed inside a section of a concurrent layer; the handler runs outside it. A request with a
	// waiter gets its result in the waiter, inside the section, and no handler.
	void DeliverSlot(Slot& slot, uint32 nowUs) {
		typename Slot::FinalFn handler = nullptr;
		ResultStatus result = ResultStatus::ok;
		std::array<uint8, BuiltInWire::PingStamp> roundTrip;
		std::span<const uint8> body;
		uint8 from = 0;
		uint8 status = 0;
		{
			RequestSection<Plan::concurrent> section;
			if (slot.stage != RequestStage::ready) {
				return;
			}

			result = slot.result;
			if constexpr (Plan::receiving || Plan::uploading) {
				if (slot.DataChanged()) {
					status = RequestWire::CodeDataChanged;
				}
			}
			if constexpr (Plan::sendsPing) {
				if (IsPing(slot) && result == ResultStatus::ok) {
					PutLe32(roundTrip.data(), nowUs - slot.deadlineUs);
					body = roundTrip;
				}
			}

			// A request that ends locally ended without an answering node, so it names none: a deadline, an outcome, or the closing call of
			// a gathered request.
			if constexpr (addressed) {
				from = NoPeerIndex;
			}

			slot.stage = RequestStage::free;
			if constexpr (Plan::receiving || Plan::uploading) {
				CloseTransfer(static_cast<std::size_t>(&slot - slots.data()), result);
			}

			if constexpr (Plan::awaitable) {
				if (slot.await.waiter != nullptr) {
					AwaitWaiter* waiter = slot.await.waiter;
					slot.await.waiter = nullptr;
					waiter->deliver(*waiter, result, status, body);
					return;
				}
			}

			handler = slot.finalFn;
		}

		if constexpr (addressed) {
			if constexpr (Plan::concurrent) {
				if (handler != nullptr) {
					handler(result, status, body, from);
				}
			} else {
				handler(result, status, body, from);
			}
		} else {
			if constexpr (Plan::concurrent) {
				if (handler != nullptr) {
					handler(result, status, body);
				}
			} else {
				handler(result, status, body);
			}
		}
	}


	// True when the slot holds a ping, whose command index is not in the table. It is a constant false in a layer that sends no pings.
	static bool IsPing(const Slot& slot) {
		if constexpr (Plan::sendsPing) {
			return slot.command == BuiltInWire::PingSlotCommand;
		} else {
			(void)slot;
			return false;
		}
	}


	// True when a request of the slot has the reply deadline of the built-in request: a ping or a health request has its own, and a command has its
	// ReplyTimeoutMs.
	static bool TimedSlot(const Slot& slot) {
		return IsBuiltIn(slot) || Commands::commandTable[slot.command].replyTimeoutMs > 0;
	}


	// True when the slot's command is FailWhileDown. A built-in request is not: it waits for the connection.
	static bool FailsWhileDown(const Slot& slot) {
		return !IsBuiltIn(slot) && Commands::commandTable[slot.command].failWhileDown;
	}


	// True when the slot holds a built-in request (a ping or a health request), whose command index is not in the table. Every lookup of a
	// slot's command in the table is guarded by this. It is a constant false in a layer that sends no built-in request.
	static bool IsBuiltIn(const Slot& slot) {
		if constexpr (Plan::sendsBuiltIn) {
			return slot.command >= BuiltInWire::FirstBuiltInSlot;
		} else {
			(void)slot;
			return false;
		}
	}


	// Takes a slot for a built-in request and queues it: the next Process sends it, to the peer it names. The slot's number field holds the
	// padding of a ping until then. A full table returns busy, and a layer with no Reliable below and no session returns noInit; both use no
	// number.
	ResultStatus QueueBuiltIn(uint8 command, typename Slot::FinalFn finalFn, PeerArg peer, uint32 padding) {
		RequestSection<Plan::concurrent> section;
		if constexpr (!Plan::ownerBelow) {
			if (!session.given) {
				return ResultStatus::noInit;
			}
		}

		Slot* slot = FreeRequest();
		if (slot == nullptr) {
			return ResultStatus::busy;
		}

		slot->stage = RequestStage::queued;
		slot->command = command;
		slot->armNeeded = true;
		slot->result = ResultStatus::ok;
		slot->finalFn = finalFn;
		slot->SetPeer(peer);
		slot->number = static_cast<uint16>(padding);
		if constexpr (Plan::requesterCancels) {
			slot->cancel = RequestCancelSlot{};
		}

		return ResultStatus::ok;
	}


	// Sends one queued built-in request: a ping or a health request. Its deadline runs from the first Process after the call, sent or not: a
	// request that is still queued when the deadline has passed ends with the deadline's result and is not sent. A busy send keeps it queued
	// for the next Process; any other refusal ends it at once, and its handler gets that result. An accepted request takes its number and tag,
	// and keeps the deadline it has.
	void SendBuiltIn(Slot& slot, uint32 nowUs, const OutboxOf<MetaType>& outbox) {
		if (slot.armNeeded) {
			slot.armNeeded = false;
			slot.deadlineUs = nowUs + Plan::builtInTimeoutMs * Ticks::usPerMs;
		}

		if (Ticks::Reached(nowUs, slot.deadlineUs)) {
			slot.result = DeadlineResultOf(slot);
			slot.stage = RequestStage::ready;
			return;
		}

		std::array<uint8, Plan::builtInRequestBytes> packet;
		uint16 number = FreeNumber();
		uint8 tag = numbers.nextTag;
		std::size_t length = 0;
		if constexpr (Plan::sendsPing) {
			if (IsPing(slot)) {
				length = EncodePingRequest<Plan::hasTtl>(packet, number, tag, nowUs, slot.number, Plan::ttlStart);
			}
		}

		if constexpr (Plan::asksHealth) {
			if (!IsPing(slot)) {
				length = EncodeHealthRequest(packet, number, tag);
			}
		}

		ResultStatus status = Transmit(slot.Peer(), std::span<const uint8>(packet.data(), length), 0, outbox);
		if (status == ResultStatus::busy) {
			return;
		}

		if (status != ResultStatus::ok) {
			slot.result = status;
			slot.stage = RequestStage::ready;
			return;
		}

		slot.number = number;
		slot.tag = tag;
		slot.ClearDataChanged();
		slot.stage = RequestStage::open;
		Advance(number);
	}


	// The command index of the command with the id Id, in the table of the set. The id is unique in the set, so its value finds the command.
	template<auto Id>
	static constexpr std::size_t CommandIndexOf() {
		constexpr uint8 value = static_cast<uint8>(Id);
		return TypeList::IndexWhereItem(Commands::commandTable, [value](const CommandInfo& command) {
			return command.id == value;
		});
	}


	static constexpr uint16 Successor(uint16 number) {
		return number == 0xFFFF ? static_cast<uint16>(1) : static_cast<uint16>(number + 1);
	}


	// The packet of a command with no reply: no slot, and the number and tag are used only when the packet is taken or sent, with the
	// no-acknowledgement flag.
	template<bool FailWhileDown, Reach PacketReach = Reach::own>
	ResultStatus LaunchFire(PeerArg peer, std::size_t commandIndex, std::array<uint8, requestBytes>& packet, std::size_t bodyLength, const OutboxOf<MetaType>& outbox) {
		RequestSection<Plan::concurrent> section;
		if (LinkRefuses<FailWhileDown>(peer, outbox)) {
			return ResultStatus::noConnection;
		}

		uint16 number = FreeNumber();
		uint8 tag = numbers.nextTag;
		WriteHeader(Commands::commandTable[commandIndex].id, number, tag, packet);
		ResultStatus status = Transmit<PacketReach>(peer, std::span<const uint8>(packet.data(), RequestWire::RequestHeader + bodyLength), Meta::NoAcknowledgeFlag, outbox);
		if (status == ResultStatus::ok) {
			Advance(number);
		}

		return status;
	}


	// Moves past a number that was sent. The tag advances with the number, so a number that is used again has another tag.
	void Advance(uint16 number) {
		numbers.nextNumber = Successor(number);
		numbers.nextTag++;
	}


	// Writes the header of a REQUEST packet: the kind, the command id, the number and the tag. The body is already after it.
	static void WriteHeader(uint8 id, uint16 number, uint8 tag, std::array<uint8, requestBytes>& packet) {
		packet[0] = RequestWire::KindRequest;
		packet[1] = id;
		PutLe16(packet.data() + 2, number);
		packet[4] = tag;
	}


	// A number that no open request has, and that is not 0. The counter moves past it only when the request is sent.
	uint16 FreeNumber() const {
		uint16 candidate = numbers.nextNumber;
		while (candidate == 0 || NumberOpen(candidate)) {
			candidate = Successor(candidate);
		}

		return candidate;
	}


	bool NumberOpen(uint16 number) const {
		if constexpr (Plan::openCount > 0) {
			for (const Slot& slot : slots) {
				if (slot.stage == RequestStage::open && slot.number == number) {
					return true;
				}
			}
		} else {
			(void)number;
		}

		return false;
	}


	Slot* FreeRequest() {
		if constexpr (Plan::openCount > 0) {
			for (Slot& slot : slots) {
				if (slot.stage == RequestStage::free) {
					return &slot;
				}
			}
		}

		return nullptr;
	}


	// True when the slot was sent to the peer. A chain without an address block has one peer, so the test is not made there.
	bool SamePeer(const Slot& slot, PeerArg peer) const {
		if constexpr (addressed) {
			return slot.Peer() == peer;
		} else {
			(void)slot;
			(void)peer;
			return true;
		}
	}


	// The peer index a peer argument names: 0 for a chain without an address block.
	static uint8 PeerValue(PeerArg peer) {
		if constexpr (addressed) {
			return peer;
		} else {
			(void)peer;
			return 0;
		}
	}


	// True when the slot's command is Gathered(): its final comes from each answering node, so the slot matches a final by number and
	// tag alone and stays open until its deadline. A built-in slot is never gathered.
	static bool IsGathered(const Slot& slot) {
		if constexpr (Plan::sendsBuiltIn) {
			if (IsBuiltIn(slot)) {
				return false;
			}
		}

		return Commands::commandTable[slot.command].gathered;
	}


	// The open request a final closes or serves: the peer is part of the match, unless the slot's command is Gathered(), whose finals
	// come from every node of the broadcast.
	Slot* FindFinalSlot(PeerArg peer, uint16 number, uint8 tag) {
		if constexpr (!Plan::anyGathered) {
			return FindOpen(peer, number, tag);
		} else if constexpr (Plan::openCount > 0) {
			for (Slot& slot : slots) {
				if (slot.stage == RequestStage::open && slot.number == number && slot.tag == tag
					&& PeerValue(peer) != NoPeerIndex && (SamePeer(slot, peer) || IsGathered(slot))) {
					return &slot;
				}
			}
		} else {
			(void)peer;
			(void)number;
			(void)tag;
		}

		return nullptr;
	}


	// True while the request of a peer, a number and a tag is open on the requester side.
	bool IsOpenAt(PeerArg peer, uint16 number, uint8 tag) const {
		RequestSection<Plan::concurrent> section;
		if constexpr (Plan::openCount > 0) {
			for (const Slot& slot : slots) {
				if (slot.stage == RequestStage::open && SamePeer(slot, peer) && slot.number == number && slot.tag == tag) {
					return true;
				}
			}
		} else {
			(void)peer;
			(void)number;
			(void)tag;
		}

		return false;
	}


	// The open request of a peer, a number and a tag: only an open one (one that is not closed) is returned.
	Slot* FindOpen(PeerArg peer, uint16 number, uint8 tag) {
		if constexpr (Plan::openCount > 0) {
			for (Slot& slot : slots) {
				if (slot.stage == RequestStage::open && SamePeer(slot, peer) && slot.number == number && slot.tag == tag) {
					return &slot;
				}
			}
		} else {
			(void)peer;
			(void)number;
			(void)tag;
		}

		return nullptr;
	}


	// The open request with the number, or nullptr. A chain without an address block has no peer to match. Called in a section.
	Slot* FindOpenByNumber(uint16 number) {
		if constexpr (Plan::openCount > 0) {
			for (Slot& slot : slots) {
				if (slot.stage == RequestStage::open && slot.number == number) {
					return &slot;
				}
			}
		}

		(void)number;
		return nullptr;
	}


	// The open request with the number, made by the command with the id Id, or nullptr.
	template<auto Id>
	Slot* FindOpenOfCommand(PeerArg peer, uint16 number) {
		constexpr uint8 command = static_cast<uint8>(CommandIndexOf<Id>());
		const std::size_t index = TypeList::IndexWhereItem(slots, [this, peer, number, command](const Slot& slot) {
			return slot.stage == RequestStage::open && SamePeer(slot, peer) && slot.number == number && slot.command == command;
		});
		if (index < slots.size()) {
			return &slots[index];
		}

		return nullptr;
	}


	// The result of a deadline: operationCancelled when a cancel was made for the request (a held one counts), otherwise timeout.
	ResultStatus DeadlineResultOf(const Slot& slot) const {
		if constexpr (Plan::requesterCancels) {
			if (slot.cancel.requested) {
				return ResultStatus::operationCancelled;
			}
		}

		(void)slot;
		return ResultStatus::timeout;
	}


	// Sends the CANCEL of a request that asked for one, when it can go at once: the request is acknowledged, or there is no Reliable below.
	// A send the stack refuses leaves the cancel held; it is sent by the next call.
	void TrySendCancel(Slot& slot, const OutboxOf<MetaType>& outbox) {
		if constexpr (Plan::requesterCancels) {
			if (!slot.cancel.requested || slot.cancel.sent) {
				return;
			}

			if (Plan::ownerBelow && !slot.cancel.acked) {
				return;
			}

			std::array<uint8, RequestWire::CancelSize> packet{};
			packet[0] = RequestWire::KindCancel;
			PutLe16(packet.data() + 1, slot.number);
			packet[3] = slot.tag;
			if (Transmit(slot.Peer(), std::span<const uint8>(packet.data(), packet.size()), 0, outbox) == ResultStatus::ok) {
				slot.cancel.sent = true;
			}
		} else {
			(void)slot;
			(void)outbox;
		}
	}


	// The index of a slot in the table of the requester.
	std::size_t SlotIndexOf(const Slot& slot) const {
		return static_cast<std::size_t>(&slot - slots.data());
	}


	// True while the request in the slot waits for parts of a transfer that runs. See TransferReceiver::Waiting.
	bool ReceivingNow(const Slot& slot) const {
		if constexpr (Plan::receiving) {
			return transfers.Waiting(SlotIndexOf(slot));
		} else {
			(void)slot;
			return false;
		}
	}


	// Ends the transfer of the request in the slot, when the request closes: a download's sink gets its result, and an upload's source is
	// freed. Called in a section.
	void CloseTransfer(std::size_t slotIndex, ResultStatus result) {
		if constexpr (Plan::receiving) {
			transfers.Close(slotIndex, result);
		} else {
			(void)result;
		}

		if constexpr (Plan::uploading) {
			UploadEntry<Plan>* entry = UploadOf(slotIndex);
			if (entry != nullptr) {
				entry->Release();
			}
		} else {
			(void)slotIndex;
		}
	}


	// The upload entry bound to the slot with the index, or nullptr. Called in a section.
	UploadEntry<Plan>* UploadOf(std::size_t slotIndex) {
		for (UploadEntry<Plan>& entry : uploads) {
			if (entry.claimed && entry.slot != UploadEntry<Plan>::noSlot && entry.slot == slotIndex) {
				return &entry;
			}
		}

		return nullptr;
	}


	// The first upload entry that is not claimed, or nullptr. Called in a section.
	UploadEntry<Plan>* FreeUpload() {
		for (UploadEntry<Plan>& entry : uploads) {
			if (!entry.claimed) {
				return &entry;
			}
		}

		return nullptr;
	}


	// The source failure of an upload, from SendUploads: CANCEL goes to the peer of its request, and the request ends with the error of the failure
	// once the CANCEL is sent. A CANCEL the stack refuses is kept for the next Process. True when the entry was handled here.
	bool SendSourceFailure(UploadEntry<Plan>& entry, const OutboxOf<MetaType>& outbox) {
		std::array<uint8, RequestWire::CancelSize> cancel{};
		PeerArg peer{};
		uint8 failure = 0;
		{
			RequestSection<Plan::concurrent> section;
			if (!entry.claimed || !UploadBoundOpen(entry) || entry.sender.failure == 0) {
				return false;
			}

			Slot& slot = slots[entry.slot];
			failure = entry.sender.failure;
			cancel[0] = RequestWire::KindCancel;
			PutLe16(cancel.data() + 1, slot.number);
			cancel[3] = slot.tag;
			peer = slot.Peer();
		}

		if (Transmit(peer, std::span<const uint8>(cancel.data(), cancel.size()), 0, outbox) != ResultStatus::ok) {
			return true;
		}

		RequestSection<Plan::concurrent> section;
		if (entry.claimed && UploadBoundOpen(entry)) {
			slots[entry.slot].Settle(RequestWire::ResultOfCode(failure), failure == RequestWire::CodeDataChanged);
		}

		return true;
	}


	// True when the upload entry is bound to a slot whose request is open. Called in a section.
	bool UploadBoundOpen(const UploadEntry<Plan>& entry) const {
		return entry.slot != UploadEntry<Plan>::noSlot && entry.slot < slots.size() && slots[entry.slot].stage == RequestStage::open;
	}




	uint32 TimeoutUsOf(uint8 command) const {
		return Commands::commandTable[command].replyTimeoutMs * Ticks::usPerMs;
	}


	// The time that a request's deadline runs from its arming. An upload that still sends its parts gets twice its reply timeout: the receiver
	// asks at least once per loss timeout, which is one reply timeout, so a live receiver never trips the deadline. Once the ask that says done
	// has come, the deadline is the reply timeout again, and it guards the END and the FINAL.
	uint32 ArmUsOf(const Slot& slot) const {
		if constexpr (Plan::uploading) {
			const std::size_t slotIndex = static_cast<std::size_t>(&slot - slots.data());
			for (const UploadEntry<Plan>& entry : uploads) {
				if (entry.claimed && entry.slot == slotIndex && !entry.ending) {
					return static_cast<uint32>(2 * TimeoutUsOf(slot.command));
				}
			}
		}

		return TimeoutUsOf(slot.command);
	}


	void FailDownRequests() {
		if constexpr (Plan::usesLink) {
			for (Slot& slot : slots) {
				if (slot.stage == RequestStage::open && FailsWhileDown(slot)) {
					slot.Settle(ResultStatus::noConnection);
				}
			}
		}
	}


	// The final handler of a chain without an address block: the result and, for a reply, the status and the body, decoded from the bytes
	// of the packet. The peer of the chain is 0.
	template<auto Id, auto OnFinal>
	static void RunFinal(ResultStatus result, uint8 status, std::span<const uint8> body) {
		RunFinalAt<Id, OnFinal>(result, status, body, 0);
	}


	// The final handler of a chain with an address block: the same, and the peer that answered.
	template<auto Id, auto OnFinal>
	static void RunFinalPeered(ResultStatus result, uint8 status, std::span<const uint8> body, uint8 from) {
		RunFinalAt<Id, OnFinal>(result, status, body, from);
	}


	// The final handler of a Send of the id Id, with the signature its chain has: the peer is passed only on an addressed chain.
	template<auto Id, auto OnFinal>
	static constexpr typename Slot::FinalFn Ending() {
		if constexpr (addressed) {
			return &RunFinalPeered<Id, OnFinal>;
		} else {
			return &RunFinal<Id, OnFinal>;
		}
	}


	template<auto Id, auto OnFinal>
	static void RunFinalAt(ResultStatus result, uint8 status, std::span<const uint8> body, uint8 from) {
		using CommandType = CommandOf<Commands, Id>;
		if constexpr (CommandType::level == 2) {
			(void)status;
			(void)body;
			(void)from;
			OnFinal(result);
		} else {
			using FinalType = Final<typename CommandType::StatusType, typename CommandType::ReplyType>;
			FinalType reply{};
			reply.result = result;
			if constexpr (addressed) {
				reply.from = from;
			} else {
				(void)from;
			}

			if constexpr (Plan::receiving || Plan::uploading) {
				if (result == ResultStatus::ok) {
					reply.status = static_cast<typename CommandType::StatusType>(status);
					ResultStatus decoded = Decode(body, reply.body);
					if (decoded != ResultStatus::ok) {
						reply.result = decoded;
					}
				} else {
					reply.dataChangedFinal = status == RequestWire::CodeDataChanged;
				}
			} else {
				reply.status = static_cast<typename CommandType::StatusType>(status);
				if (result == ResultStatus::ok) {
					ResultStatus decoded = Decode(body, reply.body);
					if (decoded != ResultStatus::ok) {
						reply.result = decoded;
					}
				}
			}

			OnFinal(reply);
		}
	}


	template<auto Id, auto OnInterim>
	static void RunInterim(ResultStatus result, uint8 status) {
		using CommandType = CommandOf<Commands, Id>;
		Progress<typename CommandType::StatusType> progress{};
		progress.result = result;
		if (result == ResultStatus::ok) {
			progress.status = static_cast<typename CommandType::StatusType>(status);
		}

		OnInterim(progress);
	}
};

}
