#pragma once
#include <Drivers/Interface/VUB/Address/Values.h>
#include <Drivers/Interface/VUB/Requests/Commands.h>
#include <Drivers/Interface/VUB/Requests/Ticket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>


namespace VUB {


// False for every value, so a static_assert that depends on a template argument fires only when the template is instantiated.
template<auto Value>
inline constexpr bool dependentFalse = false;


// The requests of a chain with an address block. The stack gives this in place of the layer's handle, with the block the chain was built
// with. A send names its destination as a Target: the block's IndexOf turns the target into the peer index, and the layer's handle gets the
// index. A target that names no entry (notFound: a node that was removed, or one never added) is refused, and the layer is not called.
// A send, a fire or a cancel without a target is refused at compile time: a chain with an address block has no default peer.
template<typename Handle, typename Block>
class AddressedRequests {
public:
	using CommandSet = typename Handle::CommandSet;


private:
	Handle handle;
	const Block* block;


public:
	AddressedRequests(Handle layerHandle, const Block& addressBlock) : handle(layerHandle), block(&addressBlock) {
	}


	// A request of a command with a reply, sent to the target's peer. The same rules as the layer's Send apply to the outcome. A target of
	// the all-ones address is the broadcast: the command is Broadcastable(), and with a reply Gathered().
	template<auto Id, auto OnFinal, auto OnInterim = nullptr>
	Result<RequestId> Send(const Target<Block::addressBytes>& target, const typename CommandOf<CommandSet, Id>::BodyType& body) const {
		if (IsEveryone(target)) {
			if constexpr (CommandInfoOf<CommandSet, Id>().broadcastable) {
				return handle.template SendEveryone<Id, OnFinal, OnInterim>(body);
			} else {
				return ResultStatus::notSupported;
			}
		}

		Result<uint8> peer = block->IndexOf(target);
		if (peer.IsErr()) {
			return peer.Error();
		}

		return handle.template Send<Id, OnFinal, OnInterim>(peer.Value(), body);
	}


	// A send with no target: a compile error, so no request goes to a peer that was not named.
	template<auto Id, auto OnFinal, auto OnInterim = nullptr>
	Result<RequestId> Send(const typename CommandOf<CommandSet, Id>::BodyType&) const {
		static_assert(dependentFalse<Id>, "VUB: a chain with an address block sends to a target: Send(target, body)");
		return ResultStatus::notSupported;
	}


	// A request of a command with no reply, sent to the target's peer. It has no outcome. A target of the all-ones address is the
	// broadcast: the command is Broadcastable(), and a command with no reply is sent this way, not with Send.
	template<auto Id>
	ResultStatus Fire(const Target<Block::addressBytes>& target, const typename CommandOf<CommandSet, Id>::BodyType& body) const {
		if (IsEveryone(target)) {
			if constexpr (CommandInfoOf<CommandSet, Id>().broadcastable) {
				return handle.template FireEveryone<Id>(body);
			} else {
				return ResultStatus::notSupported;
			}
		}

		Result<uint8> peer = block->IndexOf(target);
		if (peer.IsErr()) {
			return peer.Error();
		}

		return handle.template Fire<Id>(peer.Value(), body);
	}


	// A fire with no target: a compile error.
	template<auto Id>
	ResultStatus Fire(const typename CommandOf<CommandSet, Id>::BodyType&) const {
		static_assert(dependentFalse<Id>, "VUB: a chain with an address block fires to a target: Fire(target, body)");
		return ResultStatus::notSupported;
	}


	// The cancel of an open request of the target's peer. notFound when the target names no entry.
	template<auto Id>
	ResultStatus Cancel(const Target<Block::addressBytes>& target, RequestId id) const {
		Result<uint8> peer = block->IndexOf(target);
		if (peer.IsErr()) {
			return peer.Error();
		}

		return handle.template Cancel<Id>(peer.Value(), id);
	}


	// A ping to the target's peer: the handler gets the result and the round trip. notFound when the target names no entry.
	template<auto Handler>
	ResultStatus Ping(const Target<Block::addressBytes>& target, uint16 padding = 0) const {
		Result<uint8> peer = block->IndexOf(target);
		if (peer.IsErr()) {
			return peer.Error();
		}

		return handle.template Ping<Handler>(peer.Value(), padding);
	}


	// A health request to the target's peer: the handler gets the peer's report. notFound when the target names no entry.
	template<auto Handler>
	ResultStatus Health(const Target<Block::addressBytes>& target) const {
		Result<uint8> peer = block->IndexOf(target);
		if (peer.IsErr()) {
			return peer.Error();
		}

		return handle.template Health<Handler>(peer.Value());
	}


	// A cancel with no target: a compile error.
	template<auto Id>
	ResultStatus Cancel(RequestId) const {
		static_assert(dependentFalse<Id>, "VUB: a chain with an address block cancels for a target: Cancel(target, id)");
		return ResultStatus::notSupported;
	}
};


}
