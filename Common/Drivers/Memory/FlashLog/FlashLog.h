#pragma once
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <Utilities/Checksum/CRC/Preset/Crc16CcittFalse.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// The compile-time check of the payload bound: a record's length is a 16-bit field, so a payload holds 1 to 65535 bytes.
template<uint32 MaxPayload>
constexpr bool FlashLogPayloadChecked() {
	Require<"FlashLog: MaxPayload is outside 1 to 65535 bytes: a record's length is a 16-bit field">(
		MaxPayload >= 1 && MaxPayload <= 65535);
	return true;
}


// An append-only log of records (key, payload) over the erase units of an IRawFlash. The latest valid record of a key wins, and a
// remove is a record of length 0. The store is power-safe: after a power cut at any byte, and a reboot that runs Init, each key reads
// its old value or its new one. A record is valid only when its marker and its CRC hold, and a unit becomes the active one only after
// its copy of the live records is complete.
//
// The log covers the whole part: its capacity is split into erase units of geometry.eraseSize, and at least two are needed. The
// address unit must be one byte (NOR-shaped parts). The write unit is a power of two up to 16, and it divides the erase unit and the
// program unit. A record is padded to a whole write unit, and the write unit is programmed once after its erase, so the same code is
// correct under both rewrite rules.
//
// Unit layout: a header of the first write unit or of 8 bytes, whichever is larger. The header is a magic byte, a format version, a
// 32-bit sequence number and a CRC-16 of the first six bytes. Records follow it. A record is a 16-bit key, a 16-bit length, a CRC-16
// of the key, the length and the payload, and the marker 0xA55A, then the payload, padded to the write unit. A unit whose copy is
// complete ends with a copy-complete record (a reserved key, length 0). Compaction writes it last.
//
// Compaction erases the next unit in turn, writes its header with the next sequence number, copies the latest valid record of each
// live key, and writes the copy-complete record. The old unit stays complete until then. Init finds the valid unit with the highest
// sequence. If that unit is complete it is the active one. If not, the copy did not finish, so Init erases it and copies again from the
// newest complete unit.
//
// A record that fails its CRC is skipped, and the scan goes on after it. A header that is neither erased nor a record of this format
// stops the scan of its unit, and the next write compacts first. Remove writes a tombstone (length 0).
//
// Context: thread context only, like every IRawFlash. Every operation may block for the part's waits: a write that compacts erases one
// unit, and then copies the live records, so its blocking time is the erase, plus the copies, plus the read-back of each record.
template<uint32 MaxPayload>
class FlashLog {
public:
	// The keys from this one up are reserved for the log. Write, Read and Remove refuse them.
	static constexpr uint16 FirstReservedKey = 0xFFF0;


private:
	static_assert(FlashLogPayloadChecked<MaxPayload>(), "FlashLog: MaxPayload is outside 1 to 65535 bytes");
	static constexpr uint32 RecordHeaderBytes = 8;
	static constexpr uint16 RecordMarker = 0xA55A;
	static constexpr uint16 CopyCompleteKey = 0xFFF0;
	static constexpr uint8 UnitMagic = 0xA5;
	static constexpr uint8 UnitVersion = 1;
	static constexpr uint32 MaxWriteUnit = 16;
	static constexpr uint32 MinimumHeader = 8;
	static constexpr uint32 OperationTimeoutMs = 5000;
	static constexpr uint32 NoUnit = 0xFFFFFFFFUL;
	static constexpr uint32 RecordBufferBytes = RecordHeaderBytes + MaxPayload + MaxWriteUnit - 1;

	using RecordBuffer = std::array<uint8, RecordBufferBytes>;

	// What a scan finds at an offset of a unit.
	enum class EntryKind : uint8 {
		end,        // The erased header of the free space, so the records end here.
		valid,      // A record whose marker and CRC hold.
		damaged,    // A record whose header is sound but whose CRC fails. It is skipped.
		broken      // A header that is neither erased nor a record of this format. The unit is closed here.
	};

	// The result of scanning a unit: where its records end, whether the scan stopped at a broken header, and whether its copy
	// completed.
	struct UnitSummary {
		uint32 end = 0;
		bool closed = false;
		bool complete = false;
	};

	IRawFlash* flash = nullptr;
	uint32 unitSize = 0;
	uint32 unitCount = 0;
	uint32 writeUnit = 1;
	uint32 programSize = 0;
	uint32 headerSize = MinimumHeader;
	uint32 activeUnit = 0;
	uint32 activeSequence = 0;
	uint32 writePosition = 0;
	bool configured = false;
	bool closed = false;
	bool ready = false;


public:
	// Attaches the log to a part and recovers it. The part must be initialised. Returns invalidParameter when the geometry does not
	// suit the log, or when a record of MaxPayload bytes and the copy-complete record do not fit in one erase unit with its header.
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
	ResultStatus Write(uint16 key, std::span<const uint8> payload) {
		if (!ready) {
			return ResultStatus::noInit;
		}

		if (key >= FirstReservedKey) {
			return ResultStatus::invalidParameter;
		}

		if (payload.empty() || payload.size() > MaxPayload) {
			return ResultStatus::invalidParameter;
		}

		return Append(key, payload);
	}


	// Reads the value of key into data and sets length to its size. Returns notFound when the key has no value, and outOfRange when
	// data is smaller than the value; length is then set, so the caller can resize.
	ResultStatus Read(uint16 key, std::span<uint8> data, uint32& length) {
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
		uint32 foundLength = 0;
		uint32 offset = headerSize;

		for (;;) {
			EntryKind kind = EntryKind::end;
			uint16 entryKey = 0;
			uint16 entryLength = 0;
			ResultStatus status = ReadEntry(activeUnit, offset, buffer, kind, entryKey, entryLength);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (kind == EntryKind::end || kind == EntryKind::broken) {
				break;
			}

			if (kind == EntryKind::valid && entryKey == key) {
				found = true;
				foundOffset = offset;
				foundLength = entryLength;
			}

			offset += PaddedSize(RecordHeaderBytes + entryLength);
		}

		if (!found || foundLength == 0) {
			return ResultStatus::notFound;
		}

		length = foundLength;
		if (foundLength > data.size()) {
			return ResultStatus::outOfRange;
		}

		EntryKind kind = EntryKind::end;
		uint16 entryKey = 0;
		uint16 entryLength = 0;
		ResultStatus status = ReadEntry(activeUnit, foundOffset, buffer, kind, entryKey, entryLength);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (kind != EntryKind::valid) {
			return ResultStatus::crcError;
		}

		for (uint32 index = 0; index < foundLength; index++) {
			data[index] = buffer[RecordHeaderBytes + index];
		}

		return ResultStatus::ok;
	}


	// Removes the value of key. The remove is a tombstone record, so it is also a write that can compact.
	ResultStatus Remove(uint16 key) {
		if (!ready) {
			return ResultStatus::noInit;
		}

		if (key >= FirstReservedKey) {
			return ResultStatus::invalidParameter;
		}

		return Append(key, std::span<const uint8>());
	}


	// Calls callback(key, payload) once for each live key, with its latest value. The payload is valid only during the call, and the
	// callback must not call the log.
	template<typename Callback>
	ResultStatus ForEach(Callback&& callback) {
		if (!ready) {
			return ResultStatus::noInit;
		}

		RecordBuffer buffer{};
		uint32 offset = headerSize;

		for (;;) {
			EntryKind kind = EntryKind::end;
			uint16 key = 0;
			uint16 length = 0;
			ResultStatus status = ReadEntry(activeUnit, offset, buffer, kind, key, length);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (kind == EntryKind::end || kind == EntryKind::broken) {
				break;
			}

			if (kind == EntryKind::valid && length > 0) {
				bool superseded = false;
				status = HasLaterValid(activeUnit, offset + PaddedSize(RecordHeaderBytes + length), key, buffer, superseded);
				if (status != ResultStatus::ok) {
					return status;
				}

				if (!superseded) {
					status = ReadEntry(activeUnit, offset, buffer, kind, key, length);
					if (status != ResultStatus::ok) {
						return status;
					}

					callback(key, std::span<const uint8>(buffer.data() + RecordHeaderBytes, length));
				}
			}

			offset += PaddedSize(RecordHeaderBytes + length);
		}

		return ResultStatus::ok;
	}


	// Erases every unit and starts an empty log. A power cut during Format leaves the log as it was, or empty.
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
		crc.Add(std::span<const uint8>(record, 4));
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
		uint32 eraseSize = geometry.eraseSize;
		uint32 record = (RecordHeaderBytes + MaxPayload + unit - 1) / unit * unit;
		uint32 complete = (RecordHeaderBytes + unit - 1) / unit * unit;

		// The header, the copy-complete record and one record of MaxPayload fit in one erase unit.
		if (header > eraseSize || static_cast<uint64>(header) + complete + record > eraseSize) {
			return ResultStatus::invalidParameter;
		}

		flash = &part;
		unitSize = eraseSize;
		unitCount = static_cast<uint32>(units);
		writeUnit = unit;
		programSize = geometry.programSize;
		headerSize = header;
		configured = true;
		return ResultStatus::ok;
	}


	// Starts the log with a unit of sequence 1, after the units are erased. Used by Init when there is no log, and by Format.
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
		std::array<uint8, RecordHeaderBytes> header{};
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
	ResultStatus ReadEntry(uint32 unit, uint32 offset, RecordBuffer& buffer, EntryKind& kind, uint16& key, uint16& length) {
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

		key = LoadUint16(buffer.data());
		length = LoadUint16(buffer.data() + 2);
		uint16 marker = LoadUint16(buffer.data() + 6);

		if (marker != RecordMarker || length > MaxPayload || offset + PaddedSize(RecordHeaderBytes + length) > unitSize) {
			kind = EntryKind::broken;
			return ResultStatus::ok;
		}

		if (length > 0) {
			status = ReadBytes(unit, offset + RecordHeaderBytes, std::span<uint8>(buffer.data() + RecordHeaderBytes, length));
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		kind = RecordCrc(buffer.data(), length) == LoadUint16(buffer.data() + 4) ? EntryKind::valid : EntryKind::damaged;
		return ResultStatus::ok;
	}


	// Scans a unit from its first record to the first erased or broken header. The scan of the newest unit tells whether its copy
	// completed, and where its free space starts.
	ResultStatus ScanUnit(uint32 unit, UnitSummary& summary, RecordBuffer& buffer) {
		summary = UnitSummary{};
		uint32 offset = headerSize;
		summary.end = offset;

		for (;;) {
			EntryKind kind = EntryKind::end;
			uint16 key = 0;
			uint16 length = 0;
			ResultStatus status = ReadEntry(unit, offset, buffer, kind, key, length);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (kind == EntryKind::end) {
				summary.end = offset;
				break;
			}

			if (kind == EntryKind::broken) {
				summary.end = offset;
				summary.closed = true;
				break;
			}

			if (kind == EntryKind::valid && key == CopyCompleteKey && length == 0) {
				summary.complete = true;
			}

			offset += PaddedSize(RecordHeaderBytes + length);
			summary.end = offset;
		}

		return ResultStatus::ok;
	}


	// Sets superseded when a valid record of key follows offset in the unit, which makes the record at the earlier offset stale.
	ResultStatus HasLaterValid(uint32 unit, uint32 from, uint16 key, RecordBuffer& buffer, bool& superseded) {
		superseded = false;
		uint32 offset = from;

		for (;;) {
			EntryKind kind = EntryKind::end;
			uint16 entryKey = 0;
			uint16 length = 0;
			ResultStatus status = ReadEntry(unit, offset, buffer, kind, entryKey, length);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (kind == EntryKind::end || kind == EntryKind::broken) {
				return ResultStatus::ok;
			}

			if (kind == EntryKind::valid && entryKey == key) {
				superseded = true;
				return ResultStatus::ok;
			}

			offset += PaddedSize(RecordHeaderBytes + length);
		}
	}


	// Writes the record of key at offset of a unit. The payload is already in buffer after the header, and the header is written here.
	// The record is read back and checked, which surfaces a program error or a torn write.
	ResultStatus CommitRecord(RecordBuffer& buffer, uint32 unit, uint32 offset, uint16 key, uint32 length) {
		uint32 size = PaddedSize(RecordHeaderBytes + length);

		StoreUint16(buffer.data(), key);
		StoreUint16(buffer.data() + 2, static_cast<uint16>(length));
		StoreUint16(buffer.data() + 4, RecordCrc(buffer.data(), length));
		StoreUint16(buffer.data() + 6, RecordMarker);

		for (uint32 index = RecordHeaderBytes + length; index < size; index++) {
			buffer[index] = 0xFF;
		}

		ResultStatus status = ProgramBytes(unit, offset, buffer.data(), size);
		if (status != ResultStatus::ok) {
			return status;
		}

		EntryKind kind = EntryKind::end;
		uint16 readKey = 0;
		uint16 readLength = 0;
		status = ReadEntry(unit, offset, buffer, kind, readKey, readLength);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (kind != EntryKind::valid || readKey != key || readLength != length) {
			return ResultStatus::writeError;
		}

		return ResultStatus::ok;
	}


	// Appends a record of key with payload (empty for a remove) to the active unit. A record that does not fit compacts first.
	ResultStatus Append(uint16 key, std::span<const uint8> payload) {
		uint32 length = static_cast<uint32>(payload.size());
		uint32 size = PaddedSize(RecordHeaderBytes + length);

		if (closed || writePosition + size > unitSize) {
			ResultStatus status = Compact();
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (writePosition + size > unitSize) {
			return ResultStatus::filled;
		}

		RecordBuffer buffer{};
		for (uint32 index = 0; index < length; index++) {
			buffer[RecordHeaderBytes + index] = payload[index];
		}

		ResultStatus status = CommitRecord(buffer, activeUnit, writePosition, key, length);
		if (status != ResultStatus::ok) {
			closed = true;
			return status;
		}

		writePosition += size;
		return ResultStatus::ok;
	}


	// Moves the log to the next unit in turn, with the live records of the active unit.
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


	// Erases target, writes its header with sequence, copies the latest valid record of each live key of source (NoUnit for none), and
	// writes the copy-complete record last. The result is the summary of the finished unit. Its copy fits, because a complete unit holds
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
			uint32 position = headerSize;

			for (;;) {
				EntryKind kind = EntryKind::end;
				uint16 key = 0;
				uint16 length = 0;
				status = ReadEntry(source, position, buffer, kind, key, length);
				if (status != ResultStatus::ok) {
					return status;
				}

				if (kind == EntryKind::end || kind == EntryKind::broken) {
					break;
				}

				uint32 size = PaddedSize(RecordHeaderBytes + length);

				if (kind == EntryKind::valid && length > 0) {
					bool superseded = false;
					status = HasLaterValid(source, position + size, key, buffer, superseded);
					if (status != ResultStatus::ok) {
						return status;
					}

					if (!superseded) {
						status = ReadEntry(source, position, buffer, kind, key, length);
						if (status != ResultStatus::ok) {
							return status;
						}

						if (offset + size > unitSize) {
							return ResultStatus::filled;
						}

						status = CommitRecord(buffer, target, offset, key, length);
						if (status != ResultStatus::ok) {
							return status;
						}

						offset += size;
					}
				}

				position += size;
			}
		}

		uint32 completeSize = PaddedSize(RecordHeaderBytes);
		if (offset + completeSize > unitSize) {
			return ResultStatus::filled;
		}

		status = CommitRecord(buffer, target, offset, CopyCompleteKey, 0);
		if (status != ResultStatus::ok) {
			return status;
		}

		result = UnitSummary{};
		result.end = offset + completeSize;
		result.complete = true;
		return ResultStatus::ok;
	}
};
