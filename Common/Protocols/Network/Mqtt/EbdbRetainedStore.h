#pragma once
// The EBDB retained store of the MQTT broker (RetainedStore.h). The store keeps the retained messages in an EBDB tree
// (Utilities/Database/EBDB/Database.h), so that they survive a reboot (MQTT 3.1.1 section 3.3.1.3). This header includes EBDB, and the MQTT
// headers do not include this header. So only a program that includes it and names the store in Retained<EbdbRetainedStore<...>>() compiles EBDB.
//
// How it works. The store holds a MemoryRetainedStore with the same capacities, by composition, and serves every read from it: Get, GetCount
// and the views of Get follow the rules of RetainedStore.h. Every change is also written to EBDB in one batch per change, before the call
// returns: a Store that replaces or adds a message, a Store that removes one, and Clear. The write goes first, and the RAM mirror changes only when
// the write succeeded, so a failed write leaves RAM as it was. The store keeps no entry that the database does not hold.
//
// Construction and Load. The constructor takes the database, the name of the tree and a cursor workspace of Database::CursorWorkspaceBytes()
// bytes, which must outlive the store (only Load uses it). The name is taken instead of a TreeId, because the store creates its tree on its first
// write, inside that batch, so the application only opens the database and names the tree. The name is a view that must stay valid for the store's
// life, as a string literal is, and it must not be the name of another store's tree. The application calls Load() before the broker's first Poll,
// and before it passes the store to the broker by value (Broker.h, the constructor with a retained store). Load reads the tree into the RAM
// mirror. The store is empty before a Load that succeeds, and a change before it returns noInit, so the store never writes over a tree that it has
// not read. A tree that does not exist is an empty store.
//
// The layout of format version 1 (one tree; the keys are bytes):
//   key 0x01 + topic     a retained message. The key is the prefix and the topic bytes, so a topic has one key: a new message for the topic
//                        replaces the older one (MQTT-3.3.1-5). The value is the quality, 1 byte (0, 1 or 2), then the payload up to the end of the
//                        value. A payload is never empty, since an empty payload deletes the message (MQTT-3.3.1-10).
//   key 0x03             the format version, 1 byte, which is 1. It is written in the batch that creates the tree.
// Load refuses a format version that it does not know with notSupported, and a tree without a version key with dataCorrupted. A value with an
// empty payload or a quality above 2 is dataCorrupted, and a key or value longer than the store holds is outOfRange (the database's cursor
// fails with invalidArgument for a buffer that is too small).
//
// The order (RetainedStore.h, rule 6). Within one boot the order is the one of MemoryRetainedStore, where a removal moves the last message into the
// hole. The concept lets a message move to another index, so no order is promised. After a Load the order is the byte order of the topics, since
// the cursor gives the keys in that order. A broker that walks the store after a reboot sends the messages in that order.
//
// Limits. The key of a topic is 1 + its length, and the database's Config::maximumKeyBytes must reach the longest topic that a publisher
// sends, so that the key fits (the database refuses a longer key with invalidArgument). A topic that does not fit returns outOfRange before
// anything is written, and so does a topic or a payload longer than the store holds (RetainedStore.h, rule 4). A value is 1 + the payload, so
// Config::maximumValueBytes must reach 1 + MaxPayloadBytes. A value longer than Config::maximumInlineValueBytes is kept in overflow pages, so
// the inline limit does not bound the store.
//
// The rules of Store (RetainedStore.h). Rules 1 to 4 hold as they do for MemoryRetainedStore. A write that fails returns its status, and
// the RAM mirror keeps the older message of the topic, if it has one, as the database does. So the broker may send that older message after a
// newer one that was refused. RetainedStore.h, rule 5, asks a store to remove the older one when it refuses a message. A write failure is a
// case of the same kind, and the store cannot satisfy rule 5 there, because the removal is a write too. The message of a QoS 1 publish is not
// kept in that case, which breaks MQTT-3.3.1-5 as the concept already says for a store that cannot keep it.
//
// Write failures. A void member cannot report a failed write, so a failure sets the persistence status, which GetPersistenceStatus() gives. It
// keeps the status of the first failed write, and Load() clears it. Store returns the status of its write as well. The RAM state stays correct for
// this boot, and a write that failed is not in RAM, so a reboot shows the same state as RAM.
//
// The flash cost. One database batch per change that writes: a Store that replaces, adds or removes a message, and Clear, which is one batch for
// all its keys. A Store that the store refuses (filled, or outOfRange for a topic that has no message), and a Store that removes a topic that has no
// message, writes nothing.
#include <Protocols/Network/Mqtt/MemoryRetainedStore.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/RetainedStore.h>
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


namespace Mqtt {


// The key prefix of a retained message, the version key, and the format version that the store writes and reads.
inline constexpr uint8 ebdbRetainedKeyPrefix = 0x01U;
inline constexpr uint8 ebdbRetainedVersionKey = 0x03U;
inline constexpr uint8 ebdbRetainedFormatVersion = 1U;


// The retained store on an EBDB tree. The three template arguments size the RAM mirror, as MemoryRetainedStore does: Count messages, each with a
// topic of up to MaxTopicLength bytes and a payload of up to MaxPayloadBytes bytes. See the header comment for the layout, the failure rules and the
// limits.
template <std::size_t Count, std::size_t MaxTopicLength, std::size_t MaxPayloadBytes>
class EbdbRetainedStore {
public:
	// The longest key and value of a message. The database's maximumKeyBytes and maximumValueBytes must reach them (see the header comment).
	static constexpr std::size_t maximumKeyBytes = 1U + MaxTopicLength;
	static constexpr std::size_t maximumValueBytes = 1U + MaxPayloadBytes;


private:
	using MemoryStoreType = MemoryRetainedStore<Count, MaxTopicLength, MaxPayloadBytes>;

	// The write that a Store or a Clear makes, before the RAM mirror changes. none writes nothing.
	enum class RetainedWrite : uint8 {
		none,
		remove,
		update
	};

	EBDB::Database& database;
	std::string_view treeName;
	std::span<uint8> cursorWorkspace;
	MemoryStoreType memoryStore;

	// True after a Load that succeeded. Before it, every change is refused with noInit.
	bool loaded = false;

	// The status of the first write that failed, or ok. Load clears it.
	ResultStatus persistenceStatus = ResultStatus::ok;


public:
	// The store on the tree of this name in the database. It is empty until Load() succeeds.
	EbdbRetainedStore(EBDB::Database& databaseReference, std::string_view name, std::span<uint8> workspace) :
		database(databaseReference), treeName(name), cursorWorkspace(workspace) {
	}


	// Reads the tree into the RAM mirror. A tree that does not exist is an empty store. Call it before the store goes to the broker.
	ResultStatus Load() {
		memoryStore.Clear();
		loaded = false;
		persistenceStatus = ResultStatus::ok;

		ResultStatus status = ReadTree();
		if (status != ResultStatus::ok) {
			memoryStore.Clear();
			RecordFailure(status);
			return status;
		}

		loaded = true;
		return ResultStatus::ok;
	}


	// The status of the first write that failed since the last Load, or ok. The void members of the store report their failures here, and the RAM
	// state stays correct for this boot.
	ResultStatus GetPersistenceStatus() const {
		return persistenceStatus;
	}


	// Keeps the message for the topic, replaces the older one of the same topic, or removes it when the payload is empty, as RetainedStore.h gives.
	// The write goes first: a failed write returns its status, and the RAM mirror is unchanged.
	ResultStatus Store(std::string_view topic, std::span<const uint8> payload, QualityOfService quality) {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return ResultStatus::noInit;
		}

		// A key that the database cannot hold is refused before anything else. Such a topic has no message in RAM, since Load and Store keep only keys
		// that fit.
		if (topic.size() + 1U > database.MaximumKeyBytes()) {
			return ResultStatus::outOfRange;
		}

		const std::size_t count = memoryStore.GetCount();
		const bool held = FindIndex(topic) < count;
		RetainedWrite write = RetainedWrite::none;
		if (topic.size() > MaxTopicLength || payload.size() > MaxPayloadBytes || payload.empty()) {
			// A refused message (outOfRange) or a removal (an empty payload). The topic's message goes only when it has one.
			write = held ? RetainedWrite::remove : RetainedWrite::none;
		} else if (held) {
			write = RetainedWrite::update;
		} else if (count >= Count) {
			return ResultStatus::filled;
		} else {
			write = RetainedWrite::update;
		}

		if (write != RetainedWrite::none) {
			const ResultStatus written = WriteRecord(topic, payload, quality, write);
			if (written != ResultStatus::ok) {
				RecordFailure(written);
				return written;
			}
		}

		return memoryStore.Store(topic, payload, quality);
	}


	std::size_t GetCount() const {
		return memoryStore.GetCount();
	}


	// The message at index, for an index below GetCount(). Its views are valid until the next Store or Clear.
	RetainedMessage Get(std::size_t index) const {
		return memoryStore.Get(index);
	}


	// Removes every message in one batch that deletes their keys. A store with no message writes nothing.
	void Clear() {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return;
		}

		const std::size_t count = memoryStore.GetCount();
		if (count == 0U) {
			return;
		}

		const ResultStatus written = WriteBatch([&](EBDB::TreeId tree) -> ResultStatus {
			std::array<uint8, maximumKeyBytes> key{};
			for (std::size_t index = 0U; index < count; index++) {
				const std::size_t keyLength = KeyOf(memoryStore.Get(index).topic, key);
				const ResultStatus deleted = DeleteRow(tree, std::span<const uint8>(key).first(keyLength));
				if (deleted != ResultStatus::ok) {
					return deleted;
				}
			}

			return ResultStatus::ok;
		});
		if (written != ResultStatus::ok) {
			RecordFailure(written);
			return;
		}

		memoryStore.Clear();
	}


private:
	// Keeps the status of the first failed write. Load clears it.
	void RecordFailure(ResultStatus status) {
		if (persistenceStatus == ResultStatus::ok) {
			persistenceStatus = status;
		}
	}


	// The index of the message whose topic is equal to topic, or the count when there is none.
	std::size_t FindIndex(std::string_view topic) const {
		const std::size_t count = memoryStore.GetCount();
		for (std::size_t index = 0U; index < count; index++) {
			if (memoryStore.Get(index).topic == topic) {
				return index;
			}
		}

		return count;
	}


	// Writes the record of one change: the update of the topic's key, or the deletion of it. The value is the quality and the payload.
	ResultStatus WriteRecord(std::string_view topic, std::span<const uint8> payload, QualityOfService quality, RetainedWrite write) {
		std::array<uint8, maximumKeyBytes> key{};
		const std::span<const uint8> keyView = std::span<const uint8>(key).first(KeyOf(topic, key));
		if (write == RetainedWrite::remove) {
			return WriteBatch([&](EBDB::TreeId tree) -> ResultStatus {
				return DeleteRow(tree, keyView);
			});
		}

		std::array<uint8, maximumValueBytes> value{};
		value[0] = static_cast<uint8>(quality);
		std::ranges::copy(payload, std::span<uint8>(value).subspan(1U).begin());
		const std::span<const uint8> valueView = std::span<const uint8>(value).first(1U + payload.size());
		return WriteBatch([&](EBDB::TreeId tree) -> ResultStatus {
			return database.Update(tree, keyView, valueView);
		});
	}


	// Runs one batch: opens it, finds the tree (or creates it, with its version key), runs the operation, and commits. A failure aborts the batch,
	// so the database is as it was before the call.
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

		const std::array<uint8, 1> versionKey = { ebdbRetainedVersionKey };
		const std::array<uint8, 1> versionValue = { ebdbRetainedFormatVersion };
		const ResultStatus versioned = database.Insert(created.Value(), versionKey, versionValue);
		if (versioned != ResultStatus::ok) {
			return versioned;
		}

		return created.Value();
	}


	ResultStatus DeleteRow(EBDB::TreeId tree, std::span<const uint8> key) {
		Result<bool> deleted = database.Delete(tree, key);
		if (!deleted.IsOk()) {
			return deleted.Error();
		}

		return ResultStatus::ok;
	}


	// Reads the tree into the RAM mirror. It is called by Load after the mirror is cleared.
	ResultStatus ReadTree() {
		Result<EBDB::TreeId> tree = database.FindTree(treeName);
		if (!tree.IsOk()) {
			// A tree that does not exist yet is an empty store.
			if (tree.Error() == ResultStatus::notFound) {
				return ResultStatus::ok;
			}

			return tree.Error();
		}

		const std::array<uint8, 1> versionKey = { ebdbRetainedVersionKey };
		std::array<uint8, 1> version{};
		Result<std::size_t> versionLength = database.Find(tree.Value(), versionKey, version);
		if (!versionLength.IsOk()) {
			return versionLength.Error() == ResultStatus::notFound ? ResultStatus::dataCorrupted : versionLength.Error();
		}

		if (versionLength.Value() != 1U || version[0] != ebdbRetainedFormatVersion) {
			return ResultStatus::notSupported;
		}

		return LoadMessages(tree.Value());
	}


	// Reads the messages in key order, which is the byte order of their topics, and adds each one to the RAM mirror.
	ResultStatus LoadMessages(EBDB::TreeId tree) {
		const std::array<uint8, 1> startKey = { ebdbRetainedKeyPrefix };
		const std::array<uint8, 1> endKey = { static_cast<uint8>(ebdbRetainedKeyPrefix + 1U) };
		Result<EBDB::Cursor> cursor = database.OpenCursor(tree, startKey, std::span<const uint8>(endKey), cursorWorkspace);
		if (!cursor.IsOk()) {
			return cursor.Error();
		}

		std::array<uint8, maximumKeyBytes> keyBuffer{};
		std::array<uint8, maximumValueBytes> valueBuffer{};
		while (true) {
			Result<std::optional<EBDB::CursorRow>> row = cursor->Next(keyBuffer, valueBuffer);
			if (!row.IsOk()) {
				// A key or a value longer than its buffer fails with invalidArgument, which is a topic or a payload the store does not hold.
				return row.Error() == ResultStatus::invalidArgument ? ResultStatus::outOfRange : row.Error();
			}

			if (!row.Value().has_value()) {
				return ResultStatus::ok;
			}

			const EBDB::CursorRow& found = *row.Value();
			if (found.keyLength == 0U || found.valueLength == 0U || valueBuffer[0] > static_cast<uint8>(QualityOfService::ExactlyOnce)) {
				return ResultStatus::dataCorrupted;
			}

			const std::string_view topic(reinterpret_cast<const char*>(keyBuffer.data() + 1U), found.keyLength - 1U);
			const std::span<const uint8> payload = std::span<const uint8>(valueBuffer).subspan(1U, found.valueLength - 1U);
			const ResultStatus added = memoryStore.Store(topic, payload, static_cast<QualityOfService>(valueBuffer[0]));
			if (added != ResultStatus::ok) {
				return added;
			}
		}
	}


	// The key of a topic: the prefix, then the topic's bytes. It writes into key and returns the key's length.
	static std::size_t KeyOf(std::string_view topic, std::span<uint8> key) {
		key[0] = ebdbRetainedKeyPrefix;
		for (std::size_t index = 0U; index < topic.size(); index++) {
			key[1U + index] = static_cast<uint8>(topic[index]);
		}

		return 1U + topic.size();
	}
};


static_assert(RetainedStore<EbdbRetainedStore<1U, 1U, 1U>>, "MQTT: EbdbRetainedStore must satisfy Mqtt::RetainedStore");


}
