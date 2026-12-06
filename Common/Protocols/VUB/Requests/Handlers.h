#pragma once
#include <Protocols/VUB/Requests/Body.h>
#include <Protocols/VUB/Requests/Commands.h>
#include <Utilities/CompileTime/TypeList.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <tuple>
#include <type_traits>
#include <utility>


namespace VUB {


// The ticket of a request is the layer's class. It is declared here only, so that the signature checks can name it: a ticket handler
// takes VUB::Ticket<Commands, Id> by value, and the layer defines the class.
template<typename Commands, auto Id>
class Ticket;


// The final of a request on the requester side: the result of the request, and, for a reply, the status and the body. result is ok
// for a reply that arrived; any other value is a local or a refusal outcome. from is the peer that answered the request: 0 for a chain
// without an address block, the peer's index on an addressed chain, and 255 when no node answered (a deadline, an outcome, or the closing
// call of a gathered request). Its default is the peer of a chain without an address block; an addressed chain sets it on every final.
template<typename StatusT, typename BodyT>
struct Final {
	ResultStatus result = ResultStatus::ok;
	StatusT status{};
	BodyT body{};
	uint8 from = 0;
	// dataChangedFinal: the error final of the code CodeDataChanged, which says the data the transfer carries changed (see DataChanged).
	bool dataChangedFinal = false;


	// The peer that answered: see from.
	uint8 From() const {
		return from;
	}


	// True for the error final that a transfer ends with when its data changed: the source's tag, or the size and tag of a resumed START, do
	// not match. The result is invalidData then. Every other final, an ok one included, is false.
	bool DataChanged() const {
		return dataChangedFinal;
	}
};


// An interim reply on the requester side: the status the responder sent, and result notSupported for a refused cancel.
template<typename StatusT>
struct Progress {
	ResultStatus result = ResultStatus::ok;
	StatusT status{};
};


// The kinds of handler in a table.
enum class HandlerKind : uint8 {
	on,
	onCancel,
	onEvent
};


// A ticket handler of a command with a reply: void(Ticket, const Body&), or void(Ticket) when the command has no request body. The key
// is the command's id: a value of an enum class with a uint8 underlying type.
template<auto Id, auto Fn>
struct On {
	using KeyType = decltype(Id);
	static constexpr KeyType key = Id;
	static constexpr HandlerKind kind = HandlerKind::on;
	static constexpr decltype(Fn) fn = Fn;
};


// The cancel handler of a cancellable command: void(Ticket).
template<auto Id, auto Fn>
struct OnCancel {
	using KeyType = decltype(Id);
	static constexpr KeyType key = Id;
	static constexpr HandlerKind kind = HandlerKind::onCancel;
	static constexpr decltype(Fn) fn = Fn;
};


// The handler of an event: void(const Body&), or void() when the event has no body.
template<auto Id, auto Fn>
struct OnEvent {
	using KeyType = decltype(Id);
	static constexpr KeyType key = Id;
	static constexpr HandlerKind kind = HandlerKind::onEvent;
	static constexpr decltype(Fn) fn = Fn;
};


// The handlers of a device or a PC, in a list. The function pointer of each entry is the entry's template argument: the static type
// of the entry carries it.
template<typename... Entry>
struct Handlers {
	using List = std::tuple<Entry...>;
};


// The predicate of TypeList searches for the handler of Kind for the id Id.
template<HandlerKind Kind, auto Id>
struct KindAndId {
	template<typename EntryT>
	static constexpr bool Holds() {
		return EntryT::kind == Kind && SameKey<Id, EntryT>();
	}
};


// Whether the handler list of HandlerSet has a handler of Kind for the id Id.
template<typename HandlerSet, HandlerKind Kind, auto Id>
consteval bool HasHandler() {
	using Tuple = typename HandlerSet::List;
	return TypeList::IndexWhere<Tuple>(KindAndId<Kind, Id>{}) < std::tuple_size_v<Tuple>;
}


// The entry of the handler of Kind for the id Id. The entry's Fn is the handler.
template<typename HandlerSet, HandlerKind Kind, auto Id>
struct HandlerEntryOf {
	using Tuple = typename HandlerSet::List;
	static constexpr std::size_t index = TypeList::IndexWhere<Tuple>(KindAndId<Kind, Id>{});
	static_assert(index < std::tuple_size_v<Tuple>, "the handler list has no handler of this kind for this id");
	using Type = std::tuple_element_t<(index < std::tuple_size_v<Tuple> ? index : 0), Tuple>;
};


// The check of one handler of a list, for the command set Set. Each check is a static_assert with its message.
template<typename Set, typename EntryT>
struct CheckEntry;


template<typename Set, auto Id, auto Fn>
constexpr bool CheckOn() {
	using CommandT = CommandOf<Set, Id>;
	using BodyT = typename CommandT::BodyType;
	using TicketT = Ticket<Set, Id>;

	if constexpr (CommandT::level >= 3) {
		static_assert(CommandInfoOf<Set, Id>().ticketTimeoutMs > 0, "an On handler of a command with a reply takes a ticket: the command needs TicketTimeoutMs");

		if constexpr (std::is_same_v<BodyT, NoBody>) {
			static_assert(std::is_same_v<decltype(Fn), void (*)(TicketT)>, "an On handler of a command with a reply and no request body is void(Ticket)");
		} else {
			static_assert(std::is_same_v<decltype(Fn), void (*)(TicketT, const BodyT&)>, "an On handler of a command with a reply is void(Ticket, const Body&)");
		}
	} else {
		if constexpr (std::is_same_v<BodyT, NoBody>) {
			static_assert(std::is_same_v<decltype(Fn), void (*)()>, "an On handler of a NoReply or Fire command with no request body is void()");
		} else {
			static_assert(std::is_same_v<decltype(Fn), void (*)(const BodyT&)>, "an On handler of a NoReply or Fire command takes the body only: void(const Body&)");
		}
	}

	return true;
}


template<typename Set, auto Id, auto Fn>
constexpr bool CheckOnCancel() {
	using TicketT = Ticket<Set, Id>;
	static_assert(CommandInfoOf<Set, Id>().cancellable, "an OnCancel handler names a command that is not Cancellable()");
	static_assert(std::is_same_v<decltype(Fn), void (*)(TicketT)>, "an OnCancel handler is void(Ticket)");
	return true;
}


template<typename Set, auto Id, auto Fn>
constexpr bool CheckOnEvent() {
	using BodyT = typename EventOf<Set, Id>::BodyType;

	if constexpr (std::is_same_v<BodyT, NoBody>) {
		static_assert(std::is_same_v<decltype(Fn), void (*)()>, "an OnEvent handler of an event with no body is void()");
	} else {
		static_assert(std::is_same_v<decltype(Fn), void (*)(const BodyT&)>, "an OnEvent handler is void(const Body&)");
	}

	return true;
}


template<typename Set, auto Id, auto Fn>
struct CheckEntry<Set, On<Id, Fn>> {
	static constexpr bool passed = CheckOn<Set, Id, Fn>();
};


template<typename Set, auto Id, auto Fn>
struct CheckEntry<Set, OnCancel<Id, Fn>> {
	static constexpr bool passed = CheckOnCancel<Set, Id, Fn>();
};


template<typename Set, auto Id, auto Fn>
struct CheckEntry<Set, OnEvent<Id, Fn>> {
	static constexpr bool passed = CheckOnEvent<Set, Id, Fn>();
};


template<typename Set, typename... Entry>
constexpr bool CheckEntries(std::tuple<Entry...>) {
	return (CheckEntry<Set, Entry>::passed && ...);
}


// True when the two handler types have one kind and one key.
template<typename FirstT, typename SecondT>
consteval bool SameHandlerKey() {
	return FirstT::kind == SecondT::kind && SameKey<FirstT::key, SecondT>();
}


// True when a handler of the pack has the kind and key of the first one.
template<typename FirstT, typename... Rest>
consteval bool AnySameHandlerKey() {
	if constexpr (sizeof...(Rest) == 0) {
		return false;
	} else {
		return (SameHandlerKey<FirstT, Rest>() || ...) || AnySameHandlerKey<Rest...>();
	}
}


// True when no two entries of the list have the same kind and key.
template<typename... Entry>
constexpr bool NoDuplicateHandlers(std::tuple<Entry...>) {
	if constexpr (sizeof...(Entry) == 0) {
		return true;
	} else {
		return !AnySameHandlerKey<Entry...>();
	}
}


// The checks of a handler list against a command set: every id is a command or event of the set, each handler has the signature of its
// kind, and no two handlers of one kind name the same command or event. The layer calls this with its set and its handlers; it is a
// constant expression, so a failed check is a static_assert with its message, at the call.
template<typename Set, typename HandlerSet>
constexpr bool CheckHandlers() {
	using Tuple = typename HandlerSet::List;
	static_assert(NoDuplicateHandlers(Tuple{}), "two handlers of one kind name the same command or event");
	return CheckEntries<Set>(Tuple{});
}


// The checks of a requester's final handler for a Send of the id Id: void (*)(const Final<Status, Body>&) for a command with a reply, and
// void (*)(ResultStatus) for a NoReply command. A Fire command has no final.
template<typename Set, auto Id, auto Fn>
constexpr bool CheckFinal() {
	using CommandT = CommandOf<Set, Id>;

	if constexpr (CommandT::level == 1) {
		static_assert(AlwaysFalse<Set>, "a Fire command has no final: Fire() is sent without a reply");
	} else if constexpr (CommandT::level == 2) {
		static_assert(std::is_same_v<decltype(Fn), void (*)(ResultStatus)>, "the final of a NoReply command is void(ResultStatus)");
	} else {
		using FinalT = Final<typename CommandT::StatusType, typename CommandT::ReplyType>;
		static_assert(std::is_same_v<decltype(Fn), void (*)(const FinalT&)>, "the final of a command with a reply is void(const Final<Status, Reply>&)");
	}

	return true;
}


// The checks of a requester's interim handler: void (*)(const Progress<Status>&), for a command with Interim() or Cancellable().
template<typename Set, auto Id, auto Fn>
constexpr bool CheckProgress() {
	using CommandT = CommandOf<Set, Id>;
	static_assert(CommandInfoOf<Set, Id>().interim || CommandInfoOf<Set, Id>().cancellable, "an interim handler names a command that is not Interim() or Cancellable()");
	static_assert(std::is_same_v<decltype(Fn), void (*)(const Progress<typename CommandT::StatusType>&)>, "an interim handler is void(const Progress<Status>&)");
	return true;
}


}
