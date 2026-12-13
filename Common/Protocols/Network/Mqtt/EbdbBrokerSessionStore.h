#pragma once
// The session store of the MQTT broker on an EBDB tree (BrokerSessionStore.h, MQTT 3.1.1 sections 3.1.2.4, 3.2.2.2, 4.3.3, 4.4 and 4.6). It is the
// broker's counterpart of EbdbSessionStore.h, which is the client's: the sessions of the Clean Session 0 clients, with their subscriptions, their held
// QoS 2 identifiers and their messages, are kept in an EBDB tree (Utilities/Database/EBDB/Database.h), so that a session resumes after a reboot. This
// header includes EBDB, and the MQTT headers do not include this header. So only a program that names the store in SessionStore<...>() compiles EBDB.
//
// How it works. The store holds a MemoryBrokerSessionStore with the same capacities, by composition, and serves every read from it, so the rules of
// BrokerSessionStore.h hold for the RAM mirror. Every change is also written to EBDB in one batch before the call returns. The handles are the mirror's:
// a session is keyed on the tree by its Client Identifier, and Load() gives the sessions new handles, which the broker never kept across a reboot
// (BrokerSessionStore.h, rule 9). The store keeps every session, so keepsSession is true.
//
// Construction and Load. The constructor takes the database, the name of the tree and a cursor workspace of Database::CursorWorkspaceBytes() bytes,
// which must outlive the store (only Load uses it). The application calls Load() before the broker starts. Load reads the tree into the RAM mirror: the
// sessions, their subscriptions, their held identifiers and their messages in their order. The store is empty before a Load that succeeds, and a change
// before it returns noInit (or sets the persistence status to noInit), so the store never writes over a tree that it has not read. A broker takes the
// store by value (Broker.h, the constructor with a store), so the application builds the store, calls Load(), and then passes std::move(store) to the
// broker. The store needs a Database&, so it cannot be default-constructed.
//
// The layout of format version 1 (one tree; the keys are bytes; integers are big-endian). A key starts with its type, then the length of the Client
// Identifier (1 byte), then the identifier:
//   key 0x00                          the format version, 1 byte, which is 1. It is written in the batch that creates the tree.
//   key 0x01 + identifier             a session. Its value is the last-seen time, 4 bytes, when KeepsLastSeen is true, and empty otherwise. Its
//                                     presence means that the session exists.
//   key 0x02 + identifier + filter    a subscription. Its value is the granted QoS, 1 byte.
//   key 0x03 + identifier + id        a held QoS 2 identifier, the Packet Identifier in 2 bytes. Its value is empty.
//   key 0x04 + identifier + sequence  a message, the sequence number in 4 bytes. Its value is the state (1 byte: queued, awaitingAcknowledge,
//                                     awaitingReceived or awaitingComplete, as BrokerMessageState), the Packet Identifier (2 bytes), the QoS (1), the
//                                     RETAIN flag (1), the topic length (2), the topic, then the payload up to the end of the value.
// The order of the messages (BrokerSessionStore.h, rule 12) is the order of their sequence numbers. The sequence numbers are one more than the one
// before them, for all the sessions of the tree, so the keys of one identifier give the messages in their order, and Load sets the next number to the
// highest one it found plus 1, or 1 when there is none. When the numbers are used up (after 2^32 - 1 messages), AddMessage returns filled.
// Load refuses a format version that it does not know with notSupported, and a tree without a version key with dataCorrupted.
// The subscriptions of a session come back from Load in the order of their filters, not in the order of their first AddSubscription (rule 6): the
// layout keeps no order for them, and the broker's routing gives the same result for either order, since it sends each message once at the highest grant.
//
// Limits. The configuration of the database must allow the keys and the values of the store.
//   - A key takes 2 bytes, plus the identifier, plus the filter, the packet identifier or the sequence number. The store writes a key of at most
//     keyBufferBytes bytes, which is 2 + MaxClientIdentifierLength + max(MaxFilterLength, 4). The database's Config::maximumKeyBytes is the longest key
//     that the store may write, and a longer one returns outOfRange on add: a Create, a subscription, a held identifier or a message. A message needs
//     2 + the identifier's length + 4 bytes of key, and a subscription 2 + the identifier's length + the filter's length.
//   - A value takes at most maximumRecordBytes, which is 7 + MessageBytesPerSession. The database's Config::maximumValueBytes must reach it, and a
//     message whose record is longer than the database's maximumValueBytes returns outOfRange before anything is written. A value longer than
//     Config::maximumInlineValueBytes is kept in overflow pages, so the inline limit does not bound the store.
//   - The cursor workspace is 2 * Config::maximumKeyBytes, as Database::CursorWorkspaceBytes() gives it.
//   - A message's topic and payload together are at most MessageBytesPerSession bytes, as in MemoryBrokerSessionStore.h. A longer one returns outOfRange.
// A tree written by a build with larger bounds than this one is refused by Load with the status of the mirror (filled, outOfRange or invalidParameter).
//
// Write failures. A member that returns a ResultStatus returns the status of its write, and the RAM state goes back to what it was: AddSubscription,
// HoldInbound, AddMessage and Create remove what they added. A void member cannot report a failed write, so a failure sets the persistence status,
// which GetPersistenceStatus() gives. It keeps the status of the first failed write, and Load() clears it. The RAM state stays correct for this boot.
// The members that keep the RAM change are these, and the database keeps what it had:
//   - Discard frees the session in RAM, and a failed delete leaves its rows: the session comes back after a reboot, with its state as it was.
//   - RemoveSubscription, ReleaseInbound, RemoveMessage, SetMessageState and SetLastSeen keep the change in RAM; after a reboot the entry is in its
//     earlier state. A message that comes back is resent with DUP 1, and a subscription that comes back is restored, as MQTT allows.
//   - MarkMessageSent returns the error and keeps the sent state in RAM, since the mirror cannot go back to queued. After a reboot the message is queued
//     and it is sent again with a fresh identifier, which MQTT allows for a message that was not acknowledged.
//
// The last-seen time after a reboot (BrokerSessionStore.h, rule 18). The broker's clock starts again at a reboot, so the stored times are from the
// last run. The application sets them after boot, for each session, through GetSessionStore(): for example, after Load() and before Poll(), it calls
// SetLastSeen(session, now) for each session that Find finds, with the time it chooses. Each SetLastSeen is written too, so the time is kept.
//
// The flash cost. Each change is one database batch, and the batch is committed before the call returns:
//   - Create, one batch. With SessionExpiry() the broker calls SetLastSeen after each Create, which is one more batch when KeepsLastSeen is true.
//   - Discard, one batch for the rows of the session: the session, its subscriptions, its held identifiers and its messages.
//   - AddSubscription, RemoveSubscription, HoldInbound, ReleaseInbound, AddMessage, RemoveMessage, MarkMessageSent and SetMessageState, one batch each.
//   - SetLastSeen, one batch when KeepsLastSeen is true, and none otherwise.
//   Load reads the tree and writes nothing. A batch that the database cannot commit (transactionTooLarge) is aborted, and its change is refused.
#include <Protocols/Network/Mqtt/BrokerSessionStore.h>
#include <Protocols/Network/Mqtt/MemoryBrokerSessionStore.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Utilities/Database/EBDB/Database.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <utility>


namespace Mqtt {


// The session store of the broker on an EBDB tree. The template arguments size the RAM mirror, as MemoryBrokerSessionStore does: Sessions sessions of
// SubscriptionsPerSession subscriptions with filters of up to MaxFilterLength bytes, InboundPerSession held identifiers, identifiers of up to
// MaxClientIdentifierLength bytes, and MessagesPerSession messages of MessageBytesPerSession bytes together per session. KeepsLastSeen keeps the
// last-seen time of each session (rule 18), which SessionExpiry() needs. See the header comment for the layout, the limits and the failure rules.
template <std::size_t Sessions, std::size_t SubscriptionsPerSession, std::size_t MaxFilterLength, std::size_t InboundPerSession,
	std::size_t MaxClientIdentifierLength = 23U, std::size_t MessagesPerSession = 8U, std::size_t MessageBytesPerSession = 512U, bool KeepsLastSeen = false>
class EbdbBrokerSessionStore {
public:
	// The sessions are kept across a close with Clean Session 0 and across a reboot (BrokerSessionStore.h, rules 1 and 9).
	static constexpr bool keepsSession = true;

	// The last-seen time is kept only when KeepsLastSeen is given (BrokerSessionStore.h, rule 18), as in MemoryBrokerSessionStore.
	static constexpr bool keepsLastSeen = KeepsLastSeen;

	// The most bytes of any key the store writes: the type, the length, the identifier and the longest filter, or the 4 bytes of a sequence number.
	static constexpr std::size_t keyBufferBytes = 2U + MaxClientIdentifierLength + std::max<std::size_t>(MaxFilterLength, 4U);

	// The most bytes of the value of a message: its header and its topic and payload.
	static constexpr std::size_t maximumRecordBytes = 7U + MessageBytesPerSession;


private:
	static constexpr uint8 versionKeyByte = 0x00U;
	static constexpr uint8 sessionPrefix = 0x01U;
	static constexpr uint8 subscriptionPrefix = 0x02U;
	static constexpr uint8 inboundPrefix = 0x03U;
	static constexpr uint8 messagePrefix = 0x04U;
	static constexpr uint8 formatVersion = 1U;
	static constexpr std::size_t messageHeaderBytes = 7U;
	static constexpr std::size_t lastSeenBytes = 4U;

	using MemoryStoreType = MemoryBrokerSessionStore<Sessions, SubscriptionsPerSession, MaxFilterLength, InboundPerSession, MaxClientIdentifierLength,
		MessagesPerSession, MessageBytesPerSession, KeepsLastSeen>;

	// A key of the tree, in a buffer of its own. Every key of the store is built in one of these.
	struct RowKey {
		std::array<uint8, keyBufferBytes> bytes{};
		std::size_t length = 0U;
	};

	EBDB::Database& database;
	std::string_view treeName;
	std::span<uint8> cursorWorkspace;
	MemoryStoreType memoryStore;

	// The sequence number of each message, at the handle of its session and the position of the message in the session's order. MemoryBrokerSessionStore
	// keeps the order and the positions, and the sequence numbers are kept here, since the keys of the tree need them.
	std::array<std::array<uint32, MessagesPerSession>, Sessions> messageSequences{};

	// The sequence number of the next message. It is 0 when the numbers are used up.
	uint32 nextSequence = 1U;

	// True after a Load that succeeded. Before it, every change is refused with noInit.
	bool loaded = false;

	// The status of the first write that failed, or ok. Load clears it.
	ResultStatus persistenceStatus = ResultStatus::ok;


public:
	// The store on the tree of this name in the database. It is empty until Load() succeeds.
	EbdbBrokerSessionStore(EBDB::Database& databaseReference, std::string_view name, std::span<uint8> workspace) :
		database(databaseReference), treeName(name), cursorWorkspace(workspace) {
	}


	// Reads the tree into the RAM mirror. A tree that does not exist is an empty session. A tree with a format version that is not 1 is refused with
	// notSupported, and one with damaged keys or values with dataCorrupted. Call it before the broker starts.
	ResultStatus Load() {
		ClearMirror();
		ResultStatus status = ReadTree();
		if (status != ResultStatus::ok) {
			ClearMirror();
			RecordFailure(status);
			return status;
		}

		loaded = true;
		return ResultStatus::ok;
	}


	// The status of the first write that failed since the last Load, or ok (see the header comment).
	ResultStatus GetPersistenceStatus() const {
		return persistenceStatus;
	}


	std::optional<std::size_t> Find(std::string_view clientIdentifier) const {
		return memoryStore.Find(clientIdentifier);
	}


	// Makes an empty session for the Client Identifier, and writes its key. An identifier longer than MaxClientIdentifierLength, or a key longer than the
	// database allows, returns outOfRange. A failed write returns its status, and the session is not kept.
	Result<std::size_t> Create(std::string_view clientIdentifier) {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return ResultStatus::noInit;
		}

		if (clientIdentifier.size() > MaxClientIdentifierLength || KeyTooLong(2U + clientIdentifier.size())) {
			return ResultStatus::outOfRange;
		}

		Result<std::size_t> created = memoryStore.Create(clientIdentifier);
		if (created.IsErr()) {
			return created.Error();
		}

		const ResultStatus written = PersistSession(created.Value());
		if (written != ResultStatus::ok) {
			memoryStore.Discard(created.Value());
			RecordFailure(written);
			return written;
		}

		return created.Value();
	}


	// Frees the session and everything it holds, and deletes the rows of the session in one batch (BrokerSessionStore.h, rules 5 and 16). A handle that is
	// not in use does nothing.
	void Discard(std::size_t session) {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return;
		}

		const std::string_view identifier = IdentifierOf(session);
		if (identifier.empty()) {
			return;
		}

		const ResultStatus written = WriteBatch([this, session, identifier](EBDB::TreeId tree) -> ResultStatus {
			return DeleteSessionRows(tree, session, identifier);
		});
		memoryStore.Discard(session);
		if (written != ResultStatus::ok) {
			RecordFailure(written);
		}
	}


	// Takes a subscription, or replaces the QoS of the one with the same filter (BrokerSessionStore.h, rule 7). A filter longer than MaxFilterLength, or a
	// key longer than the database allows, returns outOfRange. A failed write restores the RAM subscription that it replaced, or removes the new one.
	ResultStatus AddSubscription(std::size_t session, std::string_view filter, QualityOfService granted) {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return ResultStatus::noInit;
		}

		const std::string_view identifier = IdentifierOf(session);
		if (identifier.empty()) {
			return ResultStatus::invalidParameter;
		}

		if (filter.size() > MaxFilterLength || KeyTooLong(2U + identifier.size() + filter.size())) {
			return ResultStatus::outOfRange;
		}

		const std::optional<QualityOfService> previous = FindGrant(session, filter);
		const ResultStatus added = memoryStore.AddSubscription(session, filter, granted);
		if (added != ResultStatus::ok) {
			return added;
		}

		const RowKey key = SubscriptionKeyOf(identifier, filter);
		const std::array<uint8, 1> value = { static_cast<uint8>(granted) };
		const ResultStatus written = WriteBatch([this, &key, &value](EBDB::TreeId tree) -> ResultStatus {
			return UpsertRow(tree, key, value);
		});
		if (written != ResultStatus::ok) {
			if (previous.has_value()) {
				static_cast<void>(memoryStore.AddSubscription(session, filter, *previous));
			} else {
				memoryStore.RemoveSubscription(session, filter);
			}

			RecordFailure(written);
			return written;
		}

		return ResultStatus::ok;
	}


	// Removes the subscription with the filter, when there is one, and deletes its row (BrokerSessionStore.h, rule 6).
	void RemoveSubscription(std::size_t session, std::string_view filter) {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return;
		}

		const std::string_view identifier = IdentifierOf(session);
		if (identifier.empty() || !FindGrant(session, filter).has_value()) {
			return;
		}

		memoryStore.RemoveSubscription(session, filter);
		const RowKey key = SubscriptionKeyOf(identifier, filter);
		const ResultStatus written = WriteBatch([this, &key](EBDB::TreeId tree) -> ResultStatus {
			return DeleteRow(tree, key);
		});
		if (written != ResultStatus::ok) {
			RecordFailure(written);
		}
	}


	// Calls visit(filter, granted) for each subscription of the session, in the order of BrokerSessionStore.h, rule 6.
	template <typename Visitor>
	void ForEachSubscription(std::size_t session, Visitor&& visit) const {
		memoryStore.ForEachSubscription(session, std::forward<Visitor>(visit));
	}


	// Holds a QoS 2 identifier of the session, and writes its key (BrokerSessionStore.h, rule 8). A failed write releases it again and returns the status.
	ResultStatus HoldInbound(std::size_t session, uint16 packetIdentifier) {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return ResultStatus::noInit;
		}

		const std::string_view identifier = IdentifierOf(session);
		if (identifier.empty()) {
			return ResultStatus::invalidParameter;
		}

		if (KeyTooLong(2U + identifier.size() + 2U)) {
			return ResultStatus::outOfRange;
		}

		const ResultStatus held = memoryStore.HoldInbound(session, packetIdentifier);
		if (held != ResultStatus::ok) {
			return held;
		}

		const RowKey key = InboundKeyOf(identifier, packetIdentifier);
		const ResultStatus written = WriteBatch([this, &key](EBDB::TreeId tree) -> ResultStatus {
			return UpsertRow(tree, key, std::span<const uint8>());
		});
		if (written != ResultStatus::ok) {
			memoryStore.ReleaseInbound(session, packetIdentifier);
			RecordFailure(written);
			return written;
		}

		return ResultStatus::ok;
	}


	// Frees a held QoS 2 identifier of the session, and deletes its key (BrokerSessionStore.h, rule 8).
	void ReleaseInbound(std::size_t session, uint16 packetIdentifier) {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return;
		}

		const std::string_view identifier = IdentifierOf(session);
		if (identifier.empty() || !memoryStore.IsInboundHeld(session, packetIdentifier)) {
			return;
		}

		memoryStore.ReleaseInbound(session, packetIdentifier);
		const RowKey key = InboundKeyOf(identifier, packetIdentifier);
		const ResultStatus written = WriteBatch([this, &key](EBDB::TreeId tree) -> ResultStatus {
			return DeleteRow(tree, key);
		});
		if (written != ResultStatus::ok) {
			RecordFailure(written);
		}
	}


	bool IsInboundHeld(std::size_t session, uint16 packetIdentifier) const {
		return memoryStore.IsInboundHeld(session, packetIdentifier);
	}


	// Calls visit(packetIdentifier) for each identifier the session holds.
	template <typename Visitor>
	void ForEachInbound(std::size_t session, Visitor&& visit) const {
		memoryStore.ForEachInbound(session, std::forward<Visitor>(visit));
	}


	// Takes a copy of a queued message at the end of the session's order, and writes its row (BrokerSessionStore.h, rules 10 to 12). A message whose topic
	// and payload are longer than MessageBytesPerSession, or whose key or record is longer than the database allows, returns outOfRange. A failed write
	// removes the message from RAM again and returns the status.
	ResultStatus AddMessage(std::size_t session, const BrokerMessage& message) {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return ResultStatus::noInit;
		}

		const std::string_view identifier = IdentifierOf(session);
		if (identifier.empty()) {
			return ResultStatus::invalidParameter;
		}

		if (message.topic.size() + message.payload.size() > MessageBytesPerSession) {
			return ResultStatus::outOfRange;
		}

		const std::size_t recordBytes = messageHeaderBytes + message.topic.size() + message.payload.size();
		if (KeyTooLong(2U + identifier.size() + 4U) || recordBytes > database.MaximumValueBytes()) {
			return ResultStatus::outOfRange;
		}

		if (nextSequence == 0U) {
			return ResultStatus::filled;
		}

		const ResultStatus added = memoryStore.AddMessage(session, message);
		if (added != ResultStatus::ok) {
			return added;
		}

		const std::size_t position = memoryStore.GetMessageCount(session) - 1U;
		const uint32 sequence = nextSequence;
		messageSequences[session][position] = sequence;
		const ResultStatus written = PersistMessage(session, position);
		if (written != ResultStatus::ok) {
			RemoveLastMessage(session);
			RecordFailure(written);
			return written;
		}

		nextSequence = sequence == 0xFFFFFFFFU ? 0U : sequence + 1U;
		return ResultStatus::ok;
	}


	std::size_t GetMessageCount(std::size_t session) const {
		return memoryStore.GetMessageCount(session);
	}


	// The message at messageHandle, in the order of AddMessage (BrokerSessionStore.h, rules 12 and 13).
	BrokerMessage GetMessage(std::size_t session, std::size_t messageHandle) const {
		return memoryStore.GetMessage(session, messageHandle);
	}


	// Takes a queued message to a sent state with its identifier, and rewrites its row (BrokerSessionStore.h, rule 14). A failed write keeps the sent state in
	// RAM, since the mirror cannot go back to queued, and returns the status (see the header comment).
	ResultStatus MarkMessageSent(std::size_t session, std::size_t messageHandle, uint16 packetIdentifier, BrokerMessageState state) {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return ResultStatus::noInit;
		}

		const ResultStatus marked = memoryStore.MarkMessageSent(session, messageHandle, packetIdentifier, state);
		if (marked != ResultStatus::ok) {
			return marked;
		}

		const ResultStatus written = PersistMessage(session, messageHandle);
		if (written != ResultStatus::ok) {
			RecordFailure(written);
		}

		return written;
	}


	std::optional<BrokerMessageState> GetMessageState(std::size_t session, uint16 packetIdentifier) const {
		return memoryStore.GetMessageState(session, packetIdentifier);
	}


	// Changes the state of the sent message that holds the identifier, and rewrites its row (BrokerSessionStore.h, rule 15).
	void SetMessageState(std::size_t session, uint16 packetIdentifier, BrokerMessageState state) {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return;
		}

		const std::size_t position = FindMessagePosition(session, packetIdentifier);
		if (state == BrokerMessageState::queued || position == memoryStore.GetMessageCount(session)) {
			return;
		}

		memoryStore.SetMessageState(session, packetIdentifier, state);
		const ResultStatus written = PersistMessage(session, position);
		if (written != ResultStatus::ok) {
			RecordFailure(written);
		}
	}


	// Frees the message that holds the identifier, and deletes its row. The later messages keep their order (BrokerSessionStore.h, rule 12).
	void RemoveMessage(std::size_t session, uint16 packetIdentifier) {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return;
		}

		const std::size_t count = memoryStore.GetMessageCount(session);
		const std::size_t position = FindMessagePosition(session, packetIdentifier);
		if (position == count) {
			return;
		}

		const RowKey key = MessageKeyOf(IdentifierOf(session), messageSequences[session][position]);
		memoryStore.RemoveMessage(session, packetIdentifier);
		for (std::size_t index = position; index + 1U < count; index++) {
			messageSequences[session][index] = messageSequences[session][index + 1U];
		}

		const ResultStatus written = WriteBatch([this, &key](EBDB::TreeId tree) -> ResultStatus {
			return DeleteRow(tree, key);
		});
		if (written != ResultStatus::ok) {
			RecordFailure(written);
		}
	}


	std::size_t GetInFlightMessageCount(std::size_t session) const {
		return memoryStore.GetInFlightMessageCount(session);
	}


	// Calls visit(handle, clientIdentifier) for each session in use, in the order of the handles (BrokerSessionStore.h, rule 17).
	template <typename Visitor>
	void ForEachSession(Visitor&& visit) const {
		memoryStore.ForEachSession(std::forward<Visitor>(visit));
	}


	uint32 GetLastSeen(std::size_t session) const {
		return memoryStore.GetLastSeen(session);
	}


	// Sets the last-seen time of the session, and writes it when the store keeps the times (BrokerSessionStore.h, rule 18). A store without KeepsLastSeen
	// keeps no time and writes nothing.
	void SetLastSeen(std::size_t session, uint32 timeMs) {
		if constexpr (KeepsLastSeen) {
			if (!loaded) {
				RecordFailure(ResultStatus::noInit);
				return;
			}

			if (IdentifierOf(session).empty()) {
				return;
			}

			memoryStore.SetLastSeen(session, timeMs);
			const ResultStatus written = PersistSession(session);
			if (written != ResultStatus::ok) {
				RecordFailure(written);
			}
		} else {
			static_cast<void>(session);
			static_cast<void>(timeMs);
		}
	}


private:
	// Empties the RAM mirror, and the sequence numbers, and clears the status.
	void ClearMirror() {
		memoryStore = MemoryStoreType();
		for (std::array<uint32, MessagesPerSession>& sequences : messageSequences) {
			sequences.fill(0U);
		}

		nextSequence = 1U;
		loaded = false;
		persistenceStatus = ResultStatus::ok;
	}


	// Keeps the status of the first failed write. Load clears it.
	void RecordFailure(ResultStatus status) {
		if (persistenceStatus == ResultStatus::ok) {
			persistenceStatus = status;
		}
	}


	// True when a key of this length is longer than the database's configuration allows.
	bool KeyTooLong(std::size_t length) const {
		return length > database.MaximumKeyBytes();
	}


	// The Client Identifier of the session, as a view of the mirror, or an empty view when the handle is not in use. The view is valid until the next change
	// of the session.
	std::string_view IdentifierOf(std::size_t session) const {
		std::string_view identifier;
		memoryStore.ForEachSession([session, &identifier](std::size_t handle, std::string_view clientIdentifier) {
			if (handle == session) {
				identifier = clientIdentifier;
			}
		});
		return identifier;
	}


	// The QoS granted for the filter, when the session has a subscription with it.
	std::optional<QualityOfService> FindGrant(std::size_t session, std::string_view filter) const {
		std::optional<QualityOfService> granted;
		memoryStore.ForEachSubscription(session, [filter, &granted](std::string_view candidate, QualityOfService grant) {
			if (candidate == filter) {
				granted = grant;
			}
		});
		return granted;
	}


	// The position of the message that holds the identifier, or the count of the messages when none does. Identifier 0 is never held.
	std::size_t FindMessagePosition(std::size_t session, uint16 packetIdentifier) const {
		const std::size_t count = memoryStore.GetMessageCount(session);
		if (packetIdentifier == 0U) {
			return count;
		}

		for (std::size_t position = 0U; position < count; position++) {
			if (memoryStore.GetMessage(session, position).packetIdentifier == packetIdentifier) {
				return position;
			}
		}

		return count;
	}


	// Takes the last message of the session out of RAM again, after its write failed. The mirror removes a message by its identifier, and a queued one has
	// none, so the message is given a free identifier for the moment of its removal. It is the last message, so no other message moves.
	void RemoveLastMessage(std::size_t session) {
		const std::size_t count = memoryStore.GetMessageCount(session);
		uint16 temporary = 1U;
		while (FindMessagePosition(session, temporary) != count) {
			temporary++;
		}

		static_cast<void>(memoryStore.MarkMessageSent(session, count - 1U, temporary, BrokerMessageState::awaitingAcknowledge));
		memoryStore.RemoveMessage(session, temporary);
	}


	// Runs one batch: it opens it, finds the tree (or creates it, with its format version), runs the operation, and commits. A failure aborts the batch, so
	// the database is as it was before the call.
	template <typename Operation>
	ResultStatus WriteBatch(Operation&& operation) {
		const ResultStatus begun = database.Begin();
		if (begun != ResultStatus::ok) {
			return begun;
		}

		Result<EBDB::TreeId> tree = ResolveTree();
		if (!tree.IsOk()) {
			database.Abort();
			return tree.Error();
		}

		const ResultStatus status = operation(tree.Value());
		if (status != ResultStatus::ok) {
			database.Abort();
			return status;
		}

		Result<EBDB::CommitReceipt> committed = database.Commit();
		if (!committed.IsOk()) {
			database.Abort();
			return committed.Error();
		}

		return ResultStatus::ok;
	}


	// The tree of the store, found in the batch. A tree that does not exist yet is created with its format version, in the same batch.
	Result<EBDB::TreeId> ResolveTree() {
		Result<EBDB::TreeId> found = database.FindTree(treeName);
		if (found.IsOk()) {
			return found.Value();
		}

		if (found.Error() != ResultStatus::notFound) {
			return found.Error();
		}

		Result<EBDB::TreeId> created = database.CreateTree(treeName, EBDB::TreeKind::ordered);
		if (!created.IsOk()) {
			return created.Error();
		}

		const std::array<uint8, 1> versionKey = { versionKeyByte };
		const std::array<uint8, 1> versionValue = { formatVersion };
		const ResultStatus versioned = database.Insert(created.Value(), versionKey, versionValue);
		if (versioned != ResultStatus::ok) {
			return versioned;
		}

		return created.Value();
	}


	ResultStatus UpsertRow(EBDB::TreeId tree, const RowKey& key, std::span<const uint8> value) {
		return database.Update(tree, ViewOf(key), value);
	}


	ResultStatus DeleteRow(EBDB::TreeId tree, const RowKey& key) {
		Result<bool> deleted = database.Delete(tree, ViewOf(key));
		if (!deleted.IsOk()) {
			return deleted.Error();
		}

		return ResultStatus::ok;
	}


	// Writes the session's row: its key, and its last-seen time when the store keeps the times.
	ResultStatus PersistSession(std::size_t session) {
		const RowKey key = SessionKeyOf(IdentifierOf(session));
		std::array<uint8, lastSeenBytes> value{};
		PutUint32(value, 0U, memoryStore.GetLastSeen(session));
		const std::span<const uint8> stored = KeepsLastSeen ? std::span<const uint8>(value) : std::span<const uint8>();
		return WriteBatch([this, &key, stored](EBDB::TreeId tree) -> ResultStatus {
			return UpsertRow(tree, key, stored);
		});
	}


	// Writes the row of the message at position, with the state and the bytes that the mirror holds now.
	ResultStatus PersistMessage(std::size_t session, std::size_t position) {
		std::array<uint8, maximumRecordBytes> record{};
		const std::size_t length = EncodeMessage(session, position, record);
		const RowKey key = MessageKeyOf(IdentifierOf(session), messageSequences[session][position]);
		return WriteBatch([this, &key, &record, length](EBDB::TreeId tree) -> ResultStatus {
			return UpsertRow(tree, key, std::span<const uint8>(record).first(length));
		});
	}


	// The record of the message at position, written into record. It returns the record's length.
	std::size_t EncodeMessage(std::size_t session, std::size_t position, std::span<uint8> record) const {
		const BrokerMessage message = memoryStore.GetMessage(session, position);
		record[0] = static_cast<uint8>(message.state);
		PutUint16(record, 1U, message.packetIdentifier);
		record[3] = static_cast<uint8>(message.quality);
		record[4] = static_cast<uint8>(message.retain ? 1U : 0U);
		PutUint16(record, 5U, static_cast<uint16>(message.topic.size()));
		for (std::size_t index = 0U; index < message.topic.size(); index++) {
			record[messageHeaderBytes + index] = static_cast<uint8>(message.topic[index]);
		}

		std::ranges::copy(message.payload, record.subspan(messageHeaderBytes + message.topic.size()).begin());
		return messageHeaderBytes + message.topic.size() + message.payload.size();
	}


	// Deletes every row of the session, in the batch that Discard runs. The rows are found from the mirror, which still holds the session.
	ResultStatus DeleteSessionRows(EBDB::TreeId tree, std::size_t session, std::string_view identifier) {
		ResultStatus status = DeleteRow(tree, SessionKeyOf(identifier));
		if (status != ResultStatus::ok) {
			return status;
		}

		memoryStore.ForEachSubscription(session, [this, tree, identifier, &status](std::string_view filter, QualityOfService) {
			if (status == ResultStatus::ok) {
				status = DeleteRow(tree, SubscriptionKeyOf(identifier, filter));
			}
		});
		memoryStore.ForEachInbound(session, [this, tree, identifier, &status](uint16 packetIdentifier) {
			if (status == ResultStatus::ok) {
				status = DeleteRow(tree, InboundKeyOf(identifier, packetIdentifier));
			}
		});
		const std::size_t count = memoryStore.GetMessageCount(session);
		for (std::size_t position = 0U; position < count && status == ResultStatus::ok; position++) {
			status = DeleteRow(tree, MessageKeyOf(identifier, messageSequences[session][position]));
		}

		return status;
	}


	// Reads the tree into the RAM mirror. The sessions come first, then the subscriptions, the held identifiers and the messages, which need their session.
	ResultStatus ReadTree() {
		Result<EBDB::TreeId> tree = database.FindTree(treeName);
		if (!tree.IsOk()) {
			// A tree that does not exist yet is an empty session.
			return tree.Error() == ResultStatus::notFound ? ResultStatus::ok : tree.Error();
		}

		const std::array<uint8, 1> versionKey = { versionKeyByte };
		std::array<uint8, 1> version{};
		Result<std::size_t> versionLength = database.Find(tree.Value(), versionKey, version);
		if (!versionLength.IsOk()) {
			return versionLength.Error() == ResultStatus::notFound ? ResultStatus::dataCorrupted : versionLength.Error();
		}

		if (versionLength.Value() != 1U || version[0] != formatVersion) {
			return ResultStatus::notSupported;
		}

		ResultStatus status = ReadRows(tree.Value(), sessionPrefix, [this](std::span<const uint8> key, std::span<const uint8> value) -> ResultStatus {
			return ReadSession(key, value);
		});
		if (status != ResultStatus::ok) {
			return status;
		}

		status = ReadRows(tree.Value(), subscriptionPrefix, [this](std::span<const uint8> key, std::span<const uint8> value) -> ResultStatus {
			return ReadSubscription(key, value);
		});
		if (status != ResultStatus::ok) {
			return status;
		}

		status = ReadRows(tree.Value(), inboundPrefix, [this](std::span<const uint8> key, std::span<const uint8> value) -> ResultStatus {
			return ReadInbound(key, value);
		});
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 highestSequence = 0U;
		status = ReadRows(tree.Value(), messagePrefix, [this, &highestSequence](std::span<const uint8> key, std::span<const uint8> value) -> ResultStatus {
			return ReadMessage(key, value, highestSequence);
		});
		if (status != ResultStatus::ok) {
			return status;
		}

		nextSequence = highestSequence == 0xFFFFFFFFU ? 0U : highestSequence + 1U;
		return ResultStatus::ok;
	}


	// Calls reader(key, value) for each row whose key starts with prefix, in the order of the keys. The buffers of the cursor are the store's own.
	template <typename RowReader>
	ResultStatus ReadRows(EBDB::TreeId tree, uint8 prefix, RowReader&& reader) {
		const std::array<uint8, 1> startKey = { prefix };
		const std::array<uint8, 1> endKey = { static_cast<uint8>(prefix + 1U) };
		Result<EBDB::Cursor> cursor = database.OpenCursor(tree, startKey, std::span<const uint8>(endKey), cursorWorkspace);
		if (!cursor.IsOk()) {
			return cursor.Error();
		}

		std::array<uint8, keyBufferBytes> keyBuffer{};
		std::array<uint8, maximumRecordBytes> valueBuffer{};
		while (true) {
			Result<std::optional<EBDB::CursorRow>> row = cursor->Next(keyBuffer, valueBuffer);
			if (!row.IsOk()) {
				return row.Error();
			}

			if (!row.Value().has_value()) {
				return ResultStatus::ok;
			}

			const EBDB::CursorRow& found = *row.Value();
			if (found.keyLength > keyBuffer.size() || found.valueLength > valueBuffer.size()) {
				return ResultStatus::dataCorrupted;
			}

			const ResultStatus read = reader(std::span<const uint8>(keyBuffer).first(found.keyLength),
				std::span<const uint8>(valueBuffer).first(found.valueLength));
			if (read != ResultStatus::ok) {
				return read;
			}
		}
	}


	ResultStatus ReadSession(std::span<const uint8> key, std::span<const uint8> value) {
		if (key.size() < 3U || static_cast<std::size_t>(key[1]) != key.size() - 2U) {
			return ResultStatus::dataCorrupted;
		}

		uint32 lastSeen = 0U;
		if constexpr (KeepsLastSeen) {
			if (value.size() != lastSeenBytes) {
				return ResultStatus::dataCorrupted;
			}

			lastSeen = GetUint32(value, 0U);
		} else {
			if (!value.empty()) {
				return ResultStatus::dataCorrupted;
			}
		}

		Result<std::size_t> created = memoryStore.Create(TextOf(key.subspan(2U)));
		if (created.IsErr()) {
			return created.Error();
		}

		memoryStore.SetLastSeen(created.Value(), lastSeen);
		return ResultStatus::ok;
	}


	ResultStatus ReadSubscription(std::span<const uint8> key, std::span<const uint8> value) {
		if (key.size() < 3U || static_cast<std::size_t>(key[1]) == 0U || key.size() < 2U + static_cast<std::size_t>(key[1])) {
			return ResultStatus::dataCorrupted;
		}

		const std::size_t identifierLength = static_cast<std::size_t>(key[1]);
		if (value.size() != 1U || value[0] > static_cast<uint8>(QualityOfService::ExactlyOnce)) {
			return ResultStatus::dataCorrupted;
		}

		const std::optional<std::size_t> session = memoryStore.Find(TextOf(key.subspan(2U, identifierLength)));
		if (!session.has_value()) {
			return ResultStatus::dataCorrupted;
		}

		return memoryStore.AddSubscription(*session, TextOf(key.subspan(2U + identifierLength)), static_cast<QualityOfService>(value[0]));
	}


	ResultStatus ReadInbound(std::span<const uint8> key, std::span<const uint8> value) {
		if (key.size() < 5U || static_cast<std::size_t>(key[1]) == 0U || static_cast<std::size_t>(key[1]) + 4U != key.size() || !value.empty()) {
			return ResultStatus::dataCorrupted;
		}

		const std::optional<std::size_t> session = memoryStore.Find(TextOf(key.subspan(2U, static_cast<std::size_t>(key[1]))));
		if (!session.has_value()) {
			return ResultStatus::dataCorrupted;
		}

		return memoryStore.HoldInbound(*session, GetUint16(key, key.size() - 2U));
	}


	// Reads one message, and puts it at the end of its session's order, in its state. The rows of one identifier come in the order of their sequence numbers.
	ResultStatus ReadMessage(std::span<const uint8> key, std::span<const uint8> value, uint32& highestSequence) {
		if (key.size() < 2U || static_cast<std::size_t>(key[1]) == 0U || static_cast<std::size_t>(key[1]) + 6U != key.size()) {
			return ResultStatus::dataCorrupted;
		}

		const std::size_t identifierLength = static_cast<std::size_t>(key[1]);
		const uint32 sequence = GetUint32(key, key.size() - 4U);
		if (value.size() < messageHeaderBytes) {
			return ResultStatus::dataCorrupted;
		}

		const uint8 stateByte = value[0];
		const uint16 packetIdentifier = GetUint16(value, 1U);
		const uint8 qualityByte = value[3];
		const uint8 retainByte = value[4];
		const std::size_t topicLength = GetUint16(value, 5U);
		if (stateByte > static_cast<uint8>(BrokerMessageState::awaitingComplete) || retainByte > 1U || topicLength > value.size() - messageHeaderBytes) {
			return ResultStatus::dataCorrupted;
		}

		const BrokerMessageState state = static_cast<BrokerMessageState>(stateByte);
		const QualityOfService quality = static_cast<QualityOfService>(qualityByte);
		if (quality != QualityOfService::AtLeastOnce && quality != QualityOfService::ExactlyOnce) {
			return ResultStatus::dataCorrupted;
		}

		if ((state == BrokerMessageState::queued) != (packetIdentifier == 0U)) {
			return ResultStatus::dataCorrupted;
		}

		if (state == BrokerMessageState::awaitingAcknowledge && quality != QualityOfService::AtLeastOnce) {
			return ResultStatus::dataCorrupted;
		}

		if ((state == BrokerMessageState::awaitingReceived || state == BrokerMessageState::awaitingComplete) && quality != QualityOfService::ExactlyOnce) {
			return ResultStatus::dataCorrupted;
		}

		const std::optional<std::size_t> session = memoryStore.Find(TextOf(key.subspan(2U, identifierLength)));
		if (!session.has_value()) {
			return ResultStatus::dataCorrupted;
		}

		BrokerMessage message;
		message.quality = quality;
		message.retain = retainByte == 1U;
		message.topic = TextOf(value.subspan(messageHeaderBytes, topicLength));
		message.payload = value.subspan(messageHeaderBytes + topicLength);
		const std::size_t position = memoryStore.GetMessageCount(*session);
		const ResultStatus added = memoryStore.AddMessage(*session, message);
		if (added != ResultStatus::ok) {
			return added;
		}

		messageSequences[*session][position] = sequence;
		highestSequence = std::max(highestSequence, sequence);
		if (state == BrokerMessageState::queued) {
			return ResultStatus::ok;
		}

		if (state == BrokerMessageState::awaitingComplete) {
			// The mirror marks a message sent with its PUBREC state first, and then takes it on to awaitingComplete.
			const ResultStatus marked = memoryStore.MarkMessageSent(*session, position, packetIdentifier, BrokerMessageState::awaitingReceived);
			if (marked != ResultStatus::ok) {
				return marked;
			}

			memoryStore.SetMessageState(*session, packetIdentifier, BrokerMessageState::awaitingComplete);
			return ResultStatus::ok;
		}

		return memoryStore.MarkMessageSent(*session, position, packetIdentifier, state);
	}


	// The key of a session, of an identifier.
	static RowKey SessionKeyOf(std::string_view identifier) {
		return PrefixedKeyOf(sessionPrefix, identifier);
	}


	static RowKey SubscriptionKeyOf(std::string_view identifier, std::string_view filter) {
		RowKey key = PrefixedKeyOf(subscriptionPrefix, identifier);
		AppendText(key, filter);
		return key;
	}


	static RowKey InboundKeyOf(std::string_view identifier, uint16 packetIdentifier) {
		RowKey key = PrefixedKeyOf(inboundPrefix, identifier);
		AppendUint16(key, packetIdentifier);
		return key;
	}


	static RowKey MessageKeyOf(std::string_view identifier, uint32 sequence) {
		RowKey key = PrefixedKeyOf(messagePrefix, identifier);
		AppendUint32(key, sequence);
		return key;
	}


	// The type, the length and the identifier of a key. The identifier must fit, which the mirror has checked for a session that it holds.
	static RowKey PrefixedKeyOf(uint8 prefix, std::string_view identifier) {
		RowKey key;
		key.bytes[0] = prefix;
		key.bytes[1] = static_cast<uint8>(identifier.size());
		key.length = 2U;
		AppendText(key, identifier);
		return key;
	}


	static void AppendText(RowKey& key, std::string_view text) {
		for (char character : text) {
			key.bytes[key.length] = static_cast<uint8>(character);
			key.length++;
		}
	}


	static void AppendUint16(RowKey& key, uint16 value) {
		PutUint16(key.bytes, key.length, value);
		key.length += 2U;
	}


	static void AppendUint32(RowKey& key, uint32 value) {
		PutUint32(key.bytes, key.length, value);
		key.length += 4U;
	}


	static std::span<const uint8> ViewOf(const RowKey& key) {
		return std::span<const uint8>(key.bytes).first(key.length);
	}


	static std::string_view TextOf(std::span<const uint8> bytes) {
		return std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size());
	}


	static void PutUint16(std::span<uint8> target, std::size_t offset, uint16 value) {
		target[offset] = static_cast<uint8>(value >> 8U);
		target[offset + 1U] = static_cast<uint8>(value & 0xFFU);
	}


	static void PutUint32(std::span<uint8> target, std::size_t offset, uint32 value) {
		PutUint16(target, offset, static_cast<uint16>(value >> 16U));
		PutUint16(target, offset + 2U, static_cast<uint16>(value & 0xFFFFU));
	}


	static uint16 GetUint16(std::span<const uint8> source, std::size_t offset) {
		return static_cast<uint16>((static_cast<uint32>(source[offset]) << 8U) | static_cast<uint32>(source[offset + 1U]));
	}


	static uint32 GetUint32(std::span<const uint8> source, std::size_t offset) {
		return (static_cast<uint32>(GetUint16(source, offset)) << 16U) | static_cast<uint32>(GetUint16(source, offset + 2U));
	}
};


static_assert(BrokerSessionStore<EbdbBrokerSessionStore<4U, 4U, 32U, 4U, 23U, 4U, 64U, true>>,
	"MQTT: EbdbBrokerSessionStore must satisfy Mqtt::BrokerSessionStore");


}
