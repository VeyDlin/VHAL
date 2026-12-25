#pragma once
#include <Protocols/Vub/Bytes.h>
#include <Utilities/CompileTime/BuilderFunction.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/CompileTime/TypeList.h>
#include <Protocols/Vub/Requests/Body.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <tuple>
#include <type_traits>
#include <utility>


namespace Vub {


// The reply declarations of a command. Reply<Status>() and Reply<Status, Body>() carry a status in the final; NoReply() carries the
// delivery outcome only (level 2); Fire() carries nothing (level 1). UndeclaredReply is the state with none of them.
template<typename StatusT, typename BodyT>
struct ReplyShape {
};


struct NoReplyShape {
};


struct FireShape {
};


struct UndeclaredReply {
};


// The status of a command with no status in its final.
struct NoStatus {
};


// The body of an event whose description has no Body<T>() call.
struct UndeclaredBody {
};


// The levels of a reply declaration: 0 is not declared, 1 is Fire(), 2 is NoReply(), 3 is Reply<Status>(). A command with Interim() or
// Cancellable() is level 4 (the level is computed by CommandSpec).
template<typename ReplyT>
struct ReplyTraits {
	static constexpr uint8 level = 0;
	using Status = NoStatus;
	using Body = NoBody;
};


template<typename StatusT, typename BodyT>
struct ReplyTraits<ReplyShape<StatusT, BodyT>> {
	static constexpr uint8 level = 3;
	using Status = StatusT;
	using Body = BodyT;
};


template<>
struct ReplyTraits<NoReplyShape> {
	static constexpr uint8 level = 2;
	using Status = NoStatus;
	using Body = NoBody;
};


template<>
struct ReplyTraits<FireShape> {
	static constexpr uint8 level = 1;
	using Status = NoStatus;
	using Body = NoBody;
};


// True for an enum class whose underlying type is uint8: the only type a reply status can have.
template<typename T, bool IsEnum = std::is_enum_v<T>>
struct IsStatusEnum : std::false_type {
};


template<typename T>
struct IsStatusEnum<T, true> : std::bool_constant<std::is_same_v<std::underlying_type_t<T>, uint8>> {
};


// True for an enum class whose underlying type is uint8: the only type a command or event id can have. An unscoped enum converts to its
// underlying type, so it is not one.
template<typename T, bool IsEnum = std::is_enum_v<T>>
struct IsIdEnum : std::false_type {
};


template<typename T>
struct IsIdEnum<T, true> : std::bool_constant<std::is_same_v<std::underlying_type_t<T>, uint8> && !std::is_convertible_v<T, std::underlying_type_t<T>>> {
};


// The data a command carries after its request: none, a download (the responder sends the data, and the requester asks for the parts it
// needs), or an upload (the requester sends the data, and the responder asks for the parts it needs).
enum class CommandTransfer : uint8 {
	none,
	download,
	upload
};


// The options of a command. Each builder call sets one of them; a value that is not set keeps its default.
struct CommandOptions {
	bool interim = false;
	bool cancellable = false;
	bool failWhileDown = false;
	bool broadcastable = false;
	bool gathered = false;
	uint32 replyTimeoutMs = 0;
	uint32 ticketTimeoutMs = 0;
	CommandTransfer transfer = CommandTransfer::none;
};


// The options of an event.
struct EventOptions {
	bool delivered = false;
};


// The information of one command, as the layer reads it at run time. The pointers are to the static views of the bodies.
struct CommandInfo {
	const BodyView* request = nullptr;
	const BodyView* reply = nullptr;
	uint32 replyTimeoutMs = 0;
	uint32 ticketTimeoutMs = 0;
	uint8 id = 0;
	uint8 level = 0;
	bool interim = false;
	bool cancellable = false;
	bool failWhileDown = false;
	bool broadcastable = false;
	bool gathered = false;
	CommandTransfer transfer = CommandTransfer::none;
};


// The information of one event, as the layer reads it at run time.
struct EventInfo {
	const BodyView* body = nullptr;
	uint8 id = 0;
	bool delivered = false;
};


// True when the item has the key Value: the same enum type and the same value. A key of another type is never the same.
template<auto Value, typename ItemT>
constexpr bool SameKey() {
	if constexpr (std::is_same_v<decltype(Value), typename ItemT::KeyType>) {
		return ItemT::key == Value;
	} else {
		return false;
	}
}


// A command in the description. The id is a value of an enum class, and it is the id on the wire. The options are a value, set by the
// builder's calls.
template<auto Id, typename BodyT, typename ReplyT>
struct CommandSpec {
	using KeyType = decltype(Id);
	static constexpr KeyType key = Id;
	static constexpr bool isCommand = true;
	static constexpr uint8 id = static_cast<uint8>(Id);
	static constexpr uint8 level = ReplyTraits<ReplyT>::level;
	using BodyType = BodyT;
	using ReplyType = typename ReplyTraits<ReplyT>::Body;
	using StatusType = typename ReplyTraits<ReplyT>::Status;
	CommandOptions options{};


	constexpr CommandInfo Info() const {
		CommandInfo info;
		info.id = id;
		info.level = level;

		if (level == 3 && (options.interim || options.cancellable || options.transfer != CommandTransfer::none)) {
			info.level = 4;
		}

		info.request = &BodyViewOf<BodyT>;
		info.reply = &BodyViewOf<ReplyType>;
		info.replyTimeoutMs = options.replyTimeoutMs;
		info.ticketTimeoutMs = options.ticketTimeoutMs;
		info.interim = options.interim;
		// A command with a transfer is cancellable: its transfer ends with a cancel, as a request does.
		info.cancellable = options.cancellable || options.transfer != CommandTransfer::none;
		info.failWhileDown = options.failWhileDown;
		info.broadcastable = options.broadcastable;
		info.gathered = options.gathered;
		info.transfer = options.transfer;
		return info;
	}
};


// An event in the description. The id is a value of an enum class, and it is the id on the wire.
template<auto Id, typename BodyT>
struct EventSpec {
	using KeyType = decltype(Id);
	static constexpr KeyType key = Id;
	static constexpr bool isCommand = false;
	static constexpr uint8 id = static_cast<uint8>(Id);
	using BodyType = BodyT;
	EventOptions options{};


	constexpr EventInfo Info() const {
		EventInfo info;
		info.id = id;
		info.body = &BodyViewOf<BodyT>;
		info.delivered = options.delivered;
		return info;
	}
};


// The closed items of a description, in order. A chain is a value: each item is a type, and the options are its value members.
struct ChainEnd {
};


template<typename PrevT, typename ItemT>
struct ChainNode {
	using Last = ItemT;
	PrevT prev{};
	ItemT item{};
};


// The types of the items of a chain, in order, as a tuple of types.
template<typename ChainT>
struct ChainItems {
	using Type = std::tuple<>;
};


template<typename Tuple, typename ItemT>
struct AppendItemType;


template<typename... Items, typename ItemT>
struct AppendItemType<std::tuple<Items...>, ItemT> {
	using Type = std::tuple<Items..., ItemT>;
};


template<typename PrevT, typename ItemT>
struct ChainItems<ChainNode<PrevT, ItemT>> {
	using Type = typename AppendItemType<typename ChainItems<PrevT>::Type, ItemT>::Type;
};


template<typename ChainT, auto Id, typename BodyT, typename ReplyT>
struct OpenCommand;


template<typename ChainT, auto Id, typename BodyT>
struct OpenEvent;


// The builder between two items: the closed items so far, and nothing open. Commands() gives one with no items.
template<typename ChainT>
struct CommandsBuilder {
	ChainT chain{};


	template<auto Id>
	constexpr OpenCommand<ChainT, Id, NoBody, UndeclaredReply> Command() const {
		static_assert(IsIdEnum<decltype(Id)>::value, "a command id is a value of an enum class with a uint8 underlying type");
		static_assert(static_cast<uint8>(Id) < 0xF0, "a command id is 0xF0 or more: the ids 0xF0 to 0xFF are reserved for the layer");
		return {chain, CommandOptions{}};
	}


	template<auto Id>
	constexpr OpenEvent<ChainT, Id, UndeclaredBody> Event() const {
		static_assert(IsIdEnum<decltype(Id)>::value, "an event id is a value of an enum class with a uint8 underlying type");
		static_assert(static_cast<uint8>(Id) < 0xF0, "an event id is 0xF0 or more: the ids 0xF0 to 0xFF are reserved for the layer");
		return {chain, EventOptions{}};
	}


	constexpr CommandsBuilder Close() const {
		return *this;
	}
};


// A command being declared: its id, request body and reply are set; the options follow. The next Command(), Event() or the end of the
// description closes it.
template<typename ChainT, auto Id, typename BodyT, typename ReplyT>
struct OpenCommand {
	ChainT chain{};
	CommandOptions options{};


	template<typename NewBodyT>
	constexpr OpenCommand<ChainT, Id, NewBodyT, ReplyT> Request() const {
		static_assert(HasBodyOf<NewBodyT>, "a request body type has no BodyOf: give the type a BodyOf specialization with Layout()");
		return {chain, options};
	}


	template<typename StatusT, typename ReplyBodyT = NoBody>
	constexpr OpenCommand<ChainT, Id, BodyT, ReplyShape<StatusT, ReplyBodyT>> Reply() const {
		static_assert(IsStatusEnum<StatusT>::value, "a reply status is an enum class with a uint8 underlying type");
		static_assert(HasBodyOf<ReplyBodyT>, "a reply body type has no BodyOf: give the type a BodyOf specialization with Layout()");
		static_assert(ReplyTraits<ReplyT>::level == 0, "a command has one reply declaration: Reply, NoReply or Fire");
		return {chain, options};
	}


	constexpr OpenCommand<ChainT, Id, BodyT, NoReplyShape> NoReply() const {
		static_assert(ReplyTraits<ReplyT>::level == 0, "a command has one reply declaration: Reply, NoReply or Fire");
		return {chain, options};
	}


	constexpr OpenCommand<ChainT, Id, BodyT, FireShape> Fire() const {
		static_assert(ReplyTraits<ReplyT>::level == 0, "a command has one reply declaration: Reply, NoReply or Fire");
		return {chain, options};
	}


	constexpr OpenCommand Interim() const {
		static_assert(ReplyTraits<ReplyT>::level == 3, "Interim() needs a Reply<Status>() earlier in the chain: interim replies carry a status");
		OpenCommand next = *this;
		next.options.interim = true;
		return next;
	}


	constexpr OpenCommand Cancellable() const {
		static_assert(ReplyTraits<ReplyT>::level == 3, "Cancellable() is for a command with a Reply<Status>() earlier in the chain");
		OpenCommand next = *this;
		next.options.cancellable = true;
		return next;
	}


	// The deadlines are kept in microseconds and compared as a signed 32-bit difference, so a timeout is at most 2147483 ms.
	constexpr OpenCommand ReplyTimeoutMs(uint32 ms) const {
		Require<"VUB: ReplyTimeoutMs must be above 0">(ms > 0);
		Require<"VUB: ReplyTimeoutMs must be at most 2147483 (the deadlines are signed 32-bit microsecond counts)">(ms <= MaxTimeoutMs);
		OpenCommand next = *this;
		next.options.replyTimeoutMs = ms;
		return next;
	}


	// The same limit as ReplyTimeoutMs.
	constexpr OpenCommand TicketTimeoutMs(uint32 ms) const {
		Require<"VUB: TicketTimeoutMs must be above 0">(ms > 0);
		Require<"VUB: TicketTimeoutMs must be at most 2147483 (the deadlines are signed 32-bit microsecond counts)">(ms <= MaxTimeoutMs);
		OpenCommand next = *this;
		next.options.ticketTimeoutMs = ms;
		return next;
	}


	constexpr OpenCommand FailWhileDown() const {
		OpenCommand next = *this;
		next.options.failWhileDown = true;
		return next;
	}


	// The command may be sent to a broadcast or a mask target. A command with a reply is Gathered(): its final comes from each answering
	// node, and no single reply can be matched to the request. A command without a reply is sent with Fire, since a broadcast carries no
	// delivery acknowledgement.
	constexpr OpenCommand Broadcastable() const {
		OpenCommand next = *this;
		next.options.broadcastable = true;
		return next;
	}


	// The command with a reply answers a broadcast with one final per node; its requester slot gathers the finals until its deadline, and
	// the handler runs once per final and once more at the deadline.
	constexpr OpenCommand Gathered() const {
		static_assert(ReplyTraits<ReplyT>::level == 3, "Gathered() is for a command with a Reply<Status>()");
		OpenCommand next = *this;
		next.options.gathered = true;
		return next;
	}


	// The responder sends the data of the request: the ticket's Send starts the transfer, and the final carries the status once the
	// receiver has every part. The command is cancellable, and its reply has no body. The layer needs Transfers(n) with n of at least 1.
	constexpr OpenCommand Download() const {
		static_assert(ReplyTraits<ReplyT>::level == 3, "Download() is for a command with a Reply<Status>(): the transfer's final carries the status");
		static_assert(std::is_same_v<typename ReplyTraits<ReplyT>::Body, NoBody>,
			"Download() takes a Reply<Status>() with no body: the final of a transfer has no body");
		Require<"VUB: a command has one transfer: Download() and Upload() do not go together">(options.transfer == CommandTransfer::none);
		OpenCommand next = *this;
		next.options.transfer = CommandTransfer::download;
		return next;
	}


	// The requester sends the data of the request: the responder asks for the parts, and the requester answers with its END. The reply rules
	// are those of Download(). The layer needs Transfers(n) with n of at least 1.
	constexpr OpenCommand Upload() const {
		static_assert(ReplyTraits<ReplyT>::level == 3, "Upload() is for a command with a Reply<Status>(): the transfer's final carries the status");
		static_assert(std::is_same_v<typename ReplyTraits<ReplyT>::Body, NoBody>,
			"Upload() takes a Reply<Status>() with no body: the final of a transfer has no body");
		Require<"VUB: a command has one transfer: Download() and Upload() do not go together">(options.transfer == CommandTransfer::none);
		OpenCommand next = *this;
		next.options.transfer = CommandTransfer::upload;
		return next;
	}


	constexpr CommandsBuilder<ChainNode<ChainT, CommandSpec<Id, BodyT, ReplyT>>> Close() const {
		static_assert(ReplyTraits<ReplyT>::level != 0, "a command needs Reply<Status>(), NoReply() or Fire() after its Request()");
		using Item = CommandSpec<Id, BodyT, ReplyT>;
		using Node = ChainNode<ChainT, Item>;
		return CommandsBuilder<Node>{Node{chain, Item{options}}};
	}


	template<auto NextId>
	constexpr auto Command() const {
		return Close().template Command<NextId>();
	}


	template<auto NextId>
	constexpr auto Event() const {
		return Close().template Event<NextId>();
	}
};


// An event being declared. Body<T>() gives its body, Delivered() its delivery.
template<typename ChainT, auto Id, typename BodyT>
struct OpenEvent {
	ChainT chain{};
	EventOptions options{};


	template<typename NewBodyT>
	constexpr OpenEvent<ChainT, Id, NewBodyT> Body() const {
		static_assert(HasBodyOf<NewBodyT>, "an event body type has no BodyOf: give the type a BodyOf specialization with Layout()");
		return {chain, options};
	}


	constexpr OpenEvent Delivered() const {
		OpenEvent next = *this;
		next.options.delivered = true;
		return next;
	}


	constexpr CommandsBuilder<ChainNode<ChainT, EventSpec<Id, BodyT>>> Close() const {
		static_assert(!std::is_same_v<BodyT, UndeclaredBody>, "an event has no Body<T>(): declare Body<Vub::NoBody>() for an event with no body");
		using Item = EventSpec<Id, BodyT>;
		using Node = ChainNode<ChainT, Item>;
		return CommandsBuilder<Node>{Node{chain, Item{options}}};
	}


	template<auto NextId>
	constexpr auto Command() const {
		return Close().template Command<NextId>();
	}


	template<auto NextId>
	constexpr auto Event() const {
		return Close().template Event<NextId>();
	}
};


// The start of a description: no commands and no events.
consteval CommandsBuilder<ChainEnd> Commands() {
	return {};
}


// The number of commands, and of events, in a chain.
template<typename ChainT>
constexpr std::size_t CountCommandItems(const ChainT& chain) {
	if constexpr (std::is_same_v<ChainT, ChainEnd>) {
		return 0;
	} else {
		using ItemT = typename ChainT::Last;
		return CountCommandItems(chain.prev) + (ItemT::isCommand ? 1 : 0);
	}
}


template<typename ChainT>
constexpr std::size_t CountEventItems(const ChainT& chain) {
	if constexpr (std::is_same_v<ChainT, ChainEnd>) {
		return 0;
	} else {
		using ItemT = typename ChainT::Last;
		return CountEventItems(chain.prev) + (ItemT::isCommand ? 0 : 1);
	}
}


// Writes the command infos of a chain into table, in declaration order.
template<typename ChainT, std::size_t Count>
constexpr void FillCommands(const ChainT& chain, std::array<CommandInfo, Count>& table, std::size_t& index) {
	if constexpr (!std::is_same_v<ChainT, ChainEnd>) {
		FillCommands(chain.prev, table, index);

		if constexpr (ChainT::Last::isCommand) {
			table[index] = chain.item.Info();
			index++;
		}
	}
}


template<typename ChainT, std::size_t Count>
constexpr void FillEvents(const ChainT& chain, std::array<EventInfo, Count>& table, std::size_t& index) {
	if constexpr (!std::is_same_v<ChainT, ChainEnd>) {
		FillEvents(chain.prev, table, index);

		if constexpr (!ChainT::Last::isCommand) {
			table[index] = chain.item.Info();
			index++;
		}
	}
}


template<std::size_t Count, typename ChainT>
constexpr std::array<CommandInfo, Count> BuildCommandTable(const ChainT& chain) {
	std::array<CommandInfo, Count> table{};
	std::size_t index = 0;
	FillCommands(chain, table, index);
	return table;
}


template<std::size_t Count, typename ChainT>
constexpr std::array<EventInfo, Count> BuildEventTable(const ChainT& chain) {
	std::array<EventInfo, Count> table{};
	std::size_t index = 0;
	FillEvents(chain, table, index);
	return table;
}


// True when every command that may be broadcast and has a reply is Gathered(): the finals of a broadcast come from several nodes, so one
// final per answer is the only match.
template<std::size_t Count>
constexpr bool BroadcastsAreGathered(const std::array<CommandInfo, Count>& table) {
	for (const CommandInfo& info : table) {
		if (info.broadcastable && info.level >= 3 && !info.gathered) {
			return false;
		}
	}

	return true;
}


// True when no two entries of an id table have the same id.
template<typename InfoT, std::size_t Count>
constexpr bool NoDuplicateIds(const std::array<InfoT, Count>& table) {
	for (std::size_t first = 0; first < Count; first++) {
		for (std::size_t second = first + 1; second < Count; second++) {
			if (table[first].id == table[second].id) {
				return false;
			}
		}
	}

	return true;
}


template<std::size_t Count>
constexpr std::size_t LargestRequestOf(const std::array<CommandInfo, Count>& table) {
	std::size_t largest = 0;

	for (const CommandInfo& info : table) {
		if (info.request->maxSize > largest) {
			largest = info.request->maxSize;
		}
	}

	return largest;
}


template<std::size_t Count>
constexpr std::size_t LargestReplyOf(const std::array<CommandInfo, Count>& table) {
	std::size_t largest = 0;

	for (const CommandInfo& info : table) {
		if (info.reply->maxSize > largest) {
			largest = info.reply->maxSize;
		}
	}

	return largest;
}


template<std::size_t Count>
constexpr std::size_t LargestEventOf(const std::array<EventInfo, Count>& table) {
	std::size_t largest = 0;

	for (const EventInfo& info : table) {
		if (info.body->maxSize > largest) {
			largest = info.body->maxSize;
		}
	}

	return largest;
}


// True when a command of the table has the flag set. The flag is a member of CommandInfo.
template<std::size_t Count>
constexpr bool AnyCommandFlag(const std::array<CommandInfo, Count>& table, bool CommandInfo::* flag) {
	for (const CommandInfo& info : table) {
		if (info.*flag) {
			return true;
		}
	}

	return false;
}


// True when a command of the table carries the transfer kind.
template<std::size_t Count>
constexpr bool AnyCommandTransfer(const std::array<CommandInfo, Count>& table, CommandTransfer kind) {
	for (const CommandInfo& info : table) {
		if (info.transfer == kind) {
			return true;
		}
	}

	return false;
}


// True when a command of the table has the level, or a higher one when atLeast is set.
template<std::size_t Count>
constexpr bool AnyCommandLevel(const std::array<CommandInfo, Count>& table, uint8 level, bool atLeast) {
	for (const CommandInfo& info : table) {
		if (info.level == level || (atLeast && info.level > level)) {
			return true;
		}
	}

	return false;
}


// The predicate of TypeList searches for the item with the key Value and the kind WantCommand (a command or an event).
template<auto Value, bool WantCommand>
struct KeyOfKind {
	template<typename ItemT>
	static constexpr bool Holds() {
		return SameKey<Value, ItemT>() && ItemT::isCommand == WantCommand;
	}
};


// True when an item of the tuple has the key Value and the other kind: an event when WantCommand is set, a command when it is not.
template<auto Value, typename Tuple, bool WantCommand, std::size_t... Index>
consteval bool HasOtherKindKey(std::index_sequence<Index...>) {
	return (false || ... || (SameKey<Value, std::tuple_element_t<Index, Tuple>>() && std::tuple_element_t<Index, Tuple>::isCommand != WantCommand));
}


// The item of a tuple with the key Value and the kind WantCommand. Each error names its case: an event where a command is wanted, a
// command where an event is wanted, and a key that no item of the wanted kind has.
template<auto Value, typename Tuple, bool WantCommand>
struct ItemByKey {
	static constexpr std::size_t size = std::tuple_size_v<Tuple>;
	static constexpr std::size_t index = TypeList::IndexWhere<Tuple>(KeyOfKind<Value, WantCommand>{});
	static constexpr bool found = index < size;
	static constexpr bool otherKind = HasOtherKindKey<Value, Tuple, WantCommand>(std::make_index_sequence<size>());
	static_assert(IsIdEnum<decltype(Value)>::value, "a command or event id is a value of an enum class with a uint8 underlying type");
	static_assert(found || !(otherKind && WantCommand), "an event has this id where a command is expected");
	static_assert(found || !(otherKind && !WantCommand), "a command has this id where an event is expected");
	static_assert(found || otherKind || !WantCommand, "no command of the set has this id");
	static_assert(found || otherKind || WantCommand, "no event of the set has this id");
	using Type = std::tuple_element_t<(found ? index : 0), Tuple>;
};


// The set of commands and events described by a builder chain. The argument is a builder lambda, as for CommandSet in CommandLine.
template<auto Make> requires BuilderFunction<Make>
class CommandSet {
public:
	static constexpr auto built = Make().Close();
	using Items = typename ChainItems<decltype(built.chain)>::Type;
	static constexpr std::size_t commandCount = CountCommandItems(built.chain);
	static constexpr std::size_t eventCount = CountEventItems(built.chain);
	static constexpr std::array<CommandInfo, commandCount> commandTable = BuildCommandTable<commandCount>(built.chain);
	static constexpr std::array<EventInfo, eventCount> eventTable = BuildEventTable<eventCount>(built.chain);
	static constexpr std::size_t largestRequest = LargestRequestOf(commandTable);
	static constexpr std::size_t largestReply = LargestReplyOf(commandTable);
	static constexpr std::size_t largestEvent = LargestEventOf(eventTable);
	static constexpr bool hasInterim = AnyCommandFlag(commandTable, &CommandInfo::interim);
	static constexpr bool hasFailWhileDown = AnyCommandFlag(commandTable, &CommandInfo::failWhileDown);
	static constexpr bool hasFire = AnyCommandLevel(commandTable, 1, false);
	static constexpr bool hasDownload = AnyCommandTransfer(commandTable, CommandTransfer::download);
	static constexpr bool hasUpload = AnyCommandTransfer(commandTable, CommandTransfer::upload);
	static constexpr bool hasTransfers = hasDownload || hasUpload;
	static constexpr bool hasReplyCommand = AnyCommandLevel(commandTable, 3, true);

	static_assert(commandCount <= 240, "more than 240 commands: the command ids are one byte and 0xF0 to 0xFF are reserved");
	static_assert(eventCount <= 240, "more than 240 events: the event ids are one byte and 0xF0 to 0xFF are reserved");
	// Past 240 entries the ids cannot all differ, so the duplicate check is made only when the count is within the limit: a set over
	// the limit fails for its count alone.
	static_assert(commandCount > 240 || NoDuplicateIds(commandTable), "two commands have the same id value");
	static_assert(eventCount > 240 || NoDuplicateIds(eventTable), "two events have the same id value");
	static_assert(BroadcastsAreGathered(commandTable),
		"VUB: a broadcast command with a reply is Gathered(): one delivered final per node cannot be matched");


	// The info of the command with this id, or nullptr when the set has none.
	static constexpr const CommandInfo* CommandById(uint8 id) {
		for (const CommandInfo& info : commandTable) {
			if (info.id == id) {
				return &info;
			}
		}

		return nullptr;
	}


	// The info of the event with this id, or nullptr when the set has none.
	static constexpr const EventInfo* EventById(uint8 id) {
		for (const EventInfo& info : eventTable) {
			if (info.id == id) {
				return &info;
			}
		}

		return nullptr;
	}
};


// The description of the command with the id Id (a value of an enum class with a uint8 underlying type) in the set Set: BodyType,
// StatusType, ReplyType, and the id. Its flags and timeouts are in CommandInfoOf<Set, Id>().
template<typename Set, auto Id>
using CommandOf = typename ItemByKey<Id, typename Set::Items, true>::Type;


// The description of the event with the id Id in the set Set: BodyType and the id.
template<typename Set, auto Id>
using EventOf = typename ItemByKey<Id, typename Set::Items, false>::Type;


// The info (flags and timeouts included) of the command with the id Id.
template<typename Set, auto Id>
constexpr CommandInfo CommandInfoOf() {
	return *Set::CommandById(CommandOf<Set, Id>::id);
}


// The info (delivery included) of the event with the id Id.
template<typename Set, auto Id>
constexpr EventInfo EventInfoOf() {
	return *Set::EventById(EventOf<Set, Id>::id);
}


}
