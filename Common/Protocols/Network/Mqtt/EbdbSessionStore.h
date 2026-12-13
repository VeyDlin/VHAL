#pragma once
// The EBDB session store of the MQTT client (ClientSessionStore.h). The outbound entries that wait for their acknowledgement, and the
// inbound identifiers of QoS 2, are kept in an EBDB tree (Utilities/Database/Ebdb/Database.h), so that a session resumes after a reboot
// (MQTT 3.1.1 sections 3.1.2.4 and 4.4). This header includes EBDB, and the MQTT headers do not include this header. So only a program that
// includes it and names the store in SessionStore<EbdbSessionStore<...>>() compiles EBDB.
//
// How it works. The store holds a MemorySessionStore with the same capacities, by composition, and serves every read from it, so the views
// of GetOutbound follow the rules of ClientSessionStore.h. Every change is also written to EBDB in one batch per change, before the call
// returns: AddOutbound, SetOutboundState, RemoveOutbound, AddInbound, RemoveInbound, Clear and SetIdentity. The store keeps the session, so
// keepsSession is true.
//
// Construction and Load. The constructor takes the database, the name of the tree and a cursor workspace of
// Database::CursorWorkspaceBytes() bytes, which must outlive the store (only Load uses it). The name is taken instead of a TreeId, because
// the store creates its tree on its first write, inside that batch, so the application only opens the database and names the tree. The
// name is a view that must stay valid for the store's life, as a string literal is. The application calls Load() before the client's first
// Connect. Load reads the tree into the RAM mirror: the identity key, the outbound entries in their order, and the inbound identifiers. The
// store is empty before a Load that succeeds, and a change before it returns noInit (or sets the persistence status to noInit), so the
// store never writes over a tree that it has not read. A client takes the store by value (Client.h, the constructor with a store), so the
// application builds the store, calls Load(), and then passes std::move(store) to the client.
//
// The layout of format version 1 (one tree; the keys are bytes; integers are big-endian):
//   key 0x00                 the identity key, 4 bytes (SetIdentity). It is absent until the first SetIdentity, and the identity is 0 then.
//   key 0x01 + sequence      an outbound entry; the sequence number is 4 bytes. The value is:
//                              offset 0, 2 bytes  the packet identifier
//                              offset 2, 1 byte   the quality (0, 1 or 2)
//                              offset 3, 1 byte   the state (OutboundState: 0, 1 or 2)
//                              offset 4, 1 byte   the retain flag (0 or 1)
//                              offset 5, 2 bytes  the topic length
//                              offset 7           the topic, then the payload up to the end of the value
//   key 0x02 + identifier    an inbound identifier of QoS 2; the identifier is 2 bytes. The value is empty.
//   key 0x03                 the format version, 1 byte, which is 1. It is written in the batch that creates the tree.
// Load refuses a format version that it does not know with notSupported, and a tree without a version key with dataCorrupted.
//
// The order (ClientSessionStore.h, rule 3). The sequence number of an outbound entry is one more than the one before it, so the keys of
// key 0x01 are in the order of AddOutbound, and the cursor gives the entries in that order. The numbers are kept in RAM next to their
// entries, in the order of the MemorySessionStore: RemoveOutbound moves the later numbers down with their entries. Load sets the next number
// to the highest one it found plus 1, or 1 when there is none, so a number is not used twice in a session. When the numbers are used up
// (after 2^32 - 1), AddOutbound returns filled. SetOutboundState rewrites the value under the entry's key, and RemoveOutbound deletes it.
//
// Clear deletes every outbound and inbound key, and keeps the identity key (ClientSessionStore.h, rule 8). It is one batch, so a store that
// holds many keys needs a commit that fits one segment (see the database's transactionTooLarge).
//
// Sizes and limits.
//   - A record takes at most maximumRecordBytes, which is 7 + 2 * messageBytes. The database's Config::maximumValueBytes must be at least
//     that; a larger value is refused by the database with invalidArgument. A value longer than Config::maximumInlineValueBytes is kept in
//     overflow pages (the database's Limits), so the inline limit does not bound the store, and messageBytes does.
//   - A key takes 5 bytes at most, so Config::maximumKeyBytes must be at least 5.
//   - An outbound topic and an outbound payload each take at most messageBytes bytes. A longer one returns outOfRange (rule 2) before anything
//     is written, from the RAM mirror.
//
// Write failures. A void member cannot report a failed write, so a failure sets the persistence status, which GetPersistenceStatus() gives.
// It keeps the status of the first failed write, and Load() clears it. The RAM state stays correct for this boot. AddOutbound and AddInbound
// return the status of their write. A failed write removes the entry from the RAM mirror again, and then the client reports the message as
// not accepted: Publish returns the error, and nothing is sent. The message was not stored, so it must not be sent without its record. A
// failed SetOutboundState, RemoveOutbound, RemoveInbound, Clear or SetIdentity leaves the database as it was before that call. A reboot shows
// it: a removal that failed comes back, and so does a state change that failed (the entry is in its earlier state, and a PUBLISH that is resent
// goes out with DUP 1). MQTT allows both, since a QoS 1 or QoS 2 message may be sent again.
//
// The flash cost. Each change is one database batch, which is one commit: AddOutbound, SetOutboundState, RemoveOutbound, AddInbound and
// RemoveInbound. A QoS 1 publish costs two batches: its AddOutbound when it is sent, and its RemoveOutbound when its PUBACK arrives. A QoS 2
// publish costs three: its AddOutbound, its SetOutboundState when its PUBREC arrives, and its RemoveOutbound when its PUBCOMP arrives. An
// inbound QoS 2 message costs two: its AddInbound, and its RemoveInbound when its PUBREL arrives.
#include <Protocols/Network/Mqtt/ClientSessionStore.h>
#include <Protocols/Network/Mqtt/MemorySessionStore.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Utilities/Database/Ebdb/Database.h>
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


// The bytes of a record before its topic and payload (the layout of format version 1 above).
inline constexpr std::size_t ebdbRecordHeaderBytes = 7U;

// The length of an outbound key: its prefix and its sequence number.
inline constexpr std::size_t ebdbOutboundKeyBytes = 5U;

// The length of an inbound key: its prefix and its identifier.
inline constexpr std::size_t ebdbInboundKeyBytes = 3U;

// The length of the identity value.
inline constexpr std::size_t ebdbIdentityBytes = 4U;

// The keys of the tree, and the format version that the store writes and reads.
inline constexpr uint8 ebdbIdentityKey = 0x00U;
inline constexpr uint8 ebdbOutboundPrefix = 0x01U;
inline constexpr uint8 ebdbInboundPrefix = 0x02U;
inline constexpr uint8 ebdbVersionKey = 0x03U;
inline constexpr uint8 ebdbFormatVersion = 1U;


// The session store on an EBDB tree. The three template arguments size the RAM mirror, as MemorySessionStore does, and messageBytes bounds
// the topic and the payload of an entry. See the header comment for the layout, the failure rules and the limits.
template <std::size_t outboundCount, std::size_t messageBytes, std::size_t inboundCount>
class EbdbSessionStore {
public:
	// The session is kept across a close with Clean Session 0, and across a reboot (ClientSessionStore.h, rule 7).
	static constexpr bool keepsSession = true;

	// The largest value of a record. The database's maximumValueBytes must reach it (see the header comment).
	static constexpr std::size_t maximumRecordBytes = ebdbRecordHeaderBytes + 2U * messageBytes;


private:
	using MemoryStoreType = MemorySessionStore<outboundCount, inboundCount, messageBytes, messageBytes>;

	Ebdb::Database& database;
	std::string_view treeName;
	std::span<uint8> cursorWorkspace;
	MemoryStoreType memoryStore;

	// The sequence number of each outbound entry, at the index that the entry has in memoryStore. RemoveOutbound moves the later numbers down
	// with their entries.
	std::array<uint32, outboundCount> outboundSequences{};

	// The sequence number of the next outbound entry. It is 0 when the numbers are used up.
	uint32 nextSequence = 1U;

	// The inbound identifiers that are held, at the first inboundTotal places. MemorySessionStore does not list them, and Clear needs them to
	// delete their keys.
	std::array<uint16, inboundCount> inboundIdentifiers{};
	std::size_t inboundTotal = 0U;

	// True after a Load that succeeded. Before it, every change is refused with noInit.
	bool loaded = false;

	// The status of the first write that failed, or ok. Load clears it.
	ResultStatus persistenceStatus = ResultStatus::ok;


public:
	// The store on the tree of this name in the database. It is empty until Load() succeeds.
	EbdbSessionStore(Ebdb::Database& databaseReference, std::string_view name, std::span<uint8> workspace) :
		database(databaseReference), treeName(name), cursorWorkspace(workspace) {
	}


	// Reads the tree into the RAM mirror. A tree that does not exist is an empty session. A tree with a format version that is not 1 is refused
	// with notSupported, and one with damaged keys or values with dataCorrupted. Call it before the first Connect of the client.
	ResultStatus Load() {
		memoryStore = MemoryStoreType();
		outboundSequences.fill(0U);
		nextSequence = 1U;
		inboundIdentifiers.fill(0U);
		inboundTotal = 0U;
		loaded = false;
		persistenceStatus = ResultStatus::ok;

		ResultStatus status = ReadTree();
		if (status != ResultStatus::ok) {
			RecordFailure(status);
			return status;
		}

		loaded = true;
		return ResultStatus::ok;
	}


	// The status of the first write that failed since the last Load, or ok. The void members of the store report their failures here, and the
	// RAM state stays correct for this boot.
	ResultStatus GetPersistenceStatus() const {
		return persistenceStatus;
	}


	// Takes a copy of the entry at the end of the order, and writes its record. Identifier 0, a held identifier, a topic or payload that is longer
	// than messageBytes, and a full store are refused by the RAM mirror, with nothing written. A failed write returns its status, and the entry is
	// not kept.
	ResultStatus AddOutbound(const OutboundEntry& entry) {
		return AddOutboundWithProperties(entry, std::span<const uint8>{});
	}


	// The same, for an MQTT 5.0 PUBLISH whose property block is propertyBlock. The record keeps the block before the payload, so the entry that
	// Load returns is the form a resend reads. The block and the payload together are bounded by messageBytes.
	ResultStatus AddOutboundWithProperties(const OutboundEntry& entry, std::span<const uint8> propertyBlock) {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return ResultStatus::noInit;
		}

		ResultStatus status = memoryStore.AddOutboundWithProperties(entry, propertyBlock);
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 sequence = nextSequence;
		if (sequence == 0U) {
			memoryStore.RemoveOutbound(entry.packetIdentifier);
			return ResultStatus::filled;
		}

		nextSequence = sequence + 1U;
		outboundSequences[memoryStore.GetOutboundCount() - 1U] = sequence;
		std::array<uint8, maximumRecordBytes> record{};
		const std::size_t length = EncodeRecord(entry, propertyBlock, record);
		const ResultStatus written = WriteBatch([&](Ebdb::TreeId tree) -> ResultStatus {
			return database.Insert(tree, OutboundKey(sequence), std::span<const uint8>(record).first(length));
		});
		if (written != ResultStatus::ok) {
			memoryStore.RemoveOutbound(entry.packetIdentifier);
			RecordFailure(written);
			return written;
		}

		return ResultStatus::ok;
	}


	std::optional<OutboundState> GetOutboundState(uint16 packetIdentifier) const {
		return memoryStore.GetOutboundState(packetIdentifier);
	}


	// Changes the state of the entry that holds packetIdentifier, and rewrites its record under the same key.
	void SetOutboundState(uint16 packetIdentifier, OutboundState state) {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return;
		}

		std::size_t index = FindOutboundIndex(packetIdentifier);
		if (index == memoryStore.GetOutboundCount()) {
			return;
		}

		memoryStore.SetOutboundState(packetIdentifier, state);
		const OutboundEntry entry = memoryStore.GetOutbound(index);
		std::array<uint8, maximumRecordBytes> record{};
		const std::size_t length = EncodeRecord(entry, std::span<const uint8>{}, record);
		const uint32 sequence = outboundSequences[index];
		const ResultStatus written = WriteBatch([&](Ebdb::TreeId tree) -> ResultStatus {
			return database.Update(tree, OutboundKey(sequence), std::span<const uint8>(record).first(length));
		});
		if (written != ResultStatus::ok) {
			RecordFailure(written);
		}
	}


	// Frees the entry that holds packetIdentifier, when one does, and deletes its key. The later entries keep their order.
	void RemoveOutbound(uint16 packetIdentifier) {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return;
		}

		const std::size_t count = memoryStore.GetOutboundCount();
		std::size_t index = FindOutboundIndex(packetIdentifier);
		if (index == count) {
			return;
		}

		const uint32 sequence = outboundSequences[index];
		for (std::size_t position = index; position + 1U < count; position++) {
			outboundSequences[position] = outboundSequences[position + 1U];
		}

		memoryStore.RemoveOutbound(packetIdentifier);
		const ResultStatus written = WriteBatch([&](Ebdb::TreeId tree) -> ResultStatus {
			return DeleteRow(tree, OutboundKey(sequence));
		});
		if (written != ResultStatus::ok) {
			RecordFailure(written);
		}
	}


	std::size_t GetOutboundCount() const {
		return memoryStore.GetOutboundCount();
	}


	// The entry at index, in the order of AddOutbound (ClientSessionStore.h, rule 3). Its views are valid until the next change.
	OutboundEntry GetOutbound(std::size_t index) const {
		return memoryStore.GetOutbound(index);
	}


	// Takes an inbound identifier of QoS 2 and writes its key. A held identifier and a full store are refused by the RAM mirror. A failed write
	// returns its status, and the identifier is not kept.
	ResultStatus AddInbound(uint16 packetIdentifier) {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return ResultStatus::noInit;
		}

		ResultStatus status = memoryStore.AddInbound(packetIdentifier);
		if (status != ResultStatus::ok) {
			return status;
		}

		const ResultStatus written = WriteBatch([&](Ebdb::TreeId tree) -> ResultStatus {
			return database.Insert(tree, InboundKey(packetIdentifier), std::span<const uint8>());
		});
		if (written != ResultStatus::ok) {
			memoryStore.RemoveInbound(packetIdentifier);
			RecordFailure(written);
			return written;
		}

		inboundIdentifiers[inboundTotal] = packetIdentifier;
		inboundTotal++;
		return ResultStatus::ok;
	}


	bool HasInbound(uint16 packetIdentifier) const {
		return memoryStore.HasInbound(packetIdentifier);
	}


	// Frees an inbound identifier that is held, and deletes its key.
	void RemoveInbound(uint16 packetIdentifier) {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return;
		}

		if (!memoryStore.HasInbound(packetIdentifier)) {
			return;
		}

		memoryStore.RemoveInbound(packetIdentifier);
		EraseInbound(packetIdentifier);
		const ResultStatus written = WriteBatch([&](Ebdb::TreeId tree) -> ResultStatus {
			return DeleteRow(tree, InboundKey(packetIdentifier));
		});
		if (written != ResultStatus::ok) {
			RecordFailure(written);
		}
	}


	// Removes every outbound and inbound entry, in one batch that deletes their keys. The identity key stays.
	void Clear() {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return;
		}

		const std::size_t outboundToDelete = memoryStore.GetOutboundCount();
		const std::array<uint32, outboundCount> sequencesToDelete = outboundSequences;
		const std::size_t inboundToDelete = inboundTotal;
		const std::array<uint16, inboundCount> identifiersToDelete = inboundIdentifiers;
		if (outboundToDelete == 0U && inboundToDelete == 0U) {
			return;
		}

		memoryStore.Clear();
		inboundTotal = 0U;
		const ResultStatus written = WriteBatch([&](Ebdb::TreeId tree) -> ResultStatus {
			for (std::size_t index = 0U; index < outboundToDelete; index++) {
				const ResultStatus deleted = DeleteRow(tree, OutboundKey(sequencesToDelete[index]));
				if (deleted != ResultStatus::ok) {
					return deleted;
				}
			}

			for (std::size_t index = 0U; index < inboundToDelete; index++) {
				const ResultStatus deleted = DeleteRow(tree, InboundKey(identifiersToDelete[index]));
				if (deleted != ResultStatus::ok) {
					return deleted;
				}
			}

			return ResultStatus::ok;
		});
		if (written != ResultStatus::ok) {
			RecordFailure(written);
		}
	}


	uint32 GetIdentity() const {
		return memoryStore.GetIdentity();
	}


	// Keeps the identity key of the session, and writes it under key 0x00.
	void SetIdentity(uint32 key) {
		if (!loaded) {
			RecordFailure(ResultStatus::noInit);
			return;
		}

		memoryStore.SetIdentity(key);
		std::array<uint8, ebdbIdentityBytes> value{};
		PutUint32(value, 0U, key);
		const std::array<uint8, 1> identityKey = { ebdbIdentityKey };
		const ResultStatus written = WriteBatch([&](Ebdb::TreeId tree) -> ResultStatus {
			return database.Update(tree, identityKey, value);
		});
		if (written != ResultStatus::ok) {
			RecordFailure(written);
		}
	}


private:
	// Keeps the status of the first failed write. Load clears it.
	void RecordFailure(ResultStatus status) {
		if (persistenceStatus == ResultStatus::ok) {
			persistenceStatus = status;
		}
	}


	// Runs one batch: opens it, finds the tree (or creates it, with its version key), runs the operation, and commits. A failure aborts the batch,
	// so the database is as it was before the call.
	template <typename Operation>
	ResultStatus WriteBatch(Operation&& operation) {
		const ResultStatus begun = database.Begin();
		if (begun != ResultStatus::ok) {
			return begun;
		}

		Result<Ebdb::TreeId> tree = ResolveTree();
		if (!tree.IsOk()) {
			database.Abort();
			return tree.Error();
		}

		const ResultStatus status = operation(tree.Value());
		if (status != ResultStatus::ok) {
			database.Abort();
			return status;
		}

		Result<Ebdb::CommitReceipt> committed = database.Commit();
		if (!committed.IsOk()) {
			database.Abort();
			return committed.Error();
		}

		return ResultStatus::ok;
	}


	// The tree of the store, found in the batch. A tree that does not exist yet is created with its format version, in the same batch.
	Result<Ebdb::TreeId> ResolveTree() {
		Result<Ebdb::TreeId> found = database.FindTree(treeName);
		if (found.IsOk()) {
			return found.Value();
		}

		if (found.Error() != ResultStatus::notFound) {
			return found.Error();
		}

		Result<Ebdb::TreeId> created = database.CreateTree(treeName, Ebdb::TreeKind::ordered);
		if (!created.IsOk()) {
			return created.Error();
		}

		const std::array<uint8, 1> versionKey = { ebdbVersionKey };
		const std::array<uint8, 1> versionValue = { ebdbFormatVersion };
		const ResultStatus versioned = database.Insert(created.Value(), versionKey, versionValue);
		if (versioned != ResultStatus::ok) {
			return versioned;
		}

		return created.Value();
	}


	ResultStatus DeleteRow(Ebdb::TreeId tree, std::span<const uint8> key) {
		Result<bool> deleted = database.Delete(tree, key);
		if (!deleted.IsOk()) {
			return deleted.Error();
		}

		return ResultStatus::ok;
	}


	// Reads the tree into the RAM mirror. It is called by Load after the mirror is cleared.
	ResultStatus ReadTree() {
		Result<Ebdb::TreeId> tree = database.FindTree(treeName);
		if (!tree.IsOk()) {
			// A tree that does not exist yet is an empty session.
			if (tree.Error() == ResultStatus::notFound) {
				return ResultStatus::ok;
			}

			return tree.Error();
		}

		const std::array<uint8, 1> versionKey = { ebdbVersionKey };
		std::array<uint8, 1> version{};
		Result<std::size_t> versionLength = database.Find(tree.Value(), versionKey, version);
		if (!versionLength.IsOk()) {
			return versionLength.Error() == ResultStatus::notFound ? ResultStatus::dataCorrupted : versionLength.Error();
		}

		if (versionLength.Value() != 1U || version[0] != ebdbFormatVersion) {
			return ResultStatus::notSupported;
		}

		const std::array<uint8, 1> identityKey = { ebdbIdentityKey };
		std::array<uint8, ebdbIdentityBytes> identity{};
		Result<std::size_t> identityLength = database.Find(tree.Value(), identityKey, identity);
		if (identityLength.IsOk()) {
			if (identityLength.Value() != ebdbIdentityBytes) {
				return ResultStatus::dataCorrupted;
			}

			memoryStore.SetIdentity(GetUint32(identity, 0U));
		} else if (identityLength.Error() != ResultStatus::notFound) {
			return identityLength.Error();
		}

		uint32 highestSequence = 0U;
		ResultStatus outbound = LoadOutbound(tree.Value(), highestSequence);
		if (outbound != ResultStatus::ok) {
			return outbound;
		}

		ResultStatus inbound = LoadInbound(tree.Value());
		if (inbound != ResultStatus::ok) {
			return inbound;
		}

		nextSequence = highestSequence == 0xFFFFFFFFU ? 0U : highestSequence + 1U;
		return ResultStatus::ok;
	}


	// Reads the outbound entries in key order, which is the order they were added, and gives the highest sequence number found.
	ResultStatus LoadOutbound(Ebdb::TreeId tree, uint32& highestSequence) {
		const std::array<uint8, 1> startKey = { ebdbOutboundPrefix };
		const std::array<uint8, 1> endKey = { ebdbInboundPrefix };
		Result<Ebdb::Cursor> cursor = database.OpenCursor(tree, startKey, std::span<const uint8>(endKey), cursorWorkspace);
		if (!cursor.IsOk()) {
			return cursor.Error();
		}

		std::array<uint8, ebdbOutboundKeyBytes> keyBuffer{};
		std::array<uint8, maximumRecordBytes> valueBuffer{};
		while (true) {
			Result<std::optional<Ebdb::CursorRow>> row = cursor->Next(keyBuffer, valueBuffer);
			if (!row.IsOk()) {
				return row.Error();
			}

			if (!row.Value().has_value()) {
				return ResultStatus::ok;
			}

			const Ebdb::CursorRow& found = *row.Value();
			if (found.keyLength != ebdbOutboundKeyBytes) {
				return ResultStatus::dataCorrupted;
			}

			OutboundEntry entry;
			const ResultStatus decoded = DecodeRecord(std::span<const uint8>(valueBuffer).first(found.valueLength), entry);
			if (decoded != ResultStatus::ok) {
				return decoded;
			}

			const ResultStatus added = memoryStore.AddOutbound(entry);
			if (added != ResultStatus::ok) {
				return added;
			}

			const uint32 sequence = GetUint32(keyBuffer, 1U);
			outboundSequences[memoryStore.GetOutboundCount() - 1U] = sequence;
			highestSequence = std::max(highestSequence, sequence);
		}
	}


	// Reads the inbound identifiers.
	ResultStatus LoadInbound(Ebdb::TreeId tree) {
		const std::array<uint8, 1> startKey = { ebdbInboundPrefix };
		const std::array<uint8, 1> endKey = { static_cast<uint8>(ebdbInboundPrefix + 1U) };
		Result<Ebdb::Cursor> cursor = database.OpenCursor(tree, startKey, std::span<const uint8>(endKey), cursorWorkspace);
		if (!cursor.IsOk()) {
			return cursor.Error();
		}

		std::array<uint8, ebdbInboundKeyBytes> keyBuffer{};
		std::array<uint8, 1> valueBuffer{};
		while (true) {
			Result<std::optional<Ebdb::CursorRow>> row = cursor->Next(keyBuffer, valueBuffer);
			if (!row.IsOk()) {
				return row.Error();
			}

			if (!row.Value().has_value()) {
				return ResultStatus::ok;
			}

			const Ebdb::CursorRow& found = *row.Value();
			if (found.keyLength != ebdbInboundKeyBytes || found.valueLength != 0U) {
				return ResultStatus::dataCorrupted;
			}

			const uint16 identifier = GetUint16(keyBuffer, 1U);
			const ResultStatus added = memoryStore.AddInbound(identifier);
			if (added != ResultStatus::ok) {
				return added;
			}

			inboundIdentifiers[inboundTotal] = identifier;
			inboundTotal++;
		}
	}


	// The index of the entry that holds packetIdentifier, or the count when none does.
	std::size_t FindOutboundIndex(uint16 packetIdentifier) const {
		const std::size_t count = memoryStore.GetOutboundCount();
		for (std::size_t index = 0U; index < count; index++) {
			if (memoryStore.GetOutbound(index).packetIdentifier == packetIdentifier) {
				return index;
			}
		}

		return count;
	}


	// Removes an identifier from the list of inbound identifiers. The last one takes its place.
	void EraseInbound(uint16 packetIdentifier) {
		for (std::size_t index = 0U; index < inboundTotal; index++) {
			if (inboundIdentifiers[index] == packetIdentifier) {
				inboundTotal--;
				inboundIdentifiers[index] = inboundIdentifiers[inboundTotal];
				inboundIdentifiers[inboundTotal] = 0U;
				return;
			}
		}
	}


	// The record of an entry, written into record, with the property block (empty for MQTT 3.1.1) before the entry's payload. It returns the record's
	// length. record holds at least maximumRecordBytes bytes, and the entry and the block are within messageBytes, as the RAM mirror checked.
	static std::size_t EncodeRecord(const OutboundEntry& entry, std::span<const uint8> propertyBlock, std::span<uint8> record) {
		PutUint16(record, 0U, entry.packetIdentifier);
		record[2] = static_cast<uint8>(entry.quality);
		record[3] = static_cast<uint8>(entry.state);
		record[4] = static_cast<uint8>(entry.retain ? 1U : 0U);
		PutUint16(record, 5U, static_cast<uint16>(entry.topic.size()));
		for (std::size_t index = 0U; index < entry.topic.size(); index++) {
			record[ebdbRecordHeaderBytes + index] = static_cast<uint8>(entry.topic[index]);
		}

		const std::size_t blockStart = ebdbRecordHeaderBytes + entry.topic.size();
		std::ranges::copy(propertyBlock, record.subspan(blockStart).begin());
		std::ranges::copy(entry.payload, record.subspan(blockStart + propertyBlock.size()).begin());
		return blockStart + propertyBlock.size() + entry.payload.size();
	}


	// The entry of a record. Its topic and payload are views of value, so the caller copies them before value changes. A record with a value
	// the format does not allow is dataCorrupted.
	static ResultStatus DecodeRecord(std::span<const uint8> value, OutboundEntry& entry) {
		if (value.size() < ebdbRecordHeaderBytes) {
			return ResultStatus::dataCorrupted;
		}

		const std::size_t topicLength = GetUint16(value, 5U);
		if (topicLength > value.size() - ebdbRecordHeaderBytes) {
			return ResultStatus::dataCorrupted;
		}

		if (value[2] > static_cast<uint8>(QualityOfService::ExactlyOnce) || value[3] > static_cast<uint8>(OutboundState::AwaitingComplete) ||
			value[4] > 1U) {
			return ResultStatus::dataCorrupted;
		}

		entry.packetIdentifier = GetUint16(value, 0U);
		entry.quality = static_cast<QualityOfService>(value[2]);
		entry.state = static_cast<OutboundState>(value[3]);
		entry.retain = value[4] == 1U;
		entry.topic = std::string_view(reinterpret_cast<const char*>(value.data() + ebdbRecordHeaderBytes), topicLength);
		entry.payload = value.subspan(ebdbRecordHeaderBytes + topicLength);
		return ResultStatus::ok;
	}


	static std::array<uint8, ebdbOutboundKeyBytes> OutboundKey(uint32 sequence) {
		std::array<uint8, ebdbOutboundKeyBytes> key{};
		key[0] = ebdbOutboundPrefix;
		PutUint32(key, 1U, sequence);
		return key;
	}


	static std::array<uint8, ebdbInboundKeyBytes> InboundKey(uint16 identifier) {
		std::array<uint8, ebdbInboundKeyBytes> key{};
		key[0] = ebdbInboundPrefix;
		PutUint16(key, 1U, identifier);
		return key;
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


}
