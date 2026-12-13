#pragma once
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/Database/RingStore/Format.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <bit>
#include <cstddef>
#include <cstring>
#include <limits>
#include <span>
#include <type_traits>


// A store of fixed-size records on a raw flash region. Each record has a position, a number the store assigns and that only grows.
// The README describes the format, the recovery and the rules.
// The store is header-only and makes no heap allocation. Every failure is a ResultStatus.


namespace RingStore {


// The erase units of the region, counted from the part's first erase unit.
struct Region {
	uint32 firstEraseUnit = 0;
	uint32 eraseUnitCount = 0;
};


// The place of the sector that holds a position, for a download that reads whole sectors:
// index is the sector's erase unit in the region, counted from the region's first erase unit;
// sequence is the sector's sequence number;
// sectorsThroughHead is the number of sectors from this one to the head, both included.
// The store's sectors fill the region contiguously from the tail to the head, so the sectors from index on
// run forward and wrap at the region's end, with no unused sector in between.
struct SectorPlace {
	uint32 index = 0;
	uint32 sequence = 0;
	uint32 sectorsThroughHead = 0;
};


// The counts since Mount or Format. They are always kept: they are a few words.
struct StoreCounts {
	uint64 recordsAppended = 0;
	uint64 recordsDropped = 0;      // Records lost when the oldest sector is erased for reuse.
	uint64 recordsInvalid = 0;      // Slots a cursor skipped for a bad CRC.
	uint64 programsIssued = 0;      // Program calls: the headers and the pages.
	uint64 sectorsErased = 0;
};


// The time spent in each kind of call, in the clock's milliseconds. Kept only when the store is built with statistics.
struct StoreTiming {
	uint64 busyWaitMs = 0;          // In the store's waits for a program to end: Flush, and the wait for a program in a sector open.
	uint64 programMs = 0;           // In the program calls, including a wait the driver makes for a program to end before its command.
	uint64 eraseMs = 0;             // In the erase calls, and in every wait for an erase to end: the wait before a program or a read
	                                // while an erase is in flight, the wait for an erase when a sector opens, and Poll.
	uint64 readMs = 0;              // In the read calls, including a wait the driver makes for a program to end before its command.
	uint64 checksumMs = 0;          // In the record CRCs.
};


using StoreClock = uint64 (*)();


// What a record is for the store: trivially copyable and standard layout, so its bytes are its value on flash.
template <typename Record>
concept StorableRecord = std::is_trivially_copyable_v<Record> && std::is_standard_layout_v<Record>;


struct NoTimingState {
};


struct TimingState {
	StoreClock clock = nullptr;
	StoreTiming totals;
	bool eraseWaited = false;      // The erase in flight has ended and the store waited for it: a wait now is not for the erase.
};


template <bool withStatistics>
using TimingStateFor = std::conditional_t<withStatistics, TimingState, NoTimingState>;


// The store over a raw flash region. Record is the record type; the store keeps no time of its own, a record's time is an ordinary field
// that Find<keyOf> can search by. The statistics option compiles in the timing of the calls and the SetClock method; without it the
// store keeps only its counts. maxProgramBytes is the largest program unit the RAM page buffer holds; a part with a larger one is
// notSupported.
//
//   RingStore::Store<Sample> store(flash, region);
//   store.Mount();
//   store.Append(sample);
//   store.Flush();
template <StorableRecord Record, bool withStatistics = false, uint32 maxProgramBytes = 256U>
class Store {
public:
	// A position in the store: a sector and a slot in it. Find and Seek set it, and Next reads the record there and moves past it.
	class Cursor {
	private:
		Store* owner = nullptr;
		uint32 sequence = 0;
		uint32 slot = 0;
		uint32 indexSequence = 0;   // The sequence whose sector index is in index, or 0 for none. The store sets both, so a Next does not look the sector up again.
		uint32 index = 0;

		friend class Store;

	public:
		// ok with the record; notFound at the end of the store; invalidData for a slot whose CRC is bad, which the cursor has moved past.
		ResultStatus Next(Record& record) {
			if (owner == nullptr) {
				return ResultStatus::noInit;
			}

			return owner->NextRecord(*this, record);
		}


		// The position of the record that Next reads next. A cursor that Find or Seek has not set gives 0.
		uint64 GetPosition() const {
			if (owner == nullptr || sequence == 0) {
				return 0;
			}

			return owner->PositionOf(sequence, slot);
		}
	};


private:
	static_assert(sizeof(Record) <= 65000U, "RingStore: the record is larger than 65000 bytes, so its size does not fit a sector header");

	static constexpr uint32 slotBytes = static_cast<uint32>(sizeof(Record)) + slotChecksumBytes;
	static constexpr uint16 recordSize = static_cast<uint16>(sizeof(Record));
	static constexpr uint32 busyBoundMs = 1000U;     // Longer than the slowest erase of the parts the driver knows (400 ms on a W25Q128JV).

	enum class TimedOperation : uint8 {
		busyWait,
		program,
		erase,
		read,
		checksum
	};


	IRawFlash& flash;
	Region region;
	RawFlashGeometry geometry;
	[[no_unique_address]] TimingStateFor<withStatistics> timingState {};
	StoreCounts counts;
	std::array<uint8, maxProgramBytes> pageBuffer {};
	uint32 slotsPerSector = 0;
	uint32 ringCount = 0;           // Sectors in the store, the head included. They are the ring ranks 0 (the tail) to ringCount - 1 (the head).
	uint32 headIndex = 0;           // The head's sector index in the region.
	uint32 headSequence = 0;
	uint32 tailSequence = 0;        // The sequence of the tail: the oldest sector of the store.
	uint32 headSlots = 0;           // Slots of the head that hold a record, programmed or pending.
	uint32 highestSequence = 0;
	uint32 eraseIndex = 0;          // The sector of the erase in flight.
	uint32 bufferOffset = 0;        // The sector offset of pageBuffer[0].
	uint32 bufferFill = 0;          // Bytes in pageBuffer that are not programmed yet.
	bool mounted = false;
	bool eraseAheadEnabled = true;
	bool eraseInFlight = false;
	bool headClosed = false;        // The head takes no more slots: it is full, or a torn slot ended it.


public:
	Store(IRawFlash& rawFlash, Region storeRegion) : flash(rawFlash), region(storeRegion) {
	}


	// Reads every sector header of the region and finds the store: the head is the valid sector with the highest sequence, the tail
	// is the oldest sector of the run ending at the head (the run's sequences fall with age, and may skip the sequences of damaged
	// sectors), and the head's end is the last slot whose CRC is valid. A torn slot ends the store there, and the next Append opens a
	// fresh sector. The next sector takes a sequence past each damaged sector right after the head. Erases nothing.
	ResultStatus Mount() {
		mounted = false;

		ResultStatus status = ValidateGeometry();
		if (status != ResultStatus::ok) {
			return status;
		}

		ringCount = 0;
		headSlots = 0;
		headClosed = false;
		highestSequence = 0;
		eraseInFlight = false;
		bufferOffset = 0;
		bufferFill = 0;

		bool anyValid = false;
		uint32 newestIndex = 0;
		SectorHeader newest;
		for (uint32 index = 0; index < region.eraseUnitCount; index++) {
			SectorHeader header;
			SectorState state = SectorState::blank;
			status = ReadSectorState(index, header, state);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (state != SectorState::valid) {
				continue;
			}

			if (!anyValid || header.sequence > newest.sequence) {
				anyValid = true;
				newest = header;
				newestIndex = index;
			}
		}

		if (!anyValid) {
			mounted = true;
			return ResultStatus::ok;
		}

		// A damaged sector right after the newest one was opened or half opened by the store, with a sequence of its own: a torn header
		// write, or a header that a bit flip damaged after its records were durable. Its records are not read, so its positions must not be
		// numbered again. Each damaged sector of the run after the newest takes one sequence, so the next sector opened is past them all.
		uint32 damagedRun = 0;
		for (uint32 step = 1; step < region.eraseUnitCount; step++) {
			SectorHeader header;
			SectorState state = SectorState::blank;
			status = ReadSectorState((newestIndex + step) % region.eraseUnitCount, header, state);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (state != SectorState::damaged) {
				break;
			}

			damagedRun++;
		}

		headIndex = newestIndex;
		headSequence = newest.sequence;
		highestSequence = newest.sequence + damagedRun;
		tailSequence = newest.sequence;
		ringCount = 1;
		uint32 olderSequence = newest.sequence;
		for (uint32 age = 1; age < region.eraseUnitCount; age++) {
			SectorHeader header;
			SectorState state = SectorState::blank;
			status = ReadSectorState(IndexBeforeHead(age), header, state);
			if (status != ResultStatus::ok) {
				return status;
			}

			// The sequences of the ring fall as the sectors get older. A step of more than eraseUnitCount is not a skipped run of damaged
			// sectors, so the ring ends there.
			if (state != SectorState::valid || header.sequence >= olderSequence || olderSequence - header.sequence > region.eraseUnitCount) {
				break;
			}

			olderSequence = header.sequence;
			tailSequence = header.sequence;
			ringCount++;
		}

		uint32 usedSlots = 0;
		status = CountUsedSlots(headIndex, usedSlots);
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 end = usedSlots;
		std::array<uint8, slotBytes> slot {};
		while (end > 0) {
			status = ReadSlot(headIndex, end - 1, slot);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (SlotIsValid(slot)) {
				break;
			}

			end--;
		}

		headSlots = end;
		headClosed = end != usedSlots;
		bufferOffset = sectorHeaderBytes + headSlots * slotBytes;
		mounted = true;
		return ResultStatus::ok;
	}


	// Erases every sector of the region, and leaves the store empty. The sequence starts again at 1.
	ResultStatus Format() {
		mounted = false;

		ResultStatus status = ValidateGeometry();
		if (status != ResultStatus::ok) {
			return status;
		}

		for (uint32 index = 0; index < region.eraseUnitCount; index++) {
			status = EraseSector(index);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		ringCount = 0;
		headSlots = 0;
		headClosed = false;
		highestSequence = 0;
		eraseInFlight = false;
		bufferOffset = 0;
		bufferFill = 0;
		mounted = true;
		return ResultStatus::ok;
	}


	// Adds a record after the last one, at the position GetEndPosition gave before the call. The store reads no field of the record, so
	// any record is accepted. The record goes to the RAM page buffer, and a page is programmed when it is full. Without Flush, the
	// records of the page still in RAM are lost at a power cut.
	ResultStatus Append(const Record& record) {
		if (!mounted) {
			return ResultStatus::noInit;
		}

		std::array<uint8, slotBytes> slot {};
		uint64 startMs = TimingStart();
		std::memcpy(slot.data(), static_cast<const void*>(&record), sizeof(Record));
		uint32 checksum = ComputeChecksum(std::span<const uint8>(slot.data(), sizeof(Record)));
		TimingEnd(TimedOperation::checksum, startMs);
		ByteConverter::Put<uint32, ByteOrder::little>(std::span<uint8>(slot), sizeof(Record), checksum);

		if (ringCount == 0 || headClosed || headSlots == slotsPerSector) {
			ResultStatus openStatus = OpenSector();
			if (openStatus != ResultStatus::ok) {
				return openStatus;
			}
		}

		ResultStatus status = AppendBytes(slot);
		if (status != ResultStatus::ok) {
			return status;
		}

		headSlots++;
		counts.recordsAppended++;
		return ResultStatus::ok;
	}


	// Programs the records in RAM and waits for the part to be ready. Each record that Flush has returned is on the part.
	ResultStatus Flush() {
		if (!mounted) {
			return ResultStatus::noInit;
		}

		if constexpr (withStatistics) {
			ResultStatus waitStatus = WaitForErase();
			if (waitStatus != ResultStatus::ok) {
				return waitStatus;
			}
		}

		ResultStatus status = ProgramBuffer();
		if (status != ResultStatus::ok) {
			return status;
		}

		return WaitBusy(busyBoundMs);
	}


	// Lets the application finish an erase that is in flight: waits up to timeoutMs, and ok once it has ended. A timeout of 0 only
	// polls. Returns ok at once when no erase is in flight.
	ResultStatus Poll(uint32 timeoutMs) {
		if (!mounted) {
			return ResultStatus::noInit;
		}

		if (!eraseInFlight) {
			return ResultStatus::ok;
		}

		ResultStatus status = WaitBusy(timeoutMs);
		if (status == ResultStatus::ok) {
			eraseInFlight = false;
		}

		return status;
	}


	// The position the next Append gets. A store that is not mounted gives 0.
	uint64 GetEndPosition() const {
		if (ringCount == 0) {
			return static_cast<uint64>(highestSequence) * slotsPerSector;
		}

		// The next sector takes highestSequence + 1, which is past any damaged sector a Mount skipped.
		if (headClosed || headSlots == slotsPerSector) {
			return static_cast<uint64>(highestSequence) * slotsPerSector;
		}

		return PositionOf(headSequence, headSlots);
	}


	// The position of the oldest slot the store holds: the first slot of the oldest sector, with no read of the flash. It is the oldest
	// record's position unless that slot is torn or damaged; Seek then goes to the next valid record, and a store with no valid record
	// after the slot gives outOfRange for every position. An empty store gives GetEndPosition().
	uint64 GetOldestPosition() const {
		if (ringCount == 0) {
			return GetEndPosition();
		}

		return PositionOf(tailSequence, 0);
	}


	// Sets cursor to the record at a position. A position below GetOldestPosition(), or at or past GetEndPosition(), is outOfRange, and
	// cursor is unchanged. So is a position with no valid record at or after it, such as a skipped slot after the last record of the
	// head. A position in the range with no valid record there (a slot the store skipped after a power cut, or a damaged slot, with a
	// record after it) sets cursor to the next valid record, and the result is ok.
	ResultStatus Seek(uint64 position, Cursor& cursor) {
		if (!mounted) {
			return ResultStatus::noInit;
		}

		if (position < GetOldestPosition() || position >= GetEndPosition()) {
			return ResultStatus::outOfRange;
		}

		Cursor candidate;
		candidate.owner = this;
		candidate.sequence = static_cast<uint32>(position / slotsPerSector) + 1U;
		candidate.slot = static_cast<uint32>(position % slotsPerSector);
		ResultStatus status = SkipToValid(candidate);
		if (status == ResultStatus::notFound) {
			return ResultStatus::outOfRange;
		}

		if (status == ResultStatus::ok) {
			cursor = candidate;
		}

		return status;
	}


	// Sets place to the sector that holds a position: the sector of the record at that position, or of the next record after a skipped run
	// (as Seek does). A position below GetOldestPosition(), or at or past GetEndPosition(), is outOfRange, and place is unchanged.
	ResultStatus GetSectorOfPosition(uint64 position, SectorPlace& place) {
		if (!mounted) {
			return ResultStatus::noInit;
		}

		if (position < GetOldestPosition() || position >= GetEndPosition()) {
			return ResultStatus::outOfRange;
		}

		uint32 sequence = static_cast<uint32>(position / slotsPerSector) + 1U;
		uint32 rank = 0;
		bool found = false;
		ResultStatus status = LocateRank(sequence, rank, found);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!found) {
			return ResultStatus::outOfRange;
		}

		SectorPlace candidate;
		status = SequenceOfRank(rank, candidate.sequence);
		if (status != ResultStatus::ok) {
			return status;
		}

		candidate.index = IndexOfRank(rank);
		candidate.sectorsThroughHead = ringCount - rank;
		place = candidate;
		return ResultStatus::ok;
	}


	// Sets cursor to the first record whose key is at or after key. keyOf gives a record's key, for example its Unix milliseconds, and
	// the key type is the type keyOf returns. The search is a binary search over the sectors, by the key of each sector's first record,
	// then over the slots of one sector, which gives a lower bound.
	//
	// Exact when the keys do not decrease from one record to the next: the result is the first record at or after key, so a run of
	// equal keys gives its first record. When a key decreases somewhere (a clock moved back), the result is a lower bound within a
	// non-decreasing run, which can be a record before or after the first one at or after key. Seek and Next give the exact answer from a
	// position the store gave. A sector whose first slot is damaged or empty has no key for the search, and the search takes it as at or
	// after key. An empty store gives a cursor at its end, and so does a key after the last record.
	template <auto keyOf>
	ResultStatus Find(std::remove_cvref_t<std::invoke_result_t<decltype(keyOf), const Record&>> key, Cursor& cursor) {
		using KeyType = std::remove_cvref_t<std::invoke_result_t<decltype(keyOf), const Record&>>;

		if (!mounted) {
			return ResultStatus::noInit;
		}

		Cursor result;
		result.owner = this;
		if (ringCount > 0) {
			uint32 low = 0;
			uint32 high = ringCount;
			while (low < high) {
				uint32 middle = low + (high - low) / 2;
				KeyType firstKey {};
				bool hasKey = false;
				ResultStatus status = FirstKeyOfSector<keyOf>(IndexOfRank(middle), firstKey, hasKey);
				if (status != ResultStatus::ok) {
					return status;
				}

				if (hasKey && firstKey < key) {
					low = middle + 1;
				}
				else {
					high = middle;
				}
			}

			uint32 rank = low == 0 ? 0 : low - 1;
			ResultStatus sequenceStatus = SequenceOfRank(rank, result.sequence);
			if (sequenceStatus != ResultStatus::ok) {
				return sequenceStatus;
			}

			uint32 index = IndexOfRank(rank);
			result.indexSequence = result.sequence;
			result.index = index;
			uint32 usedSlots = 0;
			ResultStatus countStatus = CountUsedSlots(index, usedSlots);
			if (countStatus != ResultStatus::ok) {
				return countStatus;
			}

			uint32 lowSlot = 0;
			uint32 highSlot = usedSlots;
			std::array<uint8, slotBytes> slot {};
			while (lowSlot < highSlot) {
				uint32 middle = lowSlot + (highSlot - lowSlot) / 2;
				ResultStatus readStatus = ReadSlot(index, middle, slot);
				if (readStatus != ResultStatus::ok) {
					return readStatus;
				}

				if (!SlotIsValid(slot) || keyOf(RecordFromSlot(slot)) < key) {
					lowSlot = middle + 1;
				}
				else {
					highSlot = middle;
				}
			}

			result.slot = lowSlot;
			ResultStatus skipStatus = SkipToValid(result);
			if (skipStatus != ResultStatus::ok && skipStatus != ResultStatus::notFound) {
				return skipStatus;
			}
		}

		cursor = result;
		return ResultStatus::ok;
	}


	// The sectors in the store, from the oldest (sequence index 0) to the head.
	uint32 SectorCount() const {
		return ringCount;
	}


	// The slots of a sector: the records one sector holds, numbered from 0 in each sector. Zero before a Mount or a Format.
	uint32 GetSlotsPerSector() const {
		return slotsPerSector;
	}


	// Reads a whole sector of the store, by its index in store order, for a download to decode elsewhere. sector must be eraseSize bytes.
	ResultStatus ReadSectorRaw(uint32 sequenceIndex, std::span<uint8> sector) {
		if (!mounted) {
			return ResultStatus::noInit;
		}

		if (sector.size() != static_cast<std::size_t>(geometry.eraseSize)) {
			return ResultStatus::invalidParameter;
		}

		if (sequenceIndex >= ringCount) {
			return ResultStatus::outOfRange;
		}

		return ReadSectorBytes(IndexOfRank(sequenceIndex), 0, sector);
	}


	// Turns the erase-ahead on (the default) or off. Off erases a sector when it is opened, so the open waits for the erase.
	void SetEraseAhead(bool enabled) {
		eraseAheadEnabled = enabled;
	}


	const StoreCounts& Counts() const {
		return counts;
	}


	const StoreTiming& Timing() const requires (withStatistics) {
		return timingState.totals;
	}


	// The clock of the timing. Without it the timing stays zero.
	void SetClock(StoreClock clock) requires (withStatistics) {
		timingState.clock = clock;
	}


private:
	// The check of the geometry the store needs, and the layout it derives from it. The region must be inside the part and below 4 GiB.
	ResultStatus ValidateGeometry() {
		geometry = flash.GetGeometry();
		if (geometry.capacity == 0) {
			return ResultStatus::noInit;
		}

		if (region.eraseUnitCount < 2) {
			return ResultStatus::invalidParameter;
		}

		if (geometry.rewrite != RewriteRule::clearBits || geometry.writeUnit != 1) {
			return ResultStatus::notSupported;
		}

		if (geometry.programSize < sectorHeaderBytes || geometry.programSize > maxProgramBytes || geometry.eraseSize % geometry.programSize != 0) {
			return ResultStatus::notSupported;
		}

		if (geometry.eraseSize < sectorHeaderBytes + slotBytes) {
			return ResultStatus::notSupported;
		}

		slotsPerSector = (geometry.eraseSize - sectorHeaderBytes) / slotBytes;

		uint64 regionEnd = (static_cast<uint64>(region.firstEraseUnit) + region.eraseUnitCount) * geometry.eraseSize;
		uint64 addressSpace = static_cast<uint64>(std::numeric_limits<uint32>::max()) + 1U;
		if (regionEnd > geometry.capacity || regionEnd > addressSpace) {
			return ResultStatus::outOfRange;
		}

		return ResultStatus::ok;
	}


	// The address of a byte of a sector, as a raw flash address of the part's unit.
	RawFlashAddress AddressOf(uint32 index, uint32 offset) const {
		uint64 byteAddress = (static_cast<uint64>(region.firstEraseUnit) + index) * geometry.eraseSize + offset;
		RawFlashAddress address;
		address.unit = static_cast<uint32>(byteAddress);
		address.offset = 0;
		return address;
	}


	// The sector age steps before the head in the region: age 0 is the head.
	uint32 IndexBeforeHead(uint32 age) const {
		return (headIndex + region.eraseUnitCount - age) % region.eraseUnitCount;
	}


	// The place in the region of the sector at a ring rank: rank 0 is the tail and ringCount - 1 the head. The sectors of the ring are
	// contiguous in the region, so the place is by rank; the sequences are not, since they skip the damaged sectors.
	uint32 IndexOfRank(uint32 rank) const {
		return IndexBeforeHead(ringCount - 1U - rank);
	}


	// The sequence of the sector at a ring rank. A sector of the ring that is not valid is a state the store cannot read: invalidData.
	ResultStatus SequenceOfRank(uint32 rank, uint32& sequence) {
		SectorHeader header;
		SectorState state = SectorState::blank;
		ResultStatus status = ReadSectorState(IndexOfRank(rank), header, state);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (state != SectorState::valid) {
			return ResultStatus::invalidData;
		}

		sequence = header.sequence;
		return ResultStatus::ok;
	}


	// The store's sector at or after a sequence: the sector with the lowest sequence that is not below it. On found, sequence is that
	// sector's sequence and index is its place in the region. found is false past the head. A sequence with no sector of the store
	// (a skipped one) gives the next sector's, so a position in a skipped run is the next record's.
	ResultStatus LocateSector(uint32& sequence, uint32& index, bool& found) {
		uint32 rank = 0;
		ResultStatus status = LocateRank(sequence, rank, found);
		if (status != ResultStatus::ok || !found) {
			return status;
		}

		index = IndexOfRank(rank);
		return SequenceOfRank(rank, sequence);
	}


	// The lowest ring rank whose sequence is not below sequence. found is false when every sector of the ring is below it.
	ResultStatus LocateRank(uint32 sequence, uint32& rank, bool& found) {
		uint32 low = 0;
		uint32 high = ringCount;
		while (low < high) {
			uint32 middle = low + (high - low) / 2;
			uint32 middleSequence = 0;
			ResultStatus status = SequenceOfRank(middle, middleSequence);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (middleSequence < sequence) {
				low = middle + 1;
			}
			else {
				high = middle;
			}
		}

		rank = low;
		found = low < ringCount;
		return ResultStatus::ok;
	}


	// The place of the cursor's sector. It is looked up again only when the cursor is on another sector than the one it has. A cursor
	// that moves into a skipped run is set to the next sector's first slot. found is false past the head.
	ResultStatus LocateCursorSector(Cursor& cursor, uint32& index, bool& found) {
		if (cursor.sequence != 0 && cursor.indexSequence == cursor.sequence) {
			index = cursor.index;
			found = true;
			return ResultStatus::ok;
		}

		uint32 sequence = cursor.sequence;
		ResultStatus status = LocateSector(sequence, index, found);
		if (status != ResultStatus::ok || !found) {
			return status;
		}

		if (sequence != cursor.sequence) {
			cursor.sequence = sequence;
			cursor.slot = 0;
		}

		cursor.indexSequence = sequence;
		cursor.index = index;
		return ResultStatus::ok;
	}


	// The position of a slot of a sector. Sequences start at 1, so the sector with sequence n holds positions from (n - 1) times the
	// slots of a sector. A slot equal to the sector's slot count is the first position of the next sector.
	uint64 PositionOf(uint32 sequence, uint32 slot) const {
		return static_cast<uint64>(sequence - 1U) * slotsPerSector + slot;
	}


	// Moves cursor forward to the next valid record. An erased slot ends its sector (the head's erased slot ends the store), and a slot
	// whose CRC is bad is passed without a count. ok with the cursor on a valid record; notFound when no valid record follows, with the
	// cursor at the end of the head.
	ResultStatus SkipToValid(Cursor& cursor) {
		std::array<uint8, slotBytes> slot {};
		while (true) {
			uint32 index = 0;
			bool found = false;
			ResultStatus locateStatus = LocateCursorSector(cursor, index, found);
			if (locateStatus != ResultStatus::ok) {
				return locateStatus;
			}

			if (!found) {
				return ResultStatus::notFound;
			}

			if (cursor.slot >= slotsPerSector) {
				cursor.sequence++;
				cursor.slot = 0;
				continue;
			}

			ResultStatus status = ReadSlot(index, cursor.slot, slot);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (IsErased(slot)) {
				if (cursor.sequence == headSequence) {
					return ResultStatus::notFound;
				}

				cursor.sequence++;
				cursor.slot = 0;
				continue;
			}

			if (SlotIsValid(slot)) {
				return ResultStatus::ok;
			}

			cursor.slot++;
		}
	}


	// The key of the first record of a sector. hasKey is false when the first slot is erased or its CRC is bad.
	template <auto keyOf>
	ResultStatus FirstKeyOfSector(uint32 index, std::remove_cvref_t<std::invoke_result_t<decltype(keyOf), const Record&>>& key, bool& hasKey) {
		hasKey = false;
		std::array<uint8, slotBytes> slot {};
		ResultStatus status = ReadSlot(index, 0, slot);
		if (status != ResultStatus::ok || IsErased(slot) || !SlotIsValid(slot)) {
			return status;
		}

		key = keyOf(RecordFromSlot(slot));
		hasKey = true;
		return ResultStatus::ok;
	}


	ResultStatus ReadSectorState(uint32 index, SectorHeader& header, SectorState& state) {
		std::array<uint8, sectorHeaderBytes> bytes {};
		ResultStatus status = ReadBytes(AddressOf(index, 0), bytes);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (IsErased(bytes)) {
			state = SectorState::blank;
			return ResultStatus::ok;
		}

		state = DecodeSectorHeader(bytes, recordSize, header) ? SectorState::valid : SectorState::damaged;
		return ResultStatus::ok;
	}


	ResultStatus ReadSlot(uint32 index, uint32 slot, std::span<uint8> bytes) {
		return ReadSectorBytes(index, sectorHeaderBytes + slot * slotBytes, bytes);
	}


	// Reads bytes of a sector at an offset, as the store has them: the part's bytes, with the head's bytes that are still in the page
	// buffer laid over them. Append has accepted those, and they are on the part only after the page is programmed.
	ResultStatus ReadSectorBytes(uint32 index, uint32 offset, std::span<uint8> bytes) {
		ResultStatus status = ReadBytes(AddressOf(index, offset), bytes);
		if (status != ResultStatus::ok || bufferFill == 0 || index != headIndex) {
			return status;
		}

		uint32 length = static_cast<uint32>(bytes.size());
		uint32 begin = offset > bufferOffset ? offset : bufferOffset;
		uint32 bufferEnd = bufferOffset + bufferFill;
		uint32 end = offset + length < bufferEnd ? offset + length : bufferEnd;
		if (begin < end) {
			std::memcpy(bytes.data() + (begin - offset), pageBuffer.data() + (begin - bufferOffset), end - begin);
		}

		return ResultStatus::ok;
	}


	ResultStatus ReadBytes(RawFlashAddress address, std::span<uint8> bytes) {
		if constexpr (withStatistics) {
			ResultStatus waitStatus = WaitForErase();
			if (waitStatus != ResultStatus::ok) {
				return waitStatus;
			}
		}

		uint64 startMs = TimingStart();
		ResultStatus status = flash.Read(address, bytes);
		TimingEnd(TimedOperation::read, startMs);
		return status;
	}


	// The number of slots before the first erased one. The slots of a sector are programmed in order, so the search is valid.
	ResultStatus CountUsedSlots(uint32 index, uint32& count) {
		uint32 low = 0;
		uint32 high = slotsPerSector;
		std::array<uint8, slotBytes> slot {};
		while (low < high) {
			uint32 middle = low + (high - low) / 2;
			ResultStatus status = ReadSlot(index, middle, slot);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (IsErased(slot)) {
				high = middle;
			}
			else {
				low = middle + 1;
			}
		}

		count = low;
		return ResultStatus::ok;
	}


	bool SlotIsValid(std::span<const uint8> slot) {
		uint64 startMs = TimingStart();
		uint32 computed = ComputeChecksum(slot.first(sizeof(Record)));
		TimingEnd(TimedOperation::checksum, startMs);
		return computed == ByteConverter::Get<uint32, ByteOrder::little>(slot, sizeof(Record));
	}


	static Record RecordFromSlot(std::span<const uint8> slot) {
		std::array<uint8, sizeof(Record)> recordBytes {};
		std::memcpy(recordBytes.data(), slot.data(), sizeof(Record));
		return std::bit_cast<Record>(recordBytes);
	}


	ResultStatus WaitBusy(uint32 timeoutMs) {
		uint64 startMs = TimingStart();
		ResultStatus status = flash.WaitReady(timeoutMs);
		if constexpr (withStatistics) {
			TimingEnd(eraseInFlight && !timingState.eraseWaited ? TimedOperation::erase : TimedOperation::busyWait, startMs);
		}
		else {
			TimingEnd(TimedOperation::busyWait, startMs);
		}

		return status;
	}


	// Waits for the erase in flight to end, once. The program or read that waits for it does not wait again, so the erase is waited for
	// only while it runs, and the wait is erase time. Statistics only: without them the driver's own wait does this.
	ResultStatus WaitForErase() {
		if (!eraseInFlight || timingState.eraseWaited) {
			return ResultStatus::ok;
		}

		ResultStatus status = WaitBusy(busyBoundMs);
		if (status == ResultStatus::ok) {
			timingState.eraseWaited = true;
		}

		return status;
	}


	ResultStatus ProgramAt(RawFlashAddress address, std::span<const uint8> data) {
		if constexpr (withStatistics) {
			ResultStatus waitStatus = WaitForErase();
			if (waitStatus != ResultStatus::ok) {
				return waitStatus;
			}
		}

		uint64 startMs = TimingStart();
		ResultStatus status = flash.Program(address, data);
		TimingEnd(TimedOperation::program, startMs);
		if (status == ResultStatus::ok) {
			counts.programsIssued++;
		}

		return status;
	}


	ResultStatus StartErase(uint32 index) {
		uint64 startMs = TimingStart();
		ResultStatus status = flash.Erase(AddressOf(index, 0));
		TimingEnd(TimedOperation::erase, startMs);
		if (status == ResultStatus::ok) {
			eraseInFlight = true;
			eraseIndex = index;
			counts.sectorsErased++;
			if constexpr (withStatistics) {
				timingState.eraseWaited = false;
			}
		}

		return status;
	}


	// Erases a sector and waits for the erase to end.
	ResultStatus EraseSector(uint32 index) {
		ResultStatus status = StartErase(index);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WaitBusy(busyBoundMs);
		if (status == ResultStatus::ok) {
			eraseInFlight = false;
		}

		return status;
	}


	// Drops the records of the tail sector: they are counted, and the sector leaves the store.
	ResultStatus DropSector(uint32 index) {
		uint32 usedSlots = 0;
		ResultStatus status = CountUsedSlots(index, usedSlots);
		if (status != ResultStatus::ok) {
			return status;
		}

		counts.recordsDropped += usedSlots;
		ringCount--;
		if (ringCount == 0) {
			return ResultStatus::ok;
		}

		// The sector after the dropped one is the new tail. Its sequence is read, since the skipped sequences are not arithmetic.
		return SequenceOfRank(0, tailSequence);
	}


	// Makes a sector blank before it is opened: a sector that is not blank is erased, and when the store is full, the tail's records are dropped.
	ResultStatus ClearSector(uint32 index) {
		SectorHeader header;
		SectorState state = SectorState::blank;
		ResultStatus status = ReadSectorState(index, header, state);
		if (status != ResultStatus::ok || state == SectorState::blank) {
			return status;
		}

		if (ringCount == region.eraseUnitCount && state == SectorState::valid) {
			status = DropSector(index);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return EraseSector(index);
	}


	// Starts the erase of the sector after the head, so the erase runs while the head fills. A full store drops the tail's records here.
	ResultStatus StartEraseAhead() {
		uint32 following = (headIndex + 1) % region.eraseUnitCount;
		if (ringCount == region.eraseUnitCount) {
			ResultStatus dropStatus = DropSector(following);
			if (dropStatus != ResultStatus::ok) {
				return dropStatus;
			}

			return StartErase(following);
		}

		SectorHeader header;
		SectorState state = SectorState::blank;
		ResultStatus status = ReadSectorState(following, header, state);
		if (status != ResultStatus::ok || state == SectorState::blank) {
			return status;
		}

		return StartErase(following);
	}


	// Opens the next sector for the record at GetEndPosition(): the sector is made blank, its header is programmed, and the erase of the
	// one after it starts.
	ResultStatus OpenSector() {
		ResultStatus status = ProgramBuffer();
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 nextIndex = ringCount == 0 ? 0 : (headIndex + 1) % region.eraseUnitCount;
		bool nextErased = eraseInFlight && eraseIndex == nextIndex;
		if (eraseInFlight) {
			status = WaitBusy(busyBoundMs);
			if (status != ResultStatus::ok) {
				return status;
			}

			eraseInFlight = false;
		}

		if (!nextErased) {
			status = ClearSector(nextIndex);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		uint32 sequence = highestSequence + 1;
		std::array<uint8, sectorHeaderBytes> header = EncodeSectorHeader(recordSize, sequence);
		status = ProgramAt(AddressOf(nextIndex, 0), header);
		if (status != ResultStatus::ok) {
			return status;
		}

		headIndex = nextIndex;
		headSequence = sequence;
		highestSequence = sequence;
		if (ringCount == 0) {
			tailSequence = sequence;
		}

		ringCount++;
		headSlots = 0;
		headClosed = false;
		bufferOffset = sectorHeaderBytes;
		bufferFill = 0;

		if (eraseAheadEnabled) {
			return StartEraseAhead();
		}

		return ResultStatus::ok;
	}


	// Programs the page buffer: the bytes from bufferOffset, which lie inside one program unit.
	ResultStatus ProgramBuffer() {
		if (bufferFill == 0) {
			return ResultStatus::ok;
		}

		ResultStatus status = ProgramAt(AddressOf(headIndex, bufferOffset), std::span<const uint8>(pageBuffer.data(), bufferFill));
		if (status != ResultStatus::ok) {
			return status;
		}

		bufferOffset += bufferFill;
		bufferFill = 0;
		return ResultStatus::ok;
	}


	// Copies bytes into the page buffer, and programs each page as it fills. A slot that crosses a page is split there.
	ResultStatus AppendBytes(std::span<const uint8> data) {
		uint32 consumed = 0;
		uint32 total = static_cast<uint32>(data.size());
		while (consumed < total) {
			uint32 position = bufferOffset + bufferFill;
			uint32 pageEnd = (position / geometry.programSize + 1U) * geometry.programSize;
			uint32 room = pageEnd - position;
			uint32 remaining = total - consumed;
			uint32 chunk = room < remaining ? room : remaining;
			std::memcpy(pageBuffer.data() + bufferFill, data.data() + consumed, chunk);
			bufferFill += chunk;
			consumed += chunk;

			if (bufferOffset + bufferFill == pageEnd) {
				ResultStatus status = ProgramBuffer();
				if (status != ResultStatus::ok) {
					return status;
				}
			}
		}

		return ResultStatus::ok;
	}


	// Reads the record at a cursor and moves the cursor past it. The head's end is the first erased slot of the head.
	ResultStatus NextRecord(Cursor& cursor, Record& record) {
		if (!mounted) {
			return ResultStatus::noInit;
		}

		if (ringCount == 0) {
			return ResultStatus::notFound;
		}

		if (cursor.sequence < tailSequence) {
			cursor.sequence = tailSequence;
			cursor.slot = 0;
		}

		std::array<uint8, slotBytes> slot {};
		while (true) {
			uint32 index = 0;
			bool found = false;
			ResultStatus locateStatus = LocateCursorSector(cursor, index, found);
			if (locateStatus != ResultStatus::ok) {
				return locateStatus;
			}

			if (!found) {
				return ResultStatus::notFound;
			}

			if (cursor.slot >= slotsPerSector) {
				cursor.sequence++;
				cursor.slot = 0;
				continue;
			}

			ResultStatus status = ReadSlot(index, cursor.slot, slot);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (IsErased(slot)) {
				if (cursor.sequence == headSequence) {
					return ResultStatus::notFound;
				}

				cursor.sequence++;
				cursor.slot = 0;
				continue;
			}

			cursor.slot++;
			if (!SlotIsValid(slot)) {
				counts.recordsInvalid++;
				return ResultStatus::invalidData;
			}

			std::memcpy(static_cast<void*>(&record), slot.data(), sizeof(Record));
			return ResultStatus::ok;
		}
	}


	uint64 TimingStart() const {
		if constexpr (withStatistics) {
			if (timingState.clock != nullptr) {
				return timingState.clock();
			}
		}

		return 0;
	}


	void TimingEnd(TimedOperation operation, uint64 startMs) {
		if constexpr (withStatistics) {
			if (timingState.clock == nullptr) {
				return;
			}

			uint64 elapsed = timingState.clock() - startMs;
			switch (operation) {
				case TimedOperation::busyWait:
					timingState.totals.busyWaitMs += elapsed;
					break;

				case TimedOperation::program:
					timingState.totals.programMs += elapsed;
					break;

				case TimedOperation::erase:
					timingState.totals.eraseMs += elapsed;
					break;

				case TimedOperation::read:
					timingState.totals.readMs += elapsed;
					break;

				case TimedOperation::checksum:
					timingState.totals.checksumMs += elapsed;
					break;
			}
		}
		else {
			(void)operation;
			(void)startMs;
		}
	}
};


}
