#pragma once
#include <Protocols/Vub/Requests/Body.h>
#include <Protocols/Vub/Requests/Commands.h>
#include <Protocols/Vub/Requests/Wire.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>


namespace Vub {


// The storage of a part that is off: an empty type, so a member of this type costs no bytes when its part has no slots or no tickets.
struct NoStorage {
};


// The number of a request, never 0. The layer returns it from Send, and the caller keeps it to identify the request.
struct RequestId {
	uint16 number = 0;
};


// The calls a ticket makes on its layer. The ticket holds a pointer to the table of its layer type, so the ticket type needs only its
// command set and its id. A call names the slot, its generation and the request number: a ticket is live only when all three match.
struct TicketOps {
	ResultStatus (*finish)(
		void* layer,
		uint8 slotIndex,
		uint8 generation,
		uint16 number,
		uint8 status,
		std::span<const uint8> body);
	bool (*open)(const void* layer, uint8 slotIndex, uint8 generation, uint16 number);
};


// The table of a set with interim commands: the table of TicketOps and the interim call.
struct TicketInterimOps : TicketOps {
	ResultStatus (*interim)(
		void* layer,
		uint8 slotIndex,
		uint8 generation,
		uint16 number,
		uint8 status);
};


// The table of a set with a cancellable command: the cancelled call.
struct TicketCancelOps : TicketOps {
	ResultStatus (*cancelled)(void* layer, uint8 slotIndex, uint8 generation, uint16 number);
};


// The table of a set with interim commands and a cancellable command: both calls.
struct TicketCancelInterimOps : TicketInterimOps {
	ResultStatus (*cancelled)(void* layer, uint8 slotIndex, uint8 generation, uint16 number);
};


class ISource;
class ISink;


// The table of a set with a download: the interim and cancel calls of a set with them, and the send call of a download.
struct TicketSendOps : TicketCancelInterimOps {
	ResultStatus (*send)(
		void* layer,
		uint8 slotIndex,
		uint8 generation,
		uint16 number,
		ISource* source,
		uint8 status);
};


// The declared size and part size of an upload, as its request's START tail gave them. The size is the peer's claim: a sink checks its own
// bounds. Both are 0 for a ticket that is not open.
struct DeclaredUpload {
	uint32 size = 0;
	uint16 partBytes = 0;
	uint32 dataTag = 0;
};


// The table of a set with an upload: the table of its other calls, the receive call, which takes the sink of an upload, and the declared call,
// which gives the size and part size of the upload.
template<typename Base>
struct TicketReceiveOps : Base {
	ResultStatus (*receive)(
		void* layer,
		uint8 slotIndex,
		uint8 generation,
		uint16 number,
		ISink* sink,
		uint8 status,
		bool resume,
		uint32 resumeBytes);
	bool (*declared)(
		const void* layer,
		uint8 slotIndex,
		uint8 generation,
		uint16 number,
		DeclaredUpload& result);
	ResultStatus (*pause)(void* layer, uint8 slotIndex, uint8 generation, uint16 number);
	ResultStatus (*resume)(void* layer, uint8 slotIndex, uint8 generation, uint16 number);
};


// True when the command set has a cancellable command. A set without one has no cancel call.
template<typename Commands>
inline constexpr bool SetIsCancellable = AnyCommandFlag(Commands::commandTable, &CommandInfo::cancellable);


// The table of the calls of a set other than the receive call: the send call when the set has a download, and the interim and cancel calls
// as the set has them.
template<typename Commands>
using TicketCallOpsOf = std::conditional_t<
	Commands::hasDownload,
	TicketSendOps,
	std::conditional_t<
		Commands::hasInterim && SetIsCancellable<Commands>,
		TicketCancelInterimOps,
		std::conditional_t<
			Commands::hasInterim,
			TicketInterimOps,
			std::conditional_t<SetIsCancellable<Commands>, TicketCancelOps, TicketOps>>>>;


// The table type of a set: it holds exactly the calls the set has, so a call a set does not have is not built. A set with an upload adds the
// receive call.
template<typename Commands>
using TicketOpsOf = std::conditional_t<Commands::hasUpload, TicketReceiveOps<TicketCallOpsOf<Commands>>, TicketCallOpsOf<Commands>>;


// The responder's ticket of one request: a value the handler holds and finishes at any time. Its calls are the layer's, through its
// table. A ticket is valid while its slot holds the same generation and the same request number, and is open; any other ticket answers
// notAvailable.
template<typename Commands, auto Id>
class Ticket {
public:
	using CommandType = CommandOf<Commands, Id>;
	using StatusType = typename CommandType::StatusType;
	using ReplyType = typename CommandType::ReplyType;


private:
	static constexpr std::size_t replySize = BodyViewOf<ReplyType>.maxSize;
	void* layer;
	const TicketOps* ops;
	uint16 number;
	uint8 index;
	uint8 generation;


public:
	// A ticket that holds no request: its calls answer notAvailable, and Open is false. A handler may store a ticket in a variable.
	Ticket() : layer(nullptr), ops(nullptr), number(0), index(0), generation(0) {
	}


	Ticket(
		void* layerObject,
		const TicketOps* operations,
		uint16 requestNumber,
		uint8 slotIndex,
		uint8 slotGeneration) :
		layer(layerObject), ops(operations), number(requestNumber), index(slotIndex), generation(slotGeneration)
	{
	}


	// An interim reply: the status, with the index of the reply counted by the layer. busy while the last interim is still unsent. The command
	// must be declared Interim(): the layer has no interim call for a set without one. A status of 0xF0 or more is invalidParameter, and
	// nothing is sent.
	ResultStatus Interim(StatusType status) const {
		static_assert(CommandInfoOf<Commands, Id>().interim,
			"Ticket::Interim needs the command to be declared Interim(): add .Interim() after its Reply");
		if (static_cast<uint8>(status) >= RequestWire::StatusReservedFrom) {
			return ResultStatus::invalidParameter;
		}

		if (ops == nullptr) {
			return ResultStatus::notAvailable;
		}

		const TicketOpsOf<Commands>* setOps = static_cast<const TicketOpsOf<Commands>*>(ops);
		return setOps->interim(layer, index, generation, number, static_cast<uint8>(status));
	}


	// The final of a command with a status only. Compile error for a command with a reply body. A status of 0xF0 or more is invalidParameter,
	// and nothing is sent.
	ResultStatus Finish(StatusType status) const requires (std::is_same_v<ReplyType, NoBody>) {
		if (static_cast<uint8>(status) >= RequestWire::StatusReservedFrom) {
			return ResultStatus::invalidParameter;
		}

		if (ops == nullptr) {
			return ResultStatus::notAvailable;
		}

		return ops->finish(layer, index, generation, number, static_cast<uint8>(status), std::span<const uint8>());
	}


	// The final of a command with a status and a reply body. Compile error for a command with no reply body. A status of 0xF0 or more is
	// invalidParameter, and nothing is sent.
	ResultStatus Finish(StatusType status, const ReplyType& body) const requires (!std::is_same_v<ReplyType, NoBody>) {
		if (static_cast<uint8>(status) >= RequestWire::StatusReservedFrom) {
			return ResultStatus::invalidParameter;
		}

		if (ops == nullptr) {
			return ResultStatus::notAvailable;
		}

		std::array<uint8, replySize> bytes{};
		if constexpr (BodyHasTail<ReplyType>) {
			// A reply with a Tail is sent in the bytes it holds, and a Tail too long for its array is refused
			Result<std::size_t> encoded = Encode(body, std::span<uint8>(bytes.data(), bytes.size()));
			if (!encoded.IsOk()) {
				return encoded.Error();
			}

			return ops->finish(layer, index, generation, number, static_cast<uint8>(status), std::span<const uint8>(bytes.data(), encoded.Value()));
		} else {
			(void)Encode(body, std::span<uint8>(bytes.data(), bytes.size()));
			return ops->finish(layer, index, generation, number, static_cast<uint8>(status), std::span<const uint8>(bytes.data(), bytes.size()));
		}
	}


	// The final operationCancelled. It is queued while the ticket is open, from any handler of the request. Only a set with a cancellable
	// command has the call.
	ResultStatus Cancelled() const requires (SetIsCancellable<Commands>) {
		if (ops == nullptr) {
			return ResultStatus::notAvailable;
		}

		const TicketOpsOf<Commands>* setOps = static_cast<const TicketOpsOf<Commands>*>(ops);
		return setOps->cancelled(layer, index, generation, number);
	}


	// The start of a download of this request: the source's parts go to the receiver, and the final carries status when the receiver has
	// every part (an ASK with the done flag). The ticket is open until the transfer ends, so Open() stays true. Busy when the layer's
	// Transfers(n) transfers run already, invalidParameter for a status of 0xF0 or more or a source larger than MaxTransferBytes, and
	// notAvailable for a ticket that is not open. The command must be Download().
	ResultStatus Send(ISource& source, StatusType status) const {
		static_assert(CommandInfoOf<Commands, Id>().transfer == CommandTransfer::download,
			"Ticket::Send needs the command to be declared Download(): add .Download() after its Reply");
		if (static_cast<uint8>(status) >= RequestWire::StatusReservedFrom) {
			return ResultStatus::invalidParameter;
		}

		if (ops == nullptr) {
			return ResultStatus::notAvailable;
		}

		const TicketOpsOf<Commands>* setOps = static_cast<const TicketOpsOf<Commands>*>(ops);
		return setOps->send(layer, index, generation, number, &source, static_cast<uint8>(status));
	}


	// True while the request is open: no final is queued or sent for it.
	bool Open() const {
		if (ops == nullptr) {
			return false;
		}

		return ops->open(layer, index, generation, number);
	}


	// The receipt of an upload of this request: the sink takes the parts of the request's START tail, and the final carries status when the
	// requester's END comes after every part. The ticket stays open until the transfer ends, so Open() stays true. Busy when the layer's
	// Transfers(n) transfers run already, invalidParameter for a status of 0xF0 or more, and notAvailable for a ticket that is not open or that
	// has a transfer. The command must be Upload().
	ResultStatus Receive(ISink& sink, StatusType status) const {
		static_assert(CommandInfoOf<Commands, Id>().transfer == CommandTransfer::upload,
			"Ticket::Receive needs the command to be declared Upload(): add .Upload() after its Reply");
		if (static_cast<uint8>(status) >= RequestWire::StatusReservedFrom) {
			return ResultStatus::invalidParameter;
		}

		if (ops == nullptr) {
			return ResultStatus::notAvailable;
		}

		const TicketOpsOf<Commands>* setOps = static_cast<const TicketOpsOf<Commands>*>(ops);
		return setOps->receive(layer, index, generation, number, &sink, static_cast<uint8>(status), false, 0);
	}


	// The receipt of an upload of this request, resumed: as Receive, and the receiver starts at base rounded down to a part, the first ASK
	// carrying the resume flag. The application compares Declared() with its own record before it resumes. The base is in bytes.
	ResultStatus ReceiveFrom(ISink& sink, StatusType status, uint32 base) const {
		static_assert(CommandInfoOf<Commands, Id>().transfer == CommandTransfer::upload,
			"Ticket::ReceiveFrom needs the command to be declared Upload(): add .Upload() after its Reply");
		if (static_cast<uint8>(status) >= RequestWire::StatusReservedFrom) {
			return ResultStatus::invalidParameter;
		}

		if (ops == nullptr) {
			return ResultStatus::notAvailable;
		}

		const TicketOpsOf<Commands>* setOps = static_cast<const TicketOpsOf<Commands>*>(ops);
		return setOps->receive(layer, index, generation, number, &sink, static_cast<uint8>(status), true, base);
	}


	// Pauses the upload of this request: the receiver asks for nothing until Resume, and a pause that outlasts the requester's idle limit ends the
	// upload at the requester. Returns ok (also for a second pause), or notFound for a ticket with no running upload. The command must be Upload().
	ResultStatus Pause() const {
		static_assert(CommandInfoOf<Commands, Id>().transfer == CommandTransfer::upload,
			"Ticket::Pause needs the command to be declared Upload(): add .Upload() after its Reply");
		if (ops == nullptr) {
			return ResultStatus::notFound;
		}

		const TicketOpsOf<Commands>* setOps = static_cast<const TicketOpsOf<Commands>*>(ops);
		return setOps->pause(layer, index, generation, number);
	}


	// Resumes a paused upload of this request: the parts that are not held are asked again, and the first ASK carries the resume flag. Returns ok
	// (also for a second resume), or notFound for a ticket with no running upload. The command must be Upload().
	ResultStatus Resume() const {
		static_assert(CommandInfoOf<Commands, Id>().transfer == CommandTransfer::upload,
			"Ticket::Resume needs the command to be declared Upload(): add .Upload() after its Reply");
		if (ops == nullptr) {
			return ResultStatus::notFound;
		}

		const TicketOpsOf<Commands>* setOps = static_cast<const TicketOpsOf<Commands>*>(ops);
		return setOps->resume(layer, index, generation, number);
	}


	// The declared size and part size of the upload of this request. The responder decoded its START tail before the handler runs, so the size
	// is one the transfer can take; it is still the peer's claim, so a sink checks its own bounds. The command must be Upload(). A ticket that is
	// not open has both at 0.
	DeclaredUpload Declared() const {
		static_assert(CommandInfoOf<Commands, Id>().transfer == CommandTransfer::upload,
			"Ticket::Declared needs the command to be declared Upload(): add .Upload() after its Reply");
		DeclaredUpload declared{};
		if (ops == nullptr) {
			return declared;
		}

		const TicketOpsOf<Commands>* setOps = static_cast<const TicketOpsOf<Commands>*>(ops);
		(void)setOps->declared(layer, index, generation, number, declared);
		return declared;
	}


	RequestId RequestNumber() const {
		return RequestId{number};
	}
};

}
