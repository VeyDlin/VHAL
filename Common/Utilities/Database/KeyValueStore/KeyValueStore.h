#pragma once
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <Utilities/Checksum/Crc/Preset/Crc16CcittFalse.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <limits>
#include <span>
#include <type_traits>


// The compile-time check of the payload bound: a record's length is a 16-bit field, so a payload holds 1 to 65535 bytes.
template<uint32 MaxPayload>
constexpr bool KeyValueStorePayloadChecked() {
	Require<"KeyValueStore: MaxPayload is outside 1 to 65535 bytes: a record's length is a 16-bit field">(
		MaxPayload >= 1 && MaxPayload <= 65535);
	return true;
}


// An append-only store of records (key, payload) over the erase units of an IRawFlash, with group writes. The latest
// committed record of a key wins, and a remove is a record of length 0. The store is power-safe: after a power cut at any byte, and a
// reboot that runs Init, each key reads its old value or its new one. A record is committed only when its marker and its CRC hold, and
// a unit becomes the active one only after its copy of the live records is complete.
//
// The store covers the whole part: its capacity is split into erase units of geometry.eraseSize, and at least two are needed. The
// address unit must be one byte (NOR-shaped parts). The write unit is a power of two up to 16, and it divides the erase unit and the
// program unit. A record is padded to a whole write unit, and the write unit is programmed once after its erase, so the same code is
// correct under both rewrite rules.
//
// Unit layout: a header of the first write unit or of 8 bytes, whichever is larger. The header is a magic byte, a format version, a
// 32-bit sequence number and a CRC-16 of the first six bytes. Records follow it. A record is a key of sizeof(Key) bytes, a 16-bit
// length, a CRC-16 of the key, the length and the payload, a 16-bit marker, then the payload, padded to the write unit. The record
// header is sizeof(Key) + 6 bytes: 7, 8 or 10 for a uint8, uint16 or uint32 key. A unit whose copy is complete ends with a copy-complete
// record (a reserved key, length 0). Compaction writes it last.
//
// Groups: WriteGroup writes several records as one. Every record of a group but the last has the member marker, 0x5AA5, and the last
// has the commit marker, 0xA55A. A group is committed when its last record holds and no record of it is damaged, so a power cut in the
// middle of a group leaves none of its records visible. A single Write is a group of one, and its bytes are those of a commit record.
//
// The unit and record format is the same for every write, since a single Write is a group of one: a region written only by single writes
// holds commit records alone, and it is read as groups of one.
//
// Compaction erases the next unit in turn, writes its header with the next sequence number, copies the latest committed record of each
// live key, and writes the copy-complete record. The old unit stays complete until then. Init finds the valid unit with the highest
// sequence. If that unit is complete it is the active one. If not, the copy did not finish, so Init erases it and copies again from the
// newest complete unit.
//
// A record that fails its CRC drops the group it belongs to. A header that is neither erased nor a record of this format stops the scan
// of its unit, and the next write compacts first. A group that is still open at the erased space of its unit is torn, and the next write
// compacts first too. Remove writes a tombstone (length 0).
//
// Context: thread context only, like every IRawFlash. Every operation may block for the part's waits: a write that compacts erases one
// unit, and then copies the live records, so its blocking time is the erase, plus the copies, plus the read-back of each record.
// Key is the type of a key, and the width of its field in the record header: uint8, uint16 (the default) or uint32.
template<uint32 MaxPayload, typename Key = uint16>
class KeyValueStore {
public:
	using KeyType = Key;


	// The 16 keys from this one to the largest value of Key are reserved for the store: Write, WriteGroup, Read and Remove refuse them.
	// The copy-complete record has the first of them. The default key gives 0xFFF0, so the default is the same on the flash as before.
	static constexpr Key FirstReservedKey = static_cast<Key>(std::numeric_limits<Key>::max() - 15);


	// One record of a group: its key, and its payload. The payload must stay valid until the WriteGroup call that takes it returns.
	struct GroupItem {
		Key key = 0;
		std::span<const uint8> payload;
	};


private:
	static_assert(std::is_same_v<Key, uint8> || std::is_same_v<Key, uint16> || std::is_same_v<Key, uint32>,
		"KeyValueStore: Key must be uint8, uint16 or uint32");
	static_assert(KeyValueStorePayloadChecked<MaxPayload>(), "KeyValueStore: MaxPayload is outside 1 to 65535 bytes");
	static constexpr uint32 KeyBytes = sizeof(Key);
	static constexpr uint32 LengthOffset = KeyBytes;
	static constexpr uint32 CrcOffset = KeyBytes + 2;
	static constexpr uint32 MarkerOffset = KeyBytes + 4;
	static constexpr uint32 RecordHeaderBytes = KeyBytes + 6;
	static constexpr uint16 RecordMarker = 0xA55A;
	static constexpr uint16 MemberMarker = 0x5AA5;
	static constexpr Key CopyCompleteKey = FirstReservedKey;
	static constexpr uint8 UnitMagic = 0xA5;
	static constexpr uint8 UnitVersion = 1;
	static constexpr uint32 MaxWriteUnit = 16;
	static constexpr uint32 UnitHeaderBytes = 8;
	static constexpr uint32 MinimumHeader = UnitHeaderBytes;
	static constexpr uint32 OperationTimeoutMs = 5000;
	static constexpr uint32 NoUnit = 0xFFFFFFFFU;
	static constexpr uint32 RecordBufferBytes = RecordHeaderBytes + MaxPayload + MaxWriteUnit - 1;

	using RecordBuffer = std::array<uint8, RecordBufferBytes>;

	// What a scan finds at an offset of a unit.
	enum class EntryKind : uint8 {
		end,             // The erased header of the free space, so the records end here.
		record,          // A record with the commit marker whose CRC holds. It commits its group.
		member,          // A record with the member marker whose CRC holds. The group goes on after it.
		damagedRecord,   // A commit record whose CRC fails. It ends its group, which is then dropped.
		damagedMember,   // A member record whose CRC fails. Its group is dropped at its commit record.
		broken           // A header that is neither erased nor a record of this format. The unit is closed here.
	};

	// The result of scanning a unit: where its records end, whether the scan stopped at a broken header, and whether its copy
	// completed.
	struct UnitSummary {
		uint32 end = 0;
		bool closed = false;
		bool complete = false;
	};

	// One group, as ReadGroup finds it. The group runs from begin to end, its last record is at the end of it, and committed tells
	// whether the group took effect. For a stop of end or broken, end is the offset of that entry, and the group holds no commit.
	struct GroupSummary {
		uint32 begin = 0;
		uint32 end = 0;
		EntryKind stop = EntryKind::end;
		bool committed = false;
		Key key = 0;
		uint16 length = 0;
	};

	IRawFlash* flash = nullptr;
	uint32 unitSize = 0;
	uint32 unitCount = 0;
	uint32 writeUnit = 1;
	uint32 programSize = 0;
	uint32 headerSize = MinimumHeader;
	uint32 roomBytes = 0;
	uint32 activeUnit = 0;
	uint32 activeSequence = 0;
	uint32 writePosition = 0;
	bool configured = false;
	bool closed = false;
	bool ready = false;


public:
	// The bytes of a record of payloadBytes on a write unit: its header, then its payload, padded to the write unit. It is 0 for a write
	// unit of 0.
	static uint32 RecordBytes(uint32 payloadBytes, uint32 writeUnit) {
		if (writeUnit == 0) {
			return 0;
		}

		return (RecordHeaderBytes + payloadBytes + writeUnit - 1) / writeUnit * writeUnit;
	}


	// The bytes of an erase unit that records can use: the unit less its header and its copy-complete record. It is 0 when the geometry
	// has no write unit, or when the header and the copy-complete record do not fit.
	static uint32 UnitRoom(const RawFlashGeometry& geometry) {
		if (geometry.writeUnit == 0) {
			return 0;
		}

		uint32 header = geometry.writeUnit > MinimumHeader ? geometry.writeUnit : MinimumHeader;
		uint32 used = header + RecordBytes(0, geometry.writeUnit);
		return geometry.eraseSize > used ? geometry.eraseSize - used : 0;
	}


	// Attaches the store to a part and recovers it. The part must be initialised. Returns invalidParameter when the geometry does not
	// suit the store, or when a record of MaxPayload bytes and the copy-complete record do not fit in one erase unit with its header.
	ResultStatus Init(IRawFlash& part) {
		ready = false;
		configured = false;

		RawFlashGeometry geometry = part.GetGeometry();
		if (geometry.capacity == 0) {
			return ResultStatus::noInit;
		}

		ResultStatus status = Configure(part, geometry);
		if (status != ResultStatus::ok) {
			return status;
		}

		bool found = false;
		uint32 newest = NoUnit;
		uint32 newestSequence = 0;

		for (uint32 unit = 0; unit < unitCount; unit++) {
			bool valid = false;
			uint32 sequence = 0;
			status = ReadUnitSequence(unit, valid, sequence);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (valid && (!found || sequence > newestSequence)) {
				found = true;
				newest = unit;
				newestSequence = sequence;
			}
		}

		RecordBuffer buffer{};
		UnitSummary summary;

		if (!found) {
			return CreateFirstUnit();
		}

		status = ScanUnit(newest, summary, buffer);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (summary.complete) {
			Activate(newest, newestSequence, summary);
			ready = true;
			return ResultStatus::ok;
		}

		// The newest unit did not finish its copy. Its source is the newest other unit, which is complete.
		uint32 source = NoUnit;
		uint32 sourceSequence = 0;

		for (uint32 unit = 0; unit < unitCount; unit++) {
			bool valid = false;
			uint32 sequence = 0;
			status = ReadUnitSequence(unit, valid, sequence);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (valid && unit != newest && (source == NoUnit || sequence > sourceSequence)) {
				source = unit;
				sourceSequence = sequence;
			}
		}

		if (source == NoUnit) {
			return CreateFirstUnit();
		}

		UnitSummary sourceSummary;
		status = ScanUnit(source, sourceSummary, buffer);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!sourceSummary.complete) {
			return ResultStatus::dataCorrupted;
		}

		status = BuildUnit(newest, source, sourceSequence + 1, summary);
		if (status == ResultStatus::ok) {
			Activate(newest, sourceSequence + 1, summary);
			ready = true;
			return ResultStatus::ok;
		}

		if (status != ResultStatus::filled) {
			return status;
		}

		// The copy does not fit, so the unfinished unit is erased and the complete source stays the active unit.
		status = EraseUnit(newest);
		if (status != ResultStatus::ok) {
			return status;
		}

		Activate(source, sourceSequence, sourceSummary);
		ready = true;
		return ResultStatus::ok;
	}


	// Stores payload under key, replacing the value of the key. The payload holds 1 to MaxPayload bytes. Returns invalidParameter for a
	// reserved key or a payload of the wrong size, and filled when the live records and this one do not fit in one erase unit.
	ResultStatus Write(Key key, std::span<const uint8> payload) {
		if (!ready) {
			return ResultStatus::noInit;
		}

		GroupItem item;
		item.key = key;
		item.payload = payload;

		auto single = [&item](uint32 index) -> GroupItem {
			(void)index;
			return item;
		};

		return AppendGroup(1, single, false);
	}


	// Writes count records as one group, so that after a power cut either all of them or none is visible. source(index) gives the key and
	// the payload of record index, and it is called twice for each index, so it must return the same item both times. The group is
	// written into the active unit whole, or the store compacts first. Returns invalidParameter for a count of 0, a reserved key, or a
	// payload that is empty or longer than MaxPayload, and filled when the group does not fit in one erase unit. A refused group writes
	// nothing.
	template<typename Source>
	ResultStatus WriteGroup(uint32 count, Source&& source) {
		if (!ready) {
			return ResultStatus::noInit;
		}

		return AppendGroup(count, source, false);
	}


	// Reads the value of key into data and sets length to its size. Returns notFound when the key has no value, and outOfRange when
	// data is smaller than the value; length is then set, so the caller can resize.
	ResultStatus Read(Key key, std::span<uint8> data, uint32& length) {
		length = 0;

		if (!ready) {
			return ResultStatus::noInit;
		}

		if (key >= FirstReservedKey) {
			return ResultStatus::invalidParameter;
		}

		RecordBuffer buffer{};
		bool found = false;
		uint32 foundOffset = 0;
		uint16 foundLength = 0;
		ResultStatus status = FindLatest(activeUnit, key, buffer, found, foundOffset, foundLength);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!found || foundLength == 0) {
			return ResultStatus::notFound;
		}

		length = foundLength;
		if (foundLength > data.size()) {
			return ResultStatus::outOfRange;
		}

		EntryKind kind = EntryKind::end;
		Key entryKey = 0;
		uint16 entryLength = 0;
		status = ReadEntry(activeUnit, foundOffset, buffer, kind, entryKey, entryLength);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (kind != EntryKind::record && kind != EntryKind::member) {
			return ResultStatus::crcError;
		}

		for (uint32 index = 0; index < foundLength; index++) {
			data[index] = buffer[RecordHeaderBytes + index];
		}

		return ResultStatus::ok;
	}


	// Removes the value of key. The remove is a tombstone record, so it is also a write that can compact.
	ResultStatus Remove(Key key) {
		if (!ready) {
			return ResultStatus::noInit;
		}

		GroupItem item;
		item.key = key;

		auto tombstone = [&item](uint32 index) -> GroupItem {
			(void)index;
			return item;
		};

		return AppendGroup(1, tombstone, true);
	}


	// Calls callback(key, payload) once for each live key, with its latest value. The payload is valid only during the call, and the
	// callback must not call the store.
	template<typename Callback>
	ResultStatus ForEach(Callback&& callback) {
		if (!ready) {
			return ResultStatus::noInit;
		}

		RecordBuffer buffer{};

		return VisitCommitted(activeUnit, buffer, [&](uint32 offset, Key key, uint16 length) -> ResultStatus {
			if (length == 0) {
				return ResultStatus::ok;
			}

			bool found = false;
			uint32 latest = 0;
			uint16 latestLength = 0;
			ResultStatus status = FindLatest(activeUnit, key, buffer, found, latest, latestLength);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (!found || latest != offset) {
				return ResultStatus::ok;
			}

			EntryKind kind = EntryKind::end;
			Key entryKey = 0;
			uint16 entryLength = 0;
			status = ReadEntry(activeUnit, offset, buffer, kind, entryKey, entryLength);
			if (status != ResultStatus::ok) {
				return status;
			}

			callback(key, std::span<const uint8>(buffer.data() + RecordHeaderBytes, length));
			return ResultStatus::ok;
		});
	}


	// Erases every unit and starts an empty store. A power cut during Format leaves the store as it was, or empty.
	ResultStatus Format() {
		if (!configured) {
			return ResultStatus::noInit;
		}

		ready = false;

		for (uint32 unit = 0; unit < unitCount; unit++) {
			ResultStatus status = EraseUnit(unit);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return CreateFirstUnit();
	}


private:
	static uint16 LoadUint16(const uint8* bytes) {
		return static_cast<uint16>(static_cast<uint32>(bytes[0]) | (static_cast<uint32>(bytes[1]) << 8));
	}


	static uint32 LoadUint32(const uint8* bytes) {
		return static_cast<uint32>(bytes[0]) | (static_cast<uint32>(bytes[1]) << 8) | (static_cast<uint32>(bytes[2]) << 16) |
			(static_cast<uint32>(bytes[3]) << 24);
	}


	static void StoreUint16(uint8* bytes, uint16 value) {
		bytes[0] = static_cast<uint8>(value & 0xFFU);
		bytes[1] = static_cast<uint8>(value >> 8);
	}


	static void StoreUint32(uint8* bytes, uint32 value) {
		bytes[0] = static_cast<uint8>(value & 0xFFU);
		bytes[1] = static_cast<uint8>((value >> 8) & 0xFFU);
		bytes[2] = static_cast<uint8>((value >> 16) & 0xFFU);
		bytes[3] = static_cast<uint8>(value >> 24);
	}


	// The key field, little-endian and byte by byte, so no load of it is wider than a byte: the field may start at any offset.
	static Key LoadKey(const uint8* bytes) {
		uint32 value = 0;
		for (uint32 index = 0; index < KeyBytes; index++) {
			value |= static_cast<uint32>(bytes[index]) << (8 * index);
		}

		return static_cast<Key>(value);
	}


	static void StoreKey(uint8* bytes, Key value) {
		for (uint32 index = 0; index < KeyBytes; index++) {
			bytes[index] = static_cast<uint8>((static_cast<uint32>(value) >> (8 * index)) & 0xFFU);
		}
	}


	static bool IsErased(const uint8* bytes, uint32 count) {
		for (uint32 index = 0; index < count; index++) {
			if (bytes[index] != 0xFF) {
				return false;
			}
		}

		return true;
	}


	// The CRC of a record: its key and length, then its payload. The CRC field itself is not covered.
	static uint16 RecordCrc(const uint8* record, uint32 length) {
		Checksum::Crc16CcittFalse crc;
		crc.Add(std::span<const uint8>(record, LengthOffset + 2));
		crc.Add(std::span<const uint8>(record + RecordHeaderBytes, length));
		return crc.Get();
	}


	// The size of a record or header padded to the write unit.
	uint32 PaddedSize(uint32 bytes) const {
		return (bytes + writeUnit - 1) / writeUnit * writeUnit;
	}


	uint32 UnitBase(uint32 unit) const {
		return unit * unitSize;
	}


	// Checks the geometry and keeps its sizes. Any refusal is invalidParameter, and the part is not used.
	ResultStatus Configure(IRawFlash& part, const RawFlashGeometry& geometry) {
		if (geometry.addressUnit != 1 || geometry.eraseSize == 0 || geometry.programSize == 0) {
			return ResultStatus::invalidParameter;
		}

		if (geometry.capacity % geometry.eraseSize != 0 || geometry.capacity > 0xFFFFFFFFULL) {
			return ResultStatus::invalidParameter;
		}

		uint64 units = geometry.capacity / geometry.eraseSize;
		if (units < 2) {
			return ResultStatus::invalidParameter;
		}

		uint32 unit = geometry.writeUnit;
		if (unit == 0 || unit > MaxWriteUnit || (unit & (unit - 1)) != 0) {
			return ResultStatus::invalidParameter;
		}

		if (geometry.eraseSize % unit != 0 || geometry.programSize % unit != 0) {
			return ResultStatus::invalidParameter;
		}

		uint32 header = unit > MinimumHeader ? unit : MinimumHeader;
		uint32 record = RecordBytes(MaxPayload, unit);

		// The header, the copy-complete record and one record of MaxPayload fit in one erase unit.
		uint32 room = UnitRoom(geometry);
		if (header > geometry.eraseSize || room < record) {
			return ResultStatus::invalidParameter;
		}

		flash = &part;
		unitSize = geometry.eraseSize;
		unitCount = static_cast<uint32>(units);
		writeUnit = unit;
		programSize = geometry.programSize;
		headerSize = header;
		roomBytes = room;
		configured = true;
		return ResultStatus::ok;
	}


	// Starts the store with a unit of sequence 1, after the units are erased. Used by Init when there is no store, and by Format.
	ResultStatus CreateFirstUnit() {
		UnitSummary summary;
		ResultStatus status = BuildUnit(0, NoUnit, 1, summary);
		if (status != ResultStatus::ok) {
			return status;
		}

		Activate(0, 1, summary);
		ready = true;
		return ResultStatus::ok;
	}


	void Activate(uint32 unit, uint32 sequence, const UnitSummary& summary) {
		activeUnit = unit;
		activeSequence = sequence;
		writePosition = summary.end;
		closed = summary.closed;
	}


	ResultStatus ReadBytes(uint32 unit, uint32 offset, std::span<uint8> data) {
		return flash->Read(RawFlashAddress{UnitBase(unit) + offset, 0}, data);
	}


	ResultStatus EraseUnit(uint32 unit) {
		ResultStatus status = flash->Erase(RawFlashAddress{UnitBase(unit), 0});
		if (status != ResultStatus::ok) {
			return status;
		}

		return flash->WaitReady(OperationTimeoutMs);
	}


	// Programs data at offset of a unit. The program is split at the program units of the part, and each piece is ended with WaitReady.
	ResultStatus ProgramBytes(uint32 unit, uint32 offset, const uint8* data, uint32 size) {
		uint32 done = 0;

		while (done < size) {
			uint32 address = UnitBase(unit) + offset + done;
			uint32 room = programSize - address % programSize;
			uint32 remaining = size - done;
			uint32 chunk = room < remaining ? room : remaining;

			ResultStatus status = flash->Program(RawFlashAddress{address, 0}, std::span<const uint8>(data + done, chunk));
			if (status != ResultStatus::ok) {
				return status;
			}

			status = flash->WaitReady(OperationTimeoutMs);
			if (status != ResultStatus::ok) {
				return status;
			}

			done += chunk;
		}

		return ResultStatus::ok;
	}


	// Reads the first eight bytes of a unit and checks the unit header. A valid unit has its sequence number.
	ResultStatus ReadUnitSequence(uint32 unit, bool& valid, uint32& sequence) {
		std::array<uint8, UnitHeaderBytes> header{};
		ResultStatus status = ReadBytes(unit, 0, std::span<uint8>(header));
		if (status != ResultStatus::ok) {
			return status;
		}

		uint16 expected = Checksum::Crc16CcittFalse::Calculate(std::span<const uint8>(header.data(), 6));
		valid = header[0] == UnitMagic && header[1] == UnitVersion && LoadUint16(header.data() + 6) == expected;
		sequence = LoadUint32(header.data() + 2);
		return ResultStatus::ok;
	}


	// Programs the unit header, padded with erased bytes to the header size. The unit is erased before this.
	ResultStatus ProgramUnitHeader(uint32 unit, uint32 sequence) {
		std::array<uint8, MaxWriteUnit> header{};
		for (uint32 index = 0; index < headerSize; index++) {
			header[index] = 0xFF;
		}

		header[0] = UnitMagic;
		header[1] = UnitVersion;
		StoreUint32(header.data() + 2, sequence);
		StoreUint16(header.data() + 6, Checksum::Crc16CcittFalse::Calculate(std::span<const uint8>(header.data(), 6)));
		return ProgramBytes(unit, 0, header.data(), headerSize);
	}


	// Classifies the entry at offset of a unit. The bytes of the entry are left in buffer: the header, then the payload of a record.
	ResultStatus ReadEntry(uint32 unit, uint32 offset, RecordBuffer& buffer, EntryKind& kind, Key& key, uint16& length) {
		key = 0;
		length = 0;

		if (offset + RecordHeaderBytes > unitSize) {
			kind = EntryKind::end;
			return ResultStatus::ok;
		}

		ResultStatus status = ReadBytes(unit, offset, std::span<uint8>(buffer.data(), RecordHeaderBytes));
		if (status != ResultStatus::ok) {
			return status;
		}

		if (IsErased(buffer.data(), RecordHeaderBytes)) {
			kind = EntryKind::end;
			return ResultStatus::ok;
		}

		key = LoadKey(buffer.data());
		length = LoadUint16(buffer.data() + LengthOffset);
		uint16 marker = LoadUint16(buffer.data() + MarkerOffset);
		bool commit = marker == RecordMarker;
		bool member = marker == MemberMarker;

		if ((!commit && !member) || length > MaxPayload || offset + PaddedSize(RecordHeaderBytes + length) > unitSize) {
			kind = EntryKind::broken;
			return ResultStatus::ok;
		}

		if (length > 0) {
			status = ReadBytes(unit, offset + RecordHeaderBytes, std::span<uint8>(buffer.data() + RecordHeaderBytes, length));
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		bool sound = RecordCrc(buffer.data(), length) == LoadUint16(buffer.data() + CrcOffset);

		if (commit) {
			kind = sound ? EntryKind::record : EntryKind::damagedRecord;
		} else {
			kind = sound ? EntryKind::member : EntryKind::damagedMember;
		}

		return ResultStatus::ok;
	}


	// Reads the group that starts at offset. The group is its records up to the first commit record. A member record that fails its CRC
	// makes the group damaged, and a damaged commit record ends it. So the group is committed only when its commit record holds and no
	// record of it is damaged. An erased header or a broken header ends the scan, and the group then has no commit.
	ResultStatus ReadGroup(uint32 unit, uint32 offset, RecordBuffer& buffer, GroupSummary& group) {
		group = GroupSummary{};
		group.begin = offset;
		group.end = offset;

		bool damaged = false;
		uint32 position = offset;

		for (;;) {
			EntryKind kind = EntryKind::end;
			Key key = 0;
			uint16 length = 0;
			ResultStatus status = ReadEntry(unit, position, buffer, kind, key, length);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (kind == EntryKind::end || kind == EntryKind::broken) {
				group.stop = kind;
				group.end = position;
				return ResultStatus::ok;
			}

			position += PaddedSize(RecordHeaderBytes + length);

			if (kind == EntryKind::member) {
				continue;
			}

			if (kind == EntryKind::damagedMember) {
				damaged = true;
				continue;
			}

			group.stop = kind;
			group.end = position;
			group.key = key;
			group.length = length;
			group.committed = kind == EntryKind::record && !damaged;
			return ResultStatus::ok;
		}
	}


	// Calls visit(offset, key, length) for each committed record of a unit, in order. A record of a group that is not committed is not
	// visited. The walk stops at the first status that visit returns other than ok, and returns that status.
	template<typename Visitor>
	ResultStatus VisitCommitted(uint32 unit, RecordBuffer& buffer, Visitor&& visit) {
		uint32 offset = headerSize;

		for (;;) {
			GroupSummary group;
			ResultStatus status = ReadGroup(unit, offset, buffer, group);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (group.committed) {
				uint32 position = group.begin;

				while (position < group.end) {
					EntryKind kind = EntryKind::end;
					Key key = 0;
					uint16 length = 0;
					status = ReadEntry(unit, position, buffer, kind, key, length);
					if (status != ResultStatus::ok) {
						return status;
					}

					status = visit(position, key, length);
					if (status != ResultStatus::ok) {
						return status;
					}

					position += PaddedSize(RecordHeaderBytes + length);
				}
			}

			if (group.stop == EntryKind::end || group.stop == EntryKind::broken) {
				return ResultStatus::ok;
			}

			offset = group.end;
		}
	}


	// Finds the latest committed record of key in a unit. A tombstone is a committed record too, so found with a length of 0 means the key
	// was removed. found is false when the unit holds no committed record of key.
	ResultStatus FindLatest(uint32 unit, Key key, RecordBuffer& buffer, bool& found, uint32& foundOffset, uint16& foundLength) {
		found = false;
		foundOffset = 0;
		foundLength = 0;

		return VisitCommitted(unit, buffer, [&](uint32 offset, Key entryKey, uint16 length) -> ResultStatus {
			if (entryKey == key) {
				found = true;
				foundOffset = offset;
				foundLength = length;
			}

			return ResultStatus::ok;
		});
	}


	// Scans a unit from its first group to the erased or broken header. The scan of the newest unit tells whether its copy completed, and
	// where its free space starts. A group that is still open at the erased space is torn, so the unit is closed there.
	ResultStatus ScanUnit(uint32 unit, UnitSummary& summary, RecordBuffer& buffer) {
		summary = UnitSummary{};
		uint32 offset = headerSize;
		summary.end = offset;

		for (;;) {
			GroupSummary group;
			ResultStatus status = ReadGroup(unit, offset, buffer, group);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (group.stop == EntryKind::end) {
				if (group.end != group.begin) {
					summary.closed = true;
				}

				break;
			}

			if (group.stop == EntryKind::broken) {
				summary.closed = true;
				break;
			}

			if (group.committed && group.key == CopyCompleteKey && group.length == 0) {
				summary.complete = true;
			}

			offset = group.end;
			summary.end = offset;
		}

		return ResultStatus::ok;
	}


	// Writes a record of key at offset of a unit, with the marker. The payload is already in buffer after the header, and the header is
	// written here. The record is read back and checked, which surfaces a program error or a torn write.
	ResultStatus CommitRecord(RecordBuffer& buffer, uint32 unit, uint32 offset, Key key, uint32 length, uint16 marker) {
		uint32 size = PaddedSize(RecordHeaderBytes + length);

		StoreKey(buffer.data(), key);
		StoreUint16(buffer.data() + LengthOffset, static_cast<uint16>(length));
		StoreUint16(buffer.data() + CrcOffset, RecordCrc(buffer.data(), length));
		StoreUint16(buffer.data() + MarkerOffset, marker);

		for (uint32 index = RecordHeaderBytes + length; index < size; index++) {
			buffer[index] = 0xFF;
		}

		ResultStatus status = ProgramBytes(unit, offset, buffer.data(), size);
		if (status != ResultStatus::ok) {
			return status;
		}

		EntryKind kind = EntryKind::end;
		Key readKey = 0;
		uint16 readLength = 0;
		status = ReadEntry(unit, offset, buffer, kind, readKey, readLength);
		if (status != ResultStatus::ok) {
			return status;
		}

		EntryKind expected = marker == RecordMarker ? EntryKind::record : EntryKind::member;
		if (kind != expected || readKey != key || readLength != length) {
			return ResultStatus::writeError;
		}

		return ResultStatus::ok;
	}


	// Appends count records to the active unit as one group. A record of a group but the last carries the member marker. The group is
	// checked whole before anything is written: its records must fit an erase unit, or it is filled. A tombstone (allowTombstone) may have
	// an empty payload, and a group that is not a tombstone may not.
	template<typename Source>
	ResultStatus AppendGroup(uint32 count, Source& source, bool allowTombstone) {
		if (count == 0) {
			return ResultStatus::invalidParameter;
		}

		uint32 total = 0;
		for (uint32 index = 0; index < count; index++) {
			GroupItem item = source(index);
			uint32 length = static_cast<uint32>(item.payload.size());
			bool lengthOk = length <= MaxPayload && (allowTombstone || length >= 1);

			if (item.key >= FirstReservedKey || !lengthOk) {
				return ResultStatus::invalidParameter;
			}

			total += PaddedSize(RecordHeaderBytes + length);
		}

		if (total > roomBytes) {
			return ResultStatus::filled;
		}

		if (closed || writePosition + total > unitSize) {
			ResultStatus status = Compact();
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (writePosition + total > unitSize) {
			return ResultStatus::filled;
		}

		RecordBuffer buffer{};
		uint32 offset = writePosition;

		for (uint32 index = 0; index < count; index++) {
			GroupItem item = source(index);
			uint32 length = static_cast<uint32>(item.payload.size());
			for (uint32 at = 0; at < length; at++) {
				buffer[RecordHeaderBytes + at] = item.payload[at];
			}

			uint16 marker = index + 1 < count ? MemberMarker : RecordMarker;
			ResultStatus status = CommitRecord(buffer, activeUnit, offset, item.key, length, marker);
			if (status != ResultStatus::ok) {
				closed = true;
				return status;
			}

			offset += PaddedSize(RecordHeaderBytes + length);
		}

		writePosition = offset;
		return ResultStatus::ok;
	}


	// Moves the store to the next unit in turn, with the live records of the active unit.
	ResultStatus Compact() {
		uint32 target = (activeUnit + 1) % unitCount;
		uint32 sequence = activeSequence + 1;
		UnitSummary summary;

		ResultStatus status = BuildUnit(target, activeUnit, sequence, summary);
		if (status != ResultStatus::ok) {
			return status;
		}

		Activate(target, sequence, summary);
		return ResultStatus::ok;
	}


	// Erases target, writes its header with sequence, copies the latest committed record of each live key of source (NoUnit for none),
	// and writes the copy-complete record last. The result is the summary of the finished unit. Its copy fits, because a complete unit holds
	// its live records and its own copy-complete record, and that record is the one this copy writes.
	ResultStatus BuildUnit(uint32 target, uint32 source, uint32 sequence, UnitSummary& result) {
		ResultStatus status = EraseUnit(target);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = ProgramUnitHeader(target, sequence);
		if (status != ResultStatus::ok) {
			return status;
		}

		RecordBuffer buffer{};
		uint32 offset = headerSize;

		if (source != NoUnit) {
			status = VisitCommitted(source, buffer, [&](uint32 position, Key key, uint16 length) -> ResultStatus {
				if (length == 0) {
					return ResultStatus::ok;
				}

				bool found = false;
				uint32 latest = 0;
				uint16 latestLength = 0;
				ResultStatus copyStatus = FindLatest(source, key, buffer, found, latest, latestLength);
				if (copyStatus != ResultStatus::ok) {
					return copyStatus;
				}

				if (!found || latest != position) {
					return ResultStatus::ok;
				}

				uint32 size = PaddedSize(RecordHeaderBytes + length);
				if (offset + size > unitSize) {
					return ResultStatus::filled;
				}

				EntryKind kind = EntryKind::end;
				Key readKey = 0;
				uint16 readLength = 0;
				copyStatus = ReadEntry(source, position, buffer, kind, readKey, readLength);
				if (copyStatus != ResultStatus::ok) {
					return copyStatus;
				}

				copyStatus = CommitRecord(buffer, target, offset, key, length, RecordMarker);
				if (copyStatus != ResultStatus::ok) {
					return copyStatus;
				}

				offset += size;
				return ResultStatus::ok;
			});

			if (status != ResultStatus::ok) {
				return status;
			}
		}

		uint32 completeSize = PaddedSize(RecordHeaderBytes);
		if (offset + completeSize > unitSize) {
			return ResultStatus::filled;
		}

		status = CommitRecord(buffer, target, offset, CopyCompleteKey, 0, RecordMarker);
		if (status != ResultStatus::ok) {
			return status;
		}

		result = UnitSummary{};
		result.end = offset + completeSize;
		result.complete = true;
		return ResultStatus::ok;
	}
};
