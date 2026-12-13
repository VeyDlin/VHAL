#pragma once
#include <Protocols/Vub/Bytes.h>
#include <Protocols/Vub/Outbox.h>
#include <Protocols/Vub/Requests/Body.h>
#include <Protocols/Vub/Requests/BuiltIn.h>
#include <Protocols/Vub/Requests/Commands.h>
#include <Protocols/Vub/Requests/Concurrent.h>
#include <Protocols/Vub/Requests/Handlers.h>
#include <Protocols/Vub/Requests/TransferReceiver.h>
#include <Protocols/Vub/Requests/Sender.h>
#include <Protocols/Vub/Requests/Ticket.h>
#include <Protocols/Vub/Requests/Transfer.h>
#include <Protocols/Vub/Requests/Wire.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <span>
#include <tuple>
#include <type_traits>
#include <utility>


namespace Vub {


// The handlers of one On entry: the check of a request body and the call of the handler with a ticket. Defined here.
template<typename Commands, typename Entry>
struct OnRunner;


template<typename Commands, auto Id, auto Fn>
struct OnRunner<Commands, On<Id, Fn>> {
	using CommandType = CommandOf<Commands, Id>;
	using BodyType = typename CommandType::BodyType;
	using TicketType = Ticket<Commands, Id>;
	static constexpr bool hasTicket = CommandType::level >= 3;


	// The check of a request body: it decodes, so a bad body is refused and no ticket is taken for it.
	static ResultStatus Check(std::span<const uint8> body) {
		BodyType scratch{};
		return Decode(body, scratch);
	}


	// The call of the handler. A command with a reply gets its ticket; the others get the body only.
	static void Call(
		void* layer,
		const TicketOps* operations,
		uint16 number,
		uint8 slotIndex,
		uint8 generation,
		std::span<const uint8> body)
	{
		if constexpr (std::is_same_v<BodyType, NoBody>) {
			if constexpr (hasTicket) {
				Fn(TicketType(layer, operations, number, slotIndex, generation));
			} else {
				(void)layer;
				(void)operations;
				(void)number;
				(void)slotIndex;
				(void)generation;
				(void)body;
				Fn();
			}
		} else {
			BodyType value{};
			(void)Decode(body, value);
			if constexpr (hasTicket) {
				Fn(TicketType(layer, operations, number, slotIndex, generation), value);
			} else {
				(void)layer;
				(void)operations;
				(void)number;
				(void)slotIndex;
				(void)generation;
				Fn(value);
			}
		}
	}
};


// The cancel handler of one OnCancel entry: it gets the ticket of the request.
template<typename Commands, typename Entry>
struct OnCancelRunner;


template<typename Commands, auto Id, auto Fn>
struct OnCancelRunner<Commands, OnCancel<Id, Fn>> {
	using TicketType = Ticket<Commands, Id>;


	static void Call(void* layer, const TicketOps* operations, uint16 number, uint8 slotIndex, uint8 generation) {
		Fn(TicketType(layer, operations, number, slotIndex, generation));
	}
};


// The stage of a responder ticket: free, received (the body is copied, the handler is still to be called), open (the handler has it), or
// final (the final is encoded and waits to be sent).
enum class TicketStage : uint8 {
	free,
	received,
	open,
	final
};


// The interim state of a responder ticket: the pending interim is its status and its index. The index counts the interims of the request.
struct TicketInterim {
	uint8 status = 0;
	uint8 index = 0;
	bool pending = false;
};


// The cancel state of a ticket. requested is set when a CANCEL for the request is taken; refusal is set when a cancel-refused interim (0xF8)
// waits to be sent, after the interim that is pending, if any.
struct TicketCancel {
	bool requested = false;
	bool refusal = false;
};


// The no-acknowledgement mark of a reply: the request was a broadcast or a mask, so the reply is sent once and has no delivery. Only an
// addressed responder keeps it.
struct TicketNoAck {
	bool value = false;
};


// The upload of a ticket: the START tail of its request, as the request carried it, and the status its final carries, which the handler
// gave with Receive. A ticket that takes no upload has none of it.
struct TicketUpload {
	std::array<uint8, RequestWire::UploadTailCrcSize> tail{};
	std::size_t tailLength = 0;
	uint8 status = 0;
};


// The empty stand-ins for the upload storage of a ticket and for the receiver of the uploads. Their own types, so that an empty member of these
// takes no byte beside the other empty members, which are of NoStorage.
struct NoTicketUpload {
};


struct NoUploadReceiver {
};


// The moment a ticket's request arrived, for the reply slot: the reply waits for its slot after it. started is set when the first
// Process after the request opens the ticket sets the time.
struct TicketArrival {
	uint32 arrivedUs = 0;
	bool started = false;
};


// One request on the responder side. The bytes hold the request body, or the final packet once the final is made. The interim part is a
// member only when the set has interim commands, and the cancel part only when the responder answers cancels. The peer is NoPeer in a
// chain without an address block; the no-acknowledgement mark exists only on an addressed chain, and the arrival time only when the layer
// spreads its replies over slots.
template<std::size_t Bytes, bool Interim, bool Cancel, typename PeerT, bool Addressed, bool Slotted, bool Downloads, bool Uploads, typename Sender>
struct TicketSlot {
	std::array<uint8, Bytes> bytes{};
	[[no_unique_address]] std::conditional_t<Interim, TicketInterim, NoStorage> interim{};
	[[no_unique_address]] std::conditional_t<Cancel, TicketCancel, NoStorage> cancel{};
	uint32 deadlineUs = 0;
	uint16 number = 0;
	uint16 length = 0;
	TicketStage stage = TicketStage::free;
	uint8 tag = 0;
	uint8 command = 0;
	uint8 generation = 0;
	bool rearm = false;
	// The peer the request came from: NoPeer in a chain without an address block.
	[[no_unique_address]] PeerT peer{};
	[[no_unique_address]] std::conditional_t<Addressed, TicketNoAck, NoStorage> noAck{};
	[[no_unique_address]] std::conditional_t<Slotted, TicketArrival, NoStorage> arrival{};
	// The download of a ticket: a ticket whose source is set is sending, and it stays open, so its deadline, its cancel and its final work as
	// they do for a request.
	[[no_unique_address]] std::conditional_t<Downloads, Sender, NoStorage> transfer{};
	// The START tail and the final status of an upload: only a ticket of a layer that receives uploads has them.
	[[no_unique_address]] std::conditional_t<Uploads, TicketUpload, NoTicketUpload> upload{};


	// The peer the request came from, as the host of the transfers reads it.
	PeerT Peer() const {
		return peer;
	}
};


// A refusal waiting to be sent: the final of the request with the code, and the peer the request came from. The top bit of code marks a
// refusal to a broadcast, whose answer carries no acknowledgement; a wire code is 0 to 6, so the bit is free.
template<typename PeerT>
struct Refusal {
	uint16 number = 0;
	uint8 tag = 0;
	uint8 code = 0;
	[[no_unique_address]] PeerT peer{};
};


// The top bit of a refusal's code: the request it answers was a broadcast or a mask.
inline constexpr uint8 RefusalNoAckBit = 0x80;


// The peer of the one built-in reply that waits in its buffer, and whether the request that it answers was a broadcast. Only an addressed
// responder that answers a built-in request keeps them; the empty form is a base, so any other responder pays nothing.
template<bool Enabled>
struct BuiltInTargetHolder {
};


template<>
struct BuiltInTargetHolder<true> {
	uint8 builtInPeer = 0;
	bool builtInNoAck = false;
};


// The responder side of the requests layer: the tickets of the requests the handlers serve, and the refusal ring, which holds the
// refusals of the requests the tickets could not take and sends them in order from Process. It also holds the calls of the handlers.
// The layer gives its plan, so a set with no ticket or no refusal has no storage for them. The command set and the handler list are the
// layer's.
template<typename Commands, typename HandlerSet, typename Plan, typename MetaType = Meta>
class ResponderOf :
	private BuiltInReplyHolder<Plan::replyBytes>,
	private BuiltInTargetHolder<(!std::is_same_v<MetaType, Meta>) && (Plan::answerPing || Plan::answerHealth)> {

private:
	using PeerArg = PeerArgOf<MetaType>;
	static constexpr std::size_t ticketCount = Plan::ticketCount;
	static constexpr std::size_t refusalCount = Plan::refusalCount;
	static constexpr std::size_t handlerCount = Plan::handlerCount;
	static constexpr bool ticketed = Plan::ticketed;
	static constexpr bool anyInterim = Plan::anyInterim;
	static constexpr std::size_t largestRequest = Commands::largestRequest;
	static constexpr std::size_t largestReply = Commands::largestReply;
	// The CRC-32 that a download's FINAL carries after its status, when the layer has TransferCrc: the buffer holds the FINAL with it.
	static constexpr std::size_t downloadCrcBytes = (Plan::transferCrc && Commands::hasDownload) ? RequestWire::CrcBytes : 0;
	static constexpr std::size_t ticketBytes = std::max(largestRequest, RequestWire::FinalHeader + std::max<std::size_t>(largestReply, downloadCrcBytes));
	static constexpr std::array<std::size_t, Commands::commandCount> onIndex = Plan::onIndex;
	static constexpr std::array<std::size_t, Commands::commandCount> cancelIndex = Plan::cancelIndex;
	static constexpr bool addressed = !std::is_same_v<MetaType, Meta>;
	static constexpr bool slotted = Plan::replySlots > 0;
	using Slot = TicketSlot<ticketBytes, anyInterim, Plan::responderCancels, PeerArg, addressed, slotted, Plan::downloads, Plan::receivingUploads, TransferSender<Plan, TransferDirection::download>>;
	using RefusalOf = Refusal<PeerArg>;
	using UploadReceiver = TransferReceiver<Commands, Plan, TransferDirection::upload>;
	std::array<Slot, ticketCount> tickets{};
	[[no_unique_address]] std::conditional_t<Plan::receivingUploads, UploadReceiver, NoUploadReceiver> receiver{};
	[[no_unique_address]] std::conditional_t<(refusalCount > 0), RingBuffer<RefusalOf, static_cast<uint16>(refusalCount), Memory::Inside, RingAccess::callerLocked>, NoStorage> refusals{};
	static constexpr bool builtIns = Plan::answerPing || Plan::answerHealth;


public:
	// The table of the ticket calls of this layer: the layer's finish, open and, with interim commands, interim.
	static const TicketOps* Operations() {
		using Table = TicketOpsOf<Commands>;
		static constexpr Table operations = BuildOperations<Table>();
		return &operations;
	}


	// Takes a REQUEST, the responder's side. A request with a reply takes a ticket, or is refused from the ring; a command with no reply
	// runs at once, after the requests received earlier in the walk. noAck marks a reply to a broadcast, so it is sent once; a chain without
	// an address block leaves it false and builds none of the mark. Returns ok when the packet is consumed, busy when the refusal ring has
	// no room for its answer in a Counted() layer (the layer counts that in refused), and the error of a packet that is not consumed.
	[[gnu::noinline]] ResultStatus Take(PeerArg peer, std::span<const uint8> packet, bool noAck = false, uint8 ttl = 0) {
		if (packet.size() < RequestWire::RequestHeader) {
			return ResultStatus::invalidData;
		}

		uint8 id = packet[1];
		uint16 number = GetLe16(packet.data() + 2);
		uint8 tag = packet[4];
		if (number == 0) {
			return ResultStatus::invalidData;
		}

		if constexpr (Plan::answerPing) {
			if (id == BuiltInWire::IdPing) {
				return TakePing(peer, noAck, ttl, number, tag, packet);
			}
		}

		if constexpr (Plan::answerHealth) {
			if (id == BuiltInWire::IdHealth) {
				return TakeHealth(peer, noAck, number, tag);
			}
		}

		std::size_t command = CommandIndexById(id);
		bool answers = command >= Commands::commandCount || Commands::commandTable[command].level >= 3;
		if constexpr (ticketed) {
			RequestSection<Plan::concurrent> section;
			Slot* open = FindTicketByNumber(peer, number);
			if (open != nullptr && answers) {
				if (open->tag != tag) {
					if constexpr (Plan::counted) {
						if (RingFull()) {
							return ResultStatus::busy;
						}
					}

					Refuse(peer, noAck, number, tag, RequestWire::CodeBusy);
				}

				return ResultStatus::ok;
			}
		}

		uint8 code = AdmitByIndex(peer, noAck, command, number, tag, packet.subspan(RequestWire::RequestHeader));
		if (code == RequestWire::CodeOk) {
			return ResultStatus::ok;
		}

		if (answers) {
			if constexpr (Plan::counted) {
				if (RingFull()) {
					return ResultStatus::busy;
				}
			}

			Refuse(peer, noAck, number, tag, code);
			return ResultStatus::ok;
		}

		if (code == RequestWire::CodeNotSupported) {
			return ResultStatus::notSupported;
		}

		return ResultStatus::invalidData;
	}


	// Runs the handlers of the received requests, in arrival order. A received request's ticket is open after this: its deadline is armed in
	// Process. It takes no clock, so Take can call it: a command with no reply runs after the requests received earlier in the walk.
	void RunReceived() {
		if constexpr (ticketCount > 0) {
			for (std::size_t index = 0; index < ticketCount; index++) {
				Slot& slot = tickets[index];
				{
					RequestSection<Plan::concurrent> section;
					if (slot.stage != TicketStage::received) {
						continue;
					}

					if constexpr (Plan::responderCancels) {
						if (slot.cancel.requested) {
							WriteFinalError(slot, RequestWire::CodeCancelled);
							continue;
						}
					}

					slot.stage = TicketStage::open;
					slot.rearm = true;
				}

				CallCommand(slot.command, static_cast<uint8>(index), slot, std::make_index_sequence<Commands::commandCount>());
			}
		}
	}


	// Takes a CANCEL. A cancel of a ticket that is received or open is recorded: the cancel handler of a cancellable command runs from Process,
	// and a command that is not cancellable gets the cancel-refused interim. A CANCEL of a number that is not open, of another tag, or of a
	// ticket that already has its final is dropped with no reply. The packet is consumed.
	ResultStatus TakeCancel(PeerArg peer, std::span<const uint8> packet) {
		if (packet.size() < RequestWire::CancelSize) {
			return ResultStatus::invalidData;
		}

		if constexpr (Plan::responderCancels) {
			RequestSection<Plan::concurrent> section;
			uint16 number = GetLe16(packet.data() + 1);
			uint8 tag = packet[3];
			Slot* slot = FindTicketByNumber(peer, number);
			if (slot == nullptr || slot->tag != tag) {
				return ResultStatus::ok;
			}

			if (slot->stage != TicketStage::received && slot->stage != TicketStage::open) {
				return ResultStatus::ok;
			}

			if (Commands::commandTable[slot->command].cancellable) {
				slot->cancel.requested = true;
			} else {
				QueueRefusal(*slot);
			}

			return ResultStatus::ok;
		} else {
			(void)packet;
			return ResultStatus::notSupported;
		}
	}


	// Runs the cancel handler of each open ticket that was cancelled. The handler runs once: a ticket it leaves open gets the final
	// operationCancelled, and then it is not open.
	void RunCancels() {
		if constexpr (ticketCount > 0 && Plan::responderCancels) {
			for (std::size_t index = 0; index < ticketCount; index++) {
				Slot& slot = tickets[index];
				bool cancelled = false;
				{
					RequestSection<Plan::concurrent> section;
					cancelled = slot.stage == TicketStage::open && slot.cancel.requested;
				}

				if (cancelled) {
					RunCancelHandler(static_cast<uint8>(index), slot);
					RequestSection<Plan::concurrent> section;
					if (slot.stage == TicketStage::open) {
						WriteFinalError(slot, RequestWire::CodeCancelled);
					}
				}
			}
		}
	}


	// The time that a ticket's deadline runs from its arming. A download that is sending gets the larger of TicketTimeoutMs and twice the command's
	// ReplyTimeoutMs: its receiver asks at least once per loss timeout, which is one reply timeout, so a live transfer is not ended by the ticket.
	// A ticket that only waits for its handler, or that carries no transfer, gets TicketTimeoutMs.
	uint32 ArmUsOf(const Slot& slot) const {
		const uint32 ticketUs = static_cast<uint32>(Commands::commandTable[slot.command].ticketTimeoutMs * Ticks::usPerMs);
		if constexpr (Plan::downloads) {
			if (slot.transfer.source != nullptr) {
				const uint32 replyUs = static_cast<uint32>(2 * Commands::commandTable[slot.command].replyTimeoutMs * Ticks::usPerMs);
				return ticketUs > replyUs ? ticketUs : replyUs;
			}
		}

		return ticketUs;
	}


	// Arms the deadline of each ticket that was opened or given an interim since the last Process.
	void RearmTickets(uint32 nowUs) {
		if constexpr (ticketCount > 0) {
			RequestSection<Plan::concurrent> section;
			for (Slot& slot : tickets) {
				if constexpr (Plan::replySlots == 0) {
					// Without reply slots only an open ticket has a deadline to arm, as before.
					if (slot.stage == TicketStage::open && slot.rearm) {
						slot.rearm = false;
						slot.deadlineUs = nowUs + ArmUsOf(slot);
					}
				} else {
					if (slot.stage == TicketStage::free || !slot.rearm) {
						continue;
					}

					if (slot.stage == TicketStage::open) {
						slot.deadlineUs = nowUs + ArmUsOf(slot);
					}

					slot.rearm = false;
					// The first Process after the request was received is its arrival for the reply slot; a later rearm (an interim) keeps it.
					if (!slot.arrival.started) {
						slot.arrival.started = true;
						slot.arrival.arrivedUs = nowUs;
					}
				}
			}
		} else {
			(void)nowUs;
		}
	}


	// A ticket that its handler never finished ends with the final timeout (code 5). A cancellable command's cancel handler runs first, as
	// it does on a restart; a ticket the handler finishes keeps its final.
	void ExpireTickets(uint32 nowUs) {
		if constexpr (ticketCount > 0) {
			for (Slot& slot : tickets) {
				bool due = false;
				{
					RequestSection<Plan::concurrent> section;
					due = slot.stage == TicketStage::open && Ticks::Reached(nowUs, slot.deadlineUs) && !UploadWaiting(static_cast<std::size_t>(&slot - tickets.data()));
				}

				if (due) {
					if constexpr (Plan::responderCancels) {
						RunCancelHandler(static_cast<uint8>(&slot - tickets.data()), slot);
						RequestSection<Plan::concurrent> section;
						if (slot.stage != TicketStage::open) {
							continue;
						}
					}

					RequestSection<Plan::concurrent> section;
					if (slot.stage == TicketStage::open) {
						WriteFinalError(slot, RequestWire::CodeTimeout);
					}
				}
			}
		} else {
			(void)nowUs;
		}
	}


	// The address block freed the peer index: the tickets of that peer are closed, and its refusals are dropped unsent, so no reply reaches the
	// peer that takes the index. A ticket that the handler still holds is not live any more (its stage is free), so its answer is refused.
	void ClosePeer(PeerArg peer) {
		RequestSection<Plan::concurrent> section;
		if constexpr (ticketCount > 0) {
			for (Slot& slot : tickets) {
				if (slot.stage != TicketStage::free && PeerMatches(slot.peer, peer)) {
					EndUpload(static_cast<std::size_t>(&slot - tickets.data()), RequestWire::CodeCancelled);
					slot.stage = TicketStage::free;
				}
			}
		}

		if constexpr (refusalCount > 0) {
			uint16 held = refusals.Size();
			for (uint16 index = 0; index < held; index++) {
				RefusalOf refusal = *refusals.Front();
				refusals.Drop(1);
				if (!PeerMatches(refusal.peer, peer)) {
					refusals.Push(refusal);
				}
			}
		}

		if constexpr (builtIns && addressed) {
			if (this->builtInReply.held && this->builtInPeer == peer) {
				this->builtInReply.held = false;
			}
		}
	}


	// The send of a packet to a peer: an AddressMeta names the peer, and a Meta has none, so a chain without an address block sends as
	// before. The no-acknowledgement mark is set on a reply to a broadcast, which is sent once and has no delivery.
	static ResultStatus SendTo(const OutboxOf<MetaType>& outbox, PeerArg peer, bool noAck, std::span<const uint8> packet) {
		if constexpr (std::is_same_v<MetaType, Meta>) {
			(void)peer;
			(void)noAck;
			return outbox.Send(packet);
		} else {
			MetaType meta{};
			SetPeerOf(meta, peer);
			if (noAck) {
				meta.flags = static_cast<uint8>(meta.flags | Meta::NoAcknowledgeFlag);
			}

			return outbox.Send(packet, meta);
		}
	}


	// True when the ticket's reply may go out at this Process: with reply slots, the reply waits for its slot after its request's arrival.
	template<typename TicketType>
	static bool ReplyDue(const TicketType& slot, std::size_t index, uint32 nowUs) {
		if constexpr (Plan::replySlots > 0) {
			const uint32 part = static_cast<uint32>(index % Plan::replySlots);
			return Ticks::Reached(nowUs, slot.arrival.arrivedUs + part * Plan::replySlotUs);
		} else {
			(void)slot;
			(void)index;
			(void)nowUs;
			return true;
		}
	}


	// The no-acknowledgement mark of a ticket's reply: the request it answers was a broadcast or a mask.
	template<typename TicketType>
	static bool SlotNoAck(const TicketType& slot) {
		if constexpr (addressed) {
			return slot.noAck.value;
		} else {
			(void)slot;
			return false;
		}
	}


	// The no-acknowledgement mark of a refusal: the request it answers was a broadcast or a mask.
	static bool RefusalNoAck(const RefusalOf& refusal) {
		if constexpr (addressed) {
			return (refusal.code & RefusalNoAckBit) != 0;
		} else {
			(void)refusal;
			return false;
		}
	}


	// Sends what one ticket has waiting, in order: its interim, the interim that refuses a cancel, and its final. A busy send keeps its packet for
	// the next Process and ends the ticket's turn. The state is read and written inside sections; each send is made outside them, since the
	// send may call the link.
	void SendTicket(Slot& slot, uint32 nowUs, std::size_t index, const OutboxOf<MetaType>& outbox) {
		if constexpr (Plan::replySlots > 0) {
			if (!ReplyDue(slot, index, nowUs)) {
				return;
			}
		} else {
			(void)nowUs;
			(void)index;
		}

		if constexpr (anyInterim) {
			std::array<uint8, RequestWire::InterimSize> packet{};
			bool pending = false;
			{
				RequestSection<Plan::concurrent> section;
				pending = slot.interim.pending;
				if (pending) {
					packet[0] = RequestWire::KindInterim;
					PutLe16(packet.data() + 1, slot.number);
					packet[3] = slot.tag;
					packet[4] = slot.interim.index;
					packet[5] = slot.interim.status;
				}
			}

			if (pending) {
				if (SendTo(outbox, slot.peer, SlotNoAck(slot), std::span<const uint8>(packet.data(), packet.size())) == ResultStatus::busy) {
					return;
				}

				RequestSection<Plan::concurrent> section;
				slot.interim.pending = false;
			}
		}

		if constexpr (Plan::responderCancels) {
			bool refusal = false;
			uint8 index = 0;
			{
				RequestSection<Plan::concurrent> section;
				refusal = slot.cancel.refusal;
				if constexpr (anyInterim) {
					index = slot.interim.index;
				}
			}

			if (refusal) {
				if (index == RequestWire::LastInterimIndex) {
					RequestSection<Plan::concurrent> section;
					slot.cancel.refusal = false;
				} else {
					uint8 next = static_cast<uint8>(index + 1);
					std::array<uint8, RequestWire::InterimSize> packet{};
					packet[0] = RequestWire::KindInterim;
					PutLe16(packet.data() + 1, slot.number);
					packet[3] = slot.tag;
					packet[4] = next;
					packet[5] = RequestWire::StatusCancelRefused;
					if (SendTo(outbox, slot.peer, SlotNoAck(slot), std::span<const uint8>(packet.data(), packet.size())) == ResultStatus::busy) {
						return;
					}

					RequestSection<Plan::concurrent> section;
					if constexpr (anyInterim) {
						slot.interim.index = next;
					}

					slot.cancel.refusal = false;
				}
			}
		}

		bool isFinal = false;
		{
			RequestSection<Plan::concurrent> section;
			isFinal = slot.stage == TicketStage::final;
			if constexpr (anyInterim) {
				// Another thread can queue an interim and then the final after the interim was checked above. The final waits for the next
				// Process, so the interim goes first and is not lost with the slot.
				if (slot.interim.pending) {
					isFinal = false;
				}
			}
		}

		if (isFinal) {
			ResultStatus status = SendTo(outbox, slot.peer, SlotNoAck(slot), std::span<const uint8>(slot.bytes.data(), slot.length));
			if (status != ResultStatus::busy) {
				RequestSection<Plan::concurrent> section;
				slot.stage = TicketStage::free;
			}
		}
	}


	// Sends what is waiting on a layer without reply slots, in order: the refusals, then each ticket's interim and final. A busy send keeps
	// its packet for the next Process; any other result ends it.
	void SendResponses(const OutboxOf<MetaType>& outbox) requires (Plan::replySlots == 0) {
		SendQueuedReplies(outbox);
		for (Slot& slot : tickets) {
			SendTicket(slot, 0, 0, outbox);
		}
	}


	// The same on a layer with reply slots: a ticket's reply waits for its slot after its request's arrival.
	void SendResponses(uint32 nowUs, const OutboxOf<MetaType>& outbox) requires (Plan::replySlots > 0) {
		SendQueuedReplies(outbox);
		for (std::size_t index = 0; index < ticketCount; index++) {
			SendTicket(tickets[index], nowUs, index, outbox);
		}
	}


private:
	// The refusals and the one built-in reply, which have no reply slot. A busy send keeps its packet for the next Process.
	[[gnu::always_inline]] void SendQueuedReplies(const OutboxOf<MetaType>& outbox) {
		if constexpr (refusalCount > 0) {
			while (const RefusalOf* front = refusals.Front()) {
				const RefusalOf& refusal = *front;
				std::array<uint8, RequestWire::FinalErrorSize> packet{};
				packet[0] = RequestWire::KindFinal;
				PutLe16(packet.data() + 1, refusal.number);
				packet[3] = refusal.tag;
				packet[4] = static_cast<uint8>(refusal.code & ~RefusalNoAckBit);
				if (SendTo(outbox, refusal.peer, RefusalNoAck(refusal), std::span<const uint8>(packet.data(), packet.size())) == ResultStatus::busy) {
					return;
				}

				refusals.Drop(1);
			}
		}

		if constexpr (builtIns) {
			if (this->builtInReply.held) {
				PeerArg builtInPeer{};
				bool builtInNoAck = false;
				if constexpr (addressed) {
					builtInPeer = this->builtInPeer;
					builtInNoAck = this->builtInNoAck;
				}

				if (SendTo(outbox, builtInPeer, builtInNoAck, std::span<const uint8>(this->builtInReply.bytes.data(), this->builtInReply.length)) != ResultStatus::busy) {
					this->builtInReply.held = false;
				}
			}
		}
	}


public:


	// The restart: the tickets are freed (a final that is still waiting to be sent is discarded), and the refusal ring is emptied.
	void OnRestart() {
		if constexpr (builtIns) {
			this->builtInReply.held = false;
		}

		for (Slot& slot : tickets) {
			if constexpr (Plan::responderCancels) {
				bool open = false;
				{
					RequestSection<Plan::concurrent> section;
					open = slot.stage == TicketStage::open;
				}

				if (open) {
					RunCancelHandler(static_cast<uint8>(&slot - tickets.data()), slot);
				}

				RequestSection<Plan::concurrent> section;
				slot.cancel = TicketCancel{};
			}

			RequestSection<Plan::concurrent> section;
			slot.stage = TicketStage::free;
			ReleaseTransfer(slot, RequestWire::CodeCancelled);
			if constexpr (anyInterim) {
				slot.interim.pending = false;
			}
		}

		if constexpr (refusalCount > 0) {
			refusals.Clear();
		}
	}


	// Fills the health reply taken in this walk: the counters, then the user body from its fill. The fill runs once per request, from Process,
	// before the replies are sent, so the reply goes out in the same Process. The counters are those the stack and the layer hold at this Process.
	void FillHealth(const StackCounters& counters, uint16 refused, uint16 lateReplies, uint16 eventsLost) {
		if constexpr (Plan::answerHealth) {
			if (this->builtInReply.held && this->builtInReply.length == 0) {
				uint8* at = this->builtInReply.bytes.data() + RequestWire::FinalHeader;
				// The count is the constant StackCountersBytes, which is never zero.
				std::memcpy(at, reinterpret_cast<const uint8*>(&counters), BuiltInWire::StackCountersBytes);
				PutLe16(at + BuiltInWire::StackCountersBytes, refused);
				PutLe16(at + BuiltInWire::StackCountersBytes + 2, lateReplies);
				PutLe16(at + BuiltInWire::StackCountersBytes + 4, eventsLost);
				(*Plan::healthFill)(std::span<uint8>(this->builtInReply.bytes.data() + BuiltInWire::HealthReplyHeader, Plan::answerHealthBytes));
				this->builtInReply.length = BuiltInWire::HealthReplyHeader + Plan::answerHealthBytes;
			}
		} else {
			(void)counters;
			(void)refused;
			(void)lateReplies;
			(void)eventsLost;
		}
	}


private:
	// The refusal code of a request that is taken: 0 when it was admitted, 2, 3 or 4 when it was refused. The index of an unknown command
	// is commandCount, and that is refused as notSupported.
	uint8 AdmitByIndex(PeerArg peer, bool noAck, std::size_t command, uint16 number, uint8 tag, std::span<const uint8> body) {
		return AdmitFrom<0>(peer, noAck, command, number, tag, body);
	}


	// The command at index Index admits the request, or the next index is tried; past the table the request is not supported.
	template<std::size_t Index>
	uint8 AdmitFrom(PeerArg peer, bool noAck, std::size_t command, uint16 number, uint8 tag, std::span<const uint8> body) {
		if constexpr (Index >= Commands::commandCount) {
			(void)peer;
			(void)noAck;
			(void)command;
			(void)number;
			(void)tag;
			(void)body;
			return RequestWire::CodeNotSupported;
		} else {
			if (command == Index) {
				return AdmitOne<Index>(peer, noAck, number, tag, body);
			}

			return AdmitFrom<Index + 1>(peer, noAck, command, number, tag, body);
		}
	}


	template<std::size_t Index>
	uint8 AdmitOne(PeerArg peer, bool noAck, uint16 number, uint8 tag, std::span<const uint8> body) {
		constexpr std::size_t handler = onIndex[Index];
		if constexpr (handler >= handlerCount) {
			(void)peer;
			(void)number;
			(void)tag;
			(void)body;
			return RequestWire::CodeNotSupported;
		} else {
			using Entry = std::tuple_element_t<(handler < handlerCount ? handler : 0), typename HandlerSet::List>;
			using Runner = OnRunner<Commands, Entry>;
			using BodyType = typename Runner::BodyType;
			// An upload's request carries the START tail after its body: the tail is cut off before the body is checked.
			constexpr bool uploadCommand = Plan::receivingUploads && Commands::commandTable[Index].transfer == CommandTransfer::upload;
			std::span<const uint8> tail{};
			if constexpr (uploadCommand) {
				constexpr std::size_t bodyBytes = BodyViewOf<BodyType>.maxSize;
				if (body.size() != bodyBytes + RequestWire::UploadTailSize && body.size() != bodyBytes + RequestWire::UploadTailCrcSize) {
					return RequestWire::CodeInvalidData;
				}

				tail = body.subspan(bodyBytes);
				body = body.first(bodyBytes);
			}

			(void)tail;
			if (Runner::Check(body) != ResultStatus::ok) {
				return RequestWire::CodeInvalidData;
			}

			// A tail the receiver cannot take is refused before the handler runs: a tail that does not decode, or a start that the receiver refuses.
			if constexpr (uploadCommand) {
				RequestWire::StartFields start{};
				if (!RequestWire::DecodeUploadTail(tail, start)) {
					return RequestWire::CodeInvalidData;
				}

				if (UploadReceiver::StartRefusal(start) != ResultStatus::ok) {
					return RequestWire::CodeInvalidParameter;
				}
			}

			if constexpr (Runner::hasTicket) {
				RequestSection<Plan::concurrent> section;
				Slot* slot = FreeTicket();
				if (slot == nullptr) {
					return RequestWire::CodeBusy;
				}

				std::size_t length = std::min(body.size(), BodyViewOf<BodyType>.maxSize);
				for (std::size_t byte = 0; byte < length; byte++) {
					slot->bytes[byte] = body[byte];
				}

				slot->number = number;
				slot->tag = tag;
				slot->peer = peer;
				if constexpr (addressed) {
					slot->noAck.value = noAck;
				}

				slot->command = static_cast<uint8>(Index);
				if constexpr (uploadCommand) {
					slot->upload.tailLength = tail.size();
					for (std::size_t byte = 0; byte < tail.size(); byte++) {
						slot->upload.tail[byte] = tail[byte];
					}
				}
				slot->length = static_cast<uint16>(length);
				slot->generation++;
				if constexpr (anyInterim) {
					slot->interim = TicketInterim{};
				}

				if constexpr (Plan::responderCancels) {
					slot->cancel = TicketCancel{};
				}

				if constexpr (Plan::replySlots > 0) {
					slot->arrival = TicketArrival{};
				}

				slot->rearm = false;
				slot->stage = TicketStage::received;
				return RequestWire::CodeOk;
			} else {
				(void)peer;
				(void)noAck;
				RunReceived();
				Runner::Call(nullptr, nullptr, number, 0, 0, body);
				return RequestWire::CodeOk;
			}
		}
	}


	// The built-in ping: its reply goes into the one reply buffer, which Process sends. A second ping while the buffer is unsent is refused busy,
	// and a ping whose padding is above the layer's maximum is refused invalidData (its reply would not fit the buffer). On a chain whose
	// address block carries the count, the request has a start count byte and the reply carries the hops the packet took.
	ResultStatus TakePing(PeerArg peer, bool noAck, uint8 ttl, uint16 number, uint8 tag, std::span<const uint8> packet) {
		if constexpr (Plan::answerPing) {
			constexpr std::size_t body = BuiltInWire::PingRequest + (Plan::hasTtl ? 1 : 0);
			if (packet.size() < body) {
				return ResultStatus::invalidData;
			}

			if (packet.size() - body > Plan::answerPadding) {
				return RefuseOrBusy(peer, noAck, number, tag, RequestWire::CodeInvalidData);
			}

			if (this->builtInReply.held) {
				return RefuseOrBusy(peer, noAck, number, tag, RequestWire::CodeBusy);
			}

			EncodePingReply(this->builtInReply, packet);
			if constexpr (Plan::hasTtl) {
				// The request's byte at PingRequest is its start count; the reply's byte at PingReply is the hops the packet took.
				this->builtInReply.bytes[BuiltInWire::PingReply] = static_cast<uint8>(packet[BuiltInWire::PingRequest] - ttl);
			}

			if constexpr (addressed) {
				this->builtInPeer = PeerIndexOf(peer);
				this->builtInNoAck = noAck;
			}

			return ResultStatus::ok;
		} else {
			(void)ttl;
			(void)number;
			(void)tag;
			(void)packet;
			return ResultStatus::notSupported;
		}
	}


	// The health request: its reply header goes into the one reply buffer, and the body waits for FillHealth in Process. A second built-in
	// request while the buffer is unsent is refused busy, as a ping is. A request with a body has the body ignored.
	ResultStatus TakeHealth(PeerArg peer, bool noAck, uint16 number, uint8 tag) {
		if constexpr (Plan::answerHealth) {
			if (this->builtInReply.held) {
				return RefuseOrBusy(peer, noAck, number, tag, RequestWire::CodeBusy);
			}

			StartHealthReply(this->builtInReply, number, tag);
			if constexpr (addressed) {
				this->builtInPeer = PeerIndexOf(peer);
				this->builtInNoAck = noAck;
			}

			return ResultStatus::ok;
		} else {
			(void)number;
			(void)tag;
			return ResultStatus::notSupported;
		}
	}


private:
	std::size_t CommandIndexById(uint8 id) const {
		for (std::size_t index = 0; index < Commands::commandCount; index++) {
			if (Commands::commandTable[index].id == id) {
				return index;
			}
		}

		return Commands::commandCount;
	}


	Slot* FreeTicket() {
		if constexpr (ticketCount > 0) {
			for (Slot& slot : tickets) {
				if (slot.stage == TicketStage::free) {
					return &slot;
				}
			}
		}

		return nullptr;
	}


	// The ticket of a request by its number and its peer: a request number is unique per peer, so two peers may hold the same number.
	Slot* FindTicketByNumber(PeerArg peer, uint16 number) {
		if constexpr (ticketCount > 0) {
			for (Slot& slot : tickets) {
				if (slot.stage != TicketStage::free && slot.number == number && PeerMatches(slot.peer, peer)) {
					return &slot;
				}
			}
		} else {
			(void)peer;
			(void)number;
		}

		return nullptr;
	}


	// The peer index of a peer argument: 0 for a chain without an address block. The built-in reply keeps the index in its target.
	static uint8 PeerIndexOf(PeerArg peer) {
		if constexpr (addressed) {
			return peer;
		} else {
			(void)peer;
			return 0;
		}
	}


	// True when a ticket's peer is the peer of the call. A chain without an address block has one peer, so it always matches.
	static bool PeerMatches(PeerArg ticketPeer, PeerArg peer) {
		if constexpr (std::is_same_v<PeerArg, NoPeer>) {
			(void)ticketPeer;
			(void)peer;
			return true;
		} else {
			return ticketPeer == peer;
		}
	}


	// Queues the cancel-refused interim of a ticket. It is sent after the pending interim, if there is one; one refusal waits at a time, so a
	// second CANCEL of the same request queues nothing further.
	void QueueRefusal(Slot& slot) {
		if constexpr (Plan::responderCancels) {
			if (!slot.cancel.refusal) {
				slot.cancel.refusal = true;
				slot.rearm = true;
			}
		} else {
			(void)slot;
		}
	}


	// Calls the cancel handler of a ticket's command, when the set has one for it. The handler gets the ticket.
	void RunCancelHandler(uint8 slotIndex, Slot& slot) {
		if constexpr (Plan::responderCancels) {
			CallCancelCommand(slot.command, slotIndex, slot, std::make_index_sequence<Commands::commandCount>());
		} else {
			(void)slotIndex;
			(void)slot;
		}
	}


	template<std::size_t... Index>
	void CallCancelCommand(uint8 command, uint8 slotIndex, Slot& slot, std::index_sequence<Index...>) {
		(void)command;
		(void)slotIndex;
		(void)slot;
		((command == Index ? (CallCancelOne<Index>(slotIndex, slot), true) : false) || ...);
	}


	template<std::size_t Index>
	void CallCancelOne(uint8 slotIndex, Slot& slot) {
		constexpr std::size_t handler = cancelIndex[Index];
		if constexpr (handler < handlerCount) {
			using Entry = std::tuple_element_t<handler, typename HandlerSet::List>;
			OnCancelRunner<Commands, Entry>::Call(this, Operations(), slot.number, slotIndex, slot.generation);
		} else {
			(void)slotIndex;
			(void)slot;
		}
	}


	// The final operationCancelled of a live open ticket, queued from the ticket's own call.
	ResultStatus QueueCancelled(uint8 index, uint8 generation, uint16 number) {
		RequestSection<Plan::concurrent> section;
		if (!TicketLive(index, generation, number)) {
			return ResultStatus::notAvailable;
		}

		WriteFinalError(tickets[index], RequestWire::CodeCancelled);
		return ResultStatus::ok;
	}


	// A refusal of a built-in request, with the same rule as a refusal of a served command: when the ring has no room, a Counted() layer
	// returns busy, so the layer counts it in refused and consumes the packet; any other layer drops it without a count.
	ResultStatus RefuseOrBusy(PeerArg peer, bool noAck, uint16 number, uint8 tag, uint8 code) {
		if constexpr (Plan::counted) {
			if (RingFull()) {
				return ResultStatus::busy;
			}
		}

		Refuse(peer, noAck, number, tag, code);
		return ResultStatus::ok;
	}


	// True when the refusal ring has no room. A refusal then is not kept, and a Counted() layer counts it in refused.
	bool RingFull() const {
		if constexpr (refusalCount > 0) {
			return refusals.IsFull();
		} else {
			return true;
		}
	}


	void Refuse(PeerArg peer, bool noAck, uint16 number, uint8 tag, uint8 code) {
		if constexpr (refusalCount > 0) {
			if (refusals.IsFull()) {
				return;
			}

			RefusalOf refusal{};
			refusal.number = number;
			refusal.tag = tag;
			refusal.code = code;
			refusal.peer = peer;
			if constexpr (addressed) {
				if (noAck) {
					refusal.code = static_cast<uint8>(code | RefusalNoAckBit);
				}
			} else {
				(void)noAck;
			}

			refusals.Push(refusal);
		} else {
			(void)peer;
			(void)noAck;
			(void)number;
			(void)tag;
			(void)code;
		}
	}


	template<std::size_t... Index>
	void CallCommand(uint8 command, uint8 slotIndex, Slot& slot, std::index_sequence<Index...>) {
		(void)command;
		(void)slotIndex;
		(void)slot;
		((command == Index ? (CallOne<Index>(slotIndex, slot), true) : false) || ...);
	}


	template<std::size_t Index>
	void CallOne(uint8 slotIndex, Slot& slot) {
		constexpr std::size_t handler = onIndex[Index];
		if constexpr (handler < handlerCount) {
			using Entry = std::tuple_element_t<handler, typename HandlerSet::List>;
			OnRunner<Commands, Entry>::Call(
				this,
				Operations(),
				slot.number,
				slotIndex,
				slot.generation,
				std::span<const uint8>(slot.bytes.data(), slot.length)
			);
		} else {
			(void)slotIndex;
			(void)slot;
		}
	}


	// The live ticket of a handle's call: its slot holds the generation and the request number, and is open. A ticket of an earlier request
	// that the slot has since taken (the generation wraps) is not live.
	bool TicketLive(uint8 index, uint8 generation, uint16 number) const {
		RequestSection<Plan::concurrent> section;
		if constexpr (ticketCount > 0) {
			if (index < ticketCount) {
				const Slot& slot = tickets[index];
				return slot.stage == TicketStage::open && slot.generation == generation && slot.number == number;
			}
		}

		return false;
	}


	ResultStatus QueueInterim(uint8 index, uint8 generation, uint16 number, uint8 status) {
		RequestSection<Plan::concurrent> section;
		if constexpr (anyInterim) {
			if (!TicketLive(index, generation, number)) {
				return ResultStatus::notAvailable;
			}

			Slot& slot = tickets[index];
			if (slot.interim.pending) {
				return ResultStatus::busy;
			}

			if constexpr (Plan::responderCancels) {
				if (slot.cancel.refusal) {
					return ResultStatus::busy;
				}
			}

			if (slot.interim.index == RequestWire::LastInterimIndex) {
				return ResultStatus::invalidParameter;
			}

			slot.interim.index++;
			slot.interim.status = status;
			slot.interim.pending = true;
			slot.rearm = true;
			return ResultStatus::ok;
		} else {
			(void)index;
			(void)generation;
			(void)number;
			(void)status;
			return ResultStatus::notAvailable;
		}
	}


	ResultStatus QueueFinal(
		uint8 index,
		uint8 generation,
		uint16 number,
		uint8 status,
		std::span<const uint8> body)
	{
		RequestSection<Plan::concurrent> section;
		if (!TicketLive(index, generation, number)) {
			return ResultStatus::notAvailable;
		}

		Slot& slot = tickets[index];
		slot.bytes[0] = RequestWire::KindFinal;
		PutLe16(slot.bytes.data() + 1, slot.number);
		slot.bytes[3] = slot.tag;
		slot.bytes[4] = RequestWire::CodeOk;
		slot.bytes[5] = status;
		ReleaseTransfer(slot, RequestWire::CodeOk);
		std::size_t length = std::min(body.size(), ticketBytes - RequestWire::FinalHeader);
		for (std::size_t byte = 0; byte < length; byte++) {
			slot.bytes[RequestWire::FinalHeader + byte] = body[byte];
		}

		slot.length = static_cast<uint16>(RequestWire::FinalHeader + length);
		slot.stage = TicketStage::final;
		return ResultStatus::ok;
	}


	// Writes the final packet of an error code into the slot's bytes: the request's number and tag, the code, and no body.
	// Ends the transfer of a ticket, when the ticket goes final with the code: a download's source is released, so the sender holds nothing of it
	// after its final, and an upload's sink is freed with the result of the code.
	void ReleaseTransfer(Slot& slot, uint8 code) {
		if constexpr (Plan::downloads) {
			slot.transfer.Release();
		} else {
			(void)slot;
		}

		EndUpload(static_cast<std::size_t>(&slot - tickets.data()), code);
	}


	void WriteFinalError(Slot& slot, uint8 code) {
		ReleaseTransfer(slot, code);
		slot.bytes[0] = RequestWire::KindFinal;
		PutLe16(slot.bytes.data() + 1, slot.number);
		slot.bytes[3] = slot.tag;
		slot.bytes[4] = code;
		slot.length = RequestWire::FinalErrorSize;
		slot.stage = TicketStage::final;
	}


	static ResultStatus InterimOp(
		void* layer,
		uint8 index,
		uint8 generation,
		uint16 number,
		uint8 status)
	{
		ResponderOf* self = static_cast<ResponderOf*>(layer);
		return self->QueueInterim(index, generation, number, status);
	}


	static ResultStatus FinishOp(
		void* layer,
		uint8 index,
		uint8 generation,
		uint16 number,
		uint8 status,
		std::span<const uint8> body)
	{
		ResponderOf* self = static_cast<ResponderOf*>(layer);
		return self->QueueFinal(index, generation, number, status, body);
	}


public:
	// Takes a PART of an upload, from the requester: the receiver writes the part to the sink of its ticket. A packet of another kind is dropped.
	ResultStatus TakeUploadPart(PeerArg peer, std::span<const uint8> packet) {
		if constexpr (Plan::receivingUploads) {
			ReceiverHost host{*this};
			return receiver.TakePart(host, peer, packet);
		} else {
			(void)peer;
			(void)packet;
			return ResultStatus::notSupported;
		}
	}


	// Takes the END of an upload, from the requester. An END that comes after the ask that says done ends the ticket with the handler's status,
	// and an END with an error code ends it with that code. An END before that ask, or of a request with no open ticket, is dropped.
	ResultStatus TakeEnd(PeerArg peer, std::span<const uint8> packet) {
		if constexpr (Plan::receivingUploads) {
			RequestWire::EndFields end{};
			if (!RequestWire::DecodeEnd(packet, end)) {
				return ResultStatus::invalidData;
			}

			RequestSection<Plan::concurrent> section;
			Slot* slot = FindOpenTicket(peer, end.number, end.tag);
			if (slot == nullptr) {
				return ResultStatus::ok;
			}

			const std::size_t index = static_cast<std::size_t>(slot - tickets.data());
			typename UploadReceiver::Entry* entry = receiver.For(index);
			if (entry == nullptr || !entry->doneSent) {
				return ResultStatus::ok;
			}

			if constexpr (Plan::transferCrc) {
				// The END's CRC is checked against the transfer. A mismatch turns an ok END into an error of invalidData.
				const ResultStatus crcStatus = receiver.CheckEndCrc(index, end.hasCrc, end.crc);
				if (end.code == RequestWire::CodeOk && crcStatus != ResultStatus::ok) {
					end.code = RequestWire::CodeInvalidData;
				}
			}

			if (end.code != RequestWire::CodeOk) {
				WriteFinalError(*slot, end.code);
			} else {
				QueueFinal(static_cast<uint8>(index), slot->generation, slot->number, slot->upload.status, std::span<const uint8>());
			}

			return ResultStatus::ok;
		} else {
			(void)peer;
			(void)packet;
			return ResultStatus::notSupported;
		}
	}


	// The receiver's work of each upload, from Process: its deadline, the ASK with the done flag, and the ASK of the parts that the window asks
	// for. Process runs it after the tickets' deadlines, so a ticket that waits for parts is not expired by its own deadline.
	void ReceiveUploads(uint32 nowUs, const OutboxOf<MetaType>& outbox) {
		if constexpr (Plan::receivingUploads) {
			ReceiverHost host{*this};
			receiver.Serve(host, nowUs, outbox);
		} else {
			(void)nowUs;
			(void)outbox;
		}
	}


	// Takes an ASK of a download, from the receiver. The ranges it asks for join the queue, in order. An ask the queue has no room for, one that
	// names a part past the data, or one with a count above AskRanges is dropped with no reply; the receiver asks again. An ASK with the done
	// flag ends the download: its final carries the status. A data tag that is not the source's ends it at the next Process with
	// CodeDataChanged. An ASK of a ticket that is not sending is consumed with no reply.
	ResultStatus TakeAsk(PeerArg peer, std::span<const uint8> packet) {
		if constexpr (Plan::downloads) {
			if (packet.size() < RequestWire::AskHeader) {
				return ResultStatus::invalidData;
			}

			RequestSection<Plan::concurrent> section;
			uint16 number = GetLe16(packet.data() + 1);
			uint8 tag = packet[3];
			Slot* slot = FindTicketByNumber(peer, number);
			if (slot == nullptr || slot->tag != tag || slot->stage != TicketStage::open || slot->transfer.source == nullptr) {
				return ResultStatus::ok;
			}

			typename TransferSender<Plan, TransferDirection::download>::AskOutcome outcome = TransferSender<Plan, TransferDirection::download>::AskOutcome::ignored;
			ResultStatus status = slot->transfer.TakeAsk(packet, outcome);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (outcome == TransferSender<Plan, TransferDirection::download>::AskOutcome::done) {
				if constexpr (Plan::transferCrc) {
					// The FINAL waits for the CRC of the whole data: CatchUpDownloads sends it when the catch-up is done.
					if (slot->transfer.CrcReady()) {
						QueueDownloadFinal(static_cast<uint8>(slot - tickets.data()), slot->generation, slot->number, slot->transfer.status);
					}
				} else {
					QueueFinal(static_cast<uint8>(slot - tickets.data()), slot->generation, slot->number, slot->transfer.status, std::span<const uint8>());
				}
			} else if (outcome == TransferSender<Plan, TransferDirection::download>::AskOutcome::queued) {
				slot->rearm = true;
			}

			return ResultStatus::ok;
		} else {
			(void)peer;
			(void)packet;
			return ResultStatus::notSupported;
		}
	}


	// The next bulk packet of the layer: the START of a download that has not sent it, else the first part of the first asked range, read from
	// its source. A download whose source failed sends nothing here; its error final goes out at the next Process. Nothing to send, and a busy
	// source, answer noDataAvailable: the stack asks again at the next Process.
	Result<std::size_t> NextPart(Meta& meta, std::span<uint8> out) {
		if constexpr (Plan::downloads) {
			for (Slot& slot : tickets) {
				RequestSection<Plan::concurrent> section;
				if (slot.stage != TicketStage::open || slot.transfer.source == nullptr || slot.transfer.failure != 0) {
					continue;
				}

				if (slot.transfer.startPending) {
					return slot.transfer.StartPacket(slot.number, slot.tag, out);
				}

				if (slot.transfer.queued > 0) {
					Result<std::size_t> part = slot.transfer.PartPacket(slot.number, slot.tag, out);
					if (part.IsOk()) {
						meta.flags = static_cast<uint8>(meta.flags | Meta::NoAcknowledgeFlag);
					}

					return part;
				}
			}

			return ResultStatus::noDataAvailable;
		} else {
			(void)meta;
			(void)out;
			return ResultStatus::noDataAvailable;
		}
	}


	// The catch-up of the CRC of each download whose ask said done: the source is read up to its end, a part's length per call, and the FINAL goes
	// out once the CRC is whole. Called from Process, before the failed transfers end.
	void CatchUpDownloads() {
		if constexpr (Plan::downloads && Plan::transferCrc) {
			for (Slot& slot : tickets) {
				RequestSection<Plan::concurrent> section;
				if (slot.stage != TicketStage::open || slot.transfer.source == nullptr || !slot.transfer.Finishing()) {
					continue;
				}

				slot.transfer.CatchUp();
				if (slot.transfer.CrcReady() && slot.transfer.failure == 0) {
					QueueDownloadFinal(static_cast<uint8>(&slot - tickets.data()), slot.generation, slot.number, slot.transfer.status);
				}
			}
		}
	}


	// Ends the downloads whose source failed: each one sends its error final, which releases the source. Called from Process.
	void EndFailedTransfers() {
		if constexpr (Plan::downloads) {
			for (Slot& slot : tickets) {
				RequestSection<Plan::concurrent> section;
				if (slot.stage == TicketStage::open && slot.transfer.source != nullptr && slot.transfer.failure != 0) {
					WriteFinalError(slot, slot.transfer.failure);
				}
			}
		}
	}


private:
	// The FINAL of a download whose data is whole: its status, then the CRC-32 of the data when the layer has TransferCrc. The CRC is read before
	// the final releases the source. Called in a section.
	ResultStatus QueueDownloadFinal(uint8 index, uint8 generation, uint16 number, uint8 status) {
		if constexpr (Plan::transferCrc) {
			std::array<uint8, RequestWire::CrcBytes> crcBytes{};
			PutLe32(crcBytes.data(), tickets[index].transfer.CrcValue());
			return QueueFinal(index, generation, number, status, crcBytes);
		} else {
			return QueueFinal(index, generation, number, status, std::span<const uint8>());
		}
	}


	// The start of a download on an open ticket. The START goes out with the next bulk packet, so a source's data is read only after it.
	// Busy when the layer's transfers all run, and invalidParameter for a source larger than the largest transfer.
	ResultStatus QueueTransfer(uint8 index, uint8 generation, uint16 number, ISource* source, uint8 finalStatus) {
		if constexpr (Plan::downloads) {
			RequestSection<Plan::concurrent> section;
			if (!TicketLive(index, generation, number) || tickets[index].transfer.source != nullptr) {
				return ResultStatus::notAvailable;
			}

			if (source == nullptr || source->Size() > Plan::maxTransferBytes) {
				return ResultStatus::invalidParameter;
			}

			std::size_t active = 0;
			for (const Slot& slot : tickets) {
				if (slot.stage == TicketStage::open && slot.transfer.source != nullptr) {
					active++;
				}
			}

			if (active >= Plan::transferCount) {
				return ResultStatus::busy;
			}

			Slot& slot = tickets[index];
			slot.transfer.Begin(*source, finalStatus);
			slot.rearm = true;
			return ResultStatus::ok;
		} else {
			(void)index;
			(void)generation;
			(void)number;
			(void)source;
			(void)finalStatus;
			return ResultStatus::notSupported;
		}
	}


	// The table of the calls of this layer for a set: the finish and open calls, and each call the table has, set to this layer's function.
	template<typename Table>
	static constexpr Table BuildOperations() {
		Table table{};
		table.finish = &FinishOp;
		table.open = &OpenOp;
		if constexpr (requires (Table& value) { value.interim; }) {
			table.interim = &InterimOp;
		}

		if constexpr (requires (Table& value) { value.cancelled; }) {
			table.cancelled = &CancelledOp;
		}

		if constexpr (requires (Table& value) { value.send; }) {
			table.send = &SendOp;
		}

		if constexpr (requires (Table& value) { value.receive; }) {
			table.receive = &ReceiveOp;
		}

		if constexpr (requires (Table& value) { value.declared; }) {
			table.declared = &DeclaredOp;
		}

		if constexpr (requires (Table& value) { value.pause; }) {
			table.pause = &PauseOp;
		}

		if constexpr (requires (Table& value) { value.resume; }) {
			table.resume = &ResumeOp;
		}

		return table;
	}


	// The receipt of an upload of a ticket: the ticket's request takes the sink, and its START tail, which the ticket kept, starts the transfer.
	// The final of the ticket carries the status. Busy when the layer's transfers all run, and notAvailable for a ticket that is not open or that
	// has a transfer already.
	ResultStatus QueueReceive(uint8 index, uint8 generation, uint16 number, ISink* sink, uint8 status, bool resume, uint32 resumeBytes) {
		if constexpr (Plan::receivingUploads) {
			RequestSection<Plan::concurrent> section;
			if (!TicketLive(index, generation, number) || sink == nullptr || receiver.For(index) != nullptr) {
				return ResultStatus::notAvailable;
			}

			typename UploadReceiver::Entry* entry = receiver.Free();
			if (entry == nullptr) {
				return ResultStatus::busy;
			}

			Slot& slot = tickets[index];
			entry->Claim(*sink);
			entry->Bind(index);
			if (resume) {
				entry->ResumeFrom(resumeBytes);
			}

			slot.upload.status = status;
			ReceiverHost host{*this};
			(void)receiver.TakeTail(host, slot.peer, slot.number, slot.tag, std::span<const uint8>(slot.upload.tail.data(), slot.upload.tailLength));
			slot.rearm = true;
			return ResultStatus::ok;
		} else {
			(void)index;
			(void)generation;
			(void)number;
			(void)sink;
			(void)status;
			(void)resume;
			(void)resumeBytes;
			return ResultStatus::notSupported;
		}
	}


	static ResultStatus ReceiveOp(void* layer, uint8 index, uint8 generation, uint16 number, ISink* sink, uint8 status, bool resume, uint32 resumeBytes) {
		ResponderOf* self = static_cast<ResponderOf*>(layer);
		return self->QueueReceive(index, generation, number, sink, status, resume, resumeBytes);
	}


	// The open ticket of a request by its number, its tag and its peer, or nullptr. Called in a section.
	Slot* FindOpenTicket(PeerArg peer, uint16 number, uint8 tag) {
		Slot* slot = FindTicketByNumber(peer, number);
		if (slot == nullptr || slot->tag != tag || slot->stage != TicketStage::open) {
			return nullptr;
		}

		return slot;
	}


	// True while the upload of a ticket waits for parts: its deadline is then the receiver's loss rule, not the ticket's. Called in a section.
	bool UploadWaiting(std::size_t index) const {
		if constexpr (Plan::receivingUploads) {
			return receiver.Waiting(index);
		} else {
			(void)index;
			return false;
		}
	}


	// Ends the upload of a ticket with the result of the code: its sink gets the result, and its entry is freed. Called in a section.
	void EndUpload(std::size_t index, uint8 code) {
		if constexpr (Plan::receivingUploads) {
			receiver.Close(index, code == RequestWire::CodeOk ? ResultStatus::ok : RequestWire::ResultOfCode(code));
		} else {
			(void)index;
			(void)code;
		}
	}


	// Ends an open ticket that its upload's receiver ended: the final is a timeout, or invalidData for any other error. Called in a section.
	void FinishTicketOf(std::size_t index, ResultStatus status) {
		if (tickets[index].stage == TicketStage::open) {
			WriteFinalError(tickets[index], status == ResultStatus::timeout ? RequestWire::CodeTimeout : RequestWire::CodeInvalidData);
		}
	}


	// The calls the receiver of the uploads makes on its responder: the open ticket of a request, the slot of a ticket, the deadline's time, the
	// sends, and the end of a ticket. The receiver is templated on this host, so it keeps no pointer of its own to the responder.
	struct ReceiverHost {
		using Slot = typename ResponderOf::Slot;
		using PeerArg = typename ResponderOf::PeerArg;
		using Outbox = OutboxOf<MetaType>;

		ResponderOf& responder;


		Slot* FindOpen(PeerArg peer, uint16 number, uint8 tag) {
			return responder.FindOpenTicket(peer, number, tag);
		}


		std::size_t SlotIndexOf(const Slot& slot) const {
			return static_cast<std::size_t>(&slot - responder.tickets.data());
		}


		bool IsOpen(std::size_t index) const {
			return index < ticketCount && responder.tickets[index].stage == TicketStage::open;
		}


		Slot& SlotAt(std::size_t index) {
			return responder.tickets[index];
		}


		// The loss timeout of an upload: one reply timeout of the command, which the requester's ask rate is bounded by.
		uint32 LossTimeoutUsOf(uint8 command) const {
			return static_cast<uint32>(Commands::commandTable[command].replyTimeoutMs * Ticks::usPerMs);
		}


		// The guard of the END after every part is held: the ticket's TicketTimeoutMs.
		uint32 DoneTimeoutUsOf(uint8 command) const {
			return static_cast<uint32>(Commands::commandTable[command].ticketTimeoutMs * Ticks::usPerMs);
		}


		// The receiver's packets are sent as they are: the flags of the packet are not used on a chain without an address block.
		ResultStatus Transmit(PeerArg peer, std::span<const uint8> packet, uint8 flags, const Outbox& outbox) {
			(void)flags;
			return SendTo(outbox, peer, false, packet);
		}


		void Settle(std::size_t index, ResultStatus status) {
			responder.FinishTicketOf(index, status);
		}
	};


	static ResultStatus SendOp(
		void* layer,
		uint8 index,
		uint8 generation,
		uint16 number,
		ISource* source,
		uint8 finalStatus)
	{
		ResponderOf* self = static_cast<ResponderOf*>(layer);
		return self->QueueTransfer(index, generation, number, source, finalStatus);
	}


	static bool OpenOp(const void* layer, uint8 index, uint8 generation, uint16 number) {
		const ResponderOf* self = static_cast<const ResponderOf*>(layer);
		return self->TicketLive(index, generation, number);
	}


	// The declared size and part size of the upload of a live ticket, from the START tail the ticket kept. False for a ticket that is not live,
	// and on a layer that receives no uploads.
	bool DeclaredOf(uint8 index, uint8 generation, uint16 number, DeclaredUpload& result) const {
		if constexpr (Plan::receivingUploads) {
			RequestSection<Plan::concurrent> section;
			if (!TicketLive(index, generation, number)) {
				return false;
			}

			const Slot& slot = tickets[index];
			RequestWire::StartFields start{};
			if (!RequestWire::DecodeUploadTail(std::span<const uint8>(slot.upload.tail.data(), slot.upload.tailLength), start)) {
				return false;
			}

			result.size = start.size;
			result.partBytes = start.partBytes;
			result.dataTag = start.dataTag;
			return true;
		} else {
			(void)index;
			(void)generation;
			(void)number;
			(void)result;
			return false;
		}
	}


	static bool DeclaredOp(const void* layer, uint8 index, uint8 generation, uint16 number, DeclaredUpload& result) {
		const ResponderOf* self = static_cast<const ResponderOf*>(layer);
		return self->DeclaredOf(index, generation, number, result);
	}


	// The pause or resume of the upload of a live ticket: its receiver asks for nothing while paused. notFound for a ticket with no running upload,
	// and on a layer that receives no uploads.
	ResultStatus SetUploadPaused(uint8 index, uint8 generation, uint16 number, bool paused) {
		if constexpr (Plan::receivingUploads) {
			RequestSection<Plan::concurrent> section;
			if (!TicketLive(index, generation, number) || !receiver.SetPaused(index, paused)) {
				return ResultStatus::notFound;
			}

			return ResultStatus::ok;
		} else {
			(void)index;
			(void)generation;
			(void)number;
			(void)paused;
			return ResultStatus::notFound;
		}
	}


	static ResultStatus PauseOp(void* layer, uint8 index, uint8 generation, uint16 number) {
		ResponderOf* self = static_cast<ResponderOf*>(layer);
		return self->SetUploadPaused(index, generation, number, true);
	}


	static ResultStatus ResumeOp(void* layer, uint8 index, uint8 generation, uint16 number) {
		ResponderOf* self = static_cast<ResponderOf*>(layer);
		return self->SetUploadPaused(index, generation, number, false);
	}


	static ResultStatus CancelledOp(void* layer, uint8 index, uint8 generation, uint16 number) {
		ResponderOf* self = static_cast<ResponderOf*>(layer);
		return self->QueueCancelled(index, generation, number);
	}
};

}
