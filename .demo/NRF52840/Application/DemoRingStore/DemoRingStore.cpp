#include <DemoRingStore/DemoRingStore.h>
#include <Bsp.h>
#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/Nor/IC/W25Q128JV.h>
#include <Drivers/Memory/Nor/SpiNor.h>
#include <Drivers/Memory/Nor/SpiNorBlockView.h>
#include <Protocols/Rtt/RttChannel.h>
#include <Utilities/Database/RingStore/Format.h>
#include <Utilities/Database/RingStore/RingStore.h>
#include <SensorRecord.h>
#include <array>
#include <cstddef>
#include <cstring>
#include <span>


// Every rate is printed in Mbit/s, the unit of the bus speed, with records per second and KB per second (1024 bytes) beside it. The
// StoreTiming fields hold microseconds, because the store's clock is the microsecond clock of ClockMicros below.


namespace DemoRingStore {
namespace {


// The console: RTT channel 0, 1 KB up and 64 bytes down. System::console writes to it through the handler set in Run.
RttChannel<1024, 64> rtt;


// The flash of the module: the same chip and bus as the NOR test.
SpiFlashBus<SpiAdapterNRF52> bus(Bsp::flashSpi);
SpiNor<Address3> flash(bus, SpiNor<Address3>::Config{ .busyTimeoutMs = 0, .chipIndex = 0, .part = &SpiNorIC::W25Q128JV });


// The compile-time options (CMake): the SPI clock of the flash in MHz (8, 16 or 32), the erase unit of the store in KB (4 or 64), the
// size of the store's region in KB, and the region's start in bytes. The start is a multiple of the erase unit.
constexpr uint32 flashClockMhz = VHAL_RING_STORE_SPIM_MHZ;
static_assert(flashClockMhz == 8U || flashClockMhz == 16U || flashClockMhz == 32U, "VHAL_RING_STORE_SPIM_MHZ must be 8, 16 or 32");
constexpr uint32 eraseKb = VHAL_RING_STORE_ERASE_KB;
static_assert(eraseKb == 4U || eraseKb == 64U, "VHAL_RING_STORE_ERASE_KB must be 4 or 64");
constexpr uint32 eraseBytes = eraseKb * 1024U;
constexpr uint32 regionKb = VHAL_RING_STORE_REGION_KB;
constexpr uint32 regionBytes = regionKb * 1024U;
static_assert(regionBytes % eraseBytes == 0U, "VHAL_RING_STORE_REGION_KB must be a whole number of erase units");
constexpr uint32 regionStart = VHAL_RING_STORE_REGION_START;
static_assert(regionStart % eraseBytes == 0U, "VHAL_RING_STORE_REGION_START must be a multiple of the erase unit");
constexpr uint32 firstEraseUnit = regionStart / eraseBytes;
constexpr uint32 eraseUnitCount = regionBytes / eraseBytes;
static_assert(eraseUnitCount >= 2U, "the store needs at least two erase units");


// The time of a record for the store: its Unix time in milliseconds.
uint64 SensorTime(const SensorRecord& record) {
	return record.unixMs;
}


// The store over the region: the 4 KB sectors of the part, or the 64 KB blocks through the view.
#if VHAL_RING_STORE_ERASE_KB == 64
SpiNorBlockView<SpiNor<Address3>, 65536U> storeView(flash);
#endif

IRawFlash& StoreFlash() {
#if VHAL_RING_STORE_ERASE_KB == 64
	return storeView;
#else
	return flash;
#endif
}


using SensorStore = RingStore::Store<SensorRecord, SensorTime, true>;
SensorStore store(StoreFlash(), RingStore::Region{ firstEraseUnit, eraseUnitCount });


// The bytes of a slot on the part: the record and its CRC-32, and the number of slots in a sector (the sector header is 32 bytes).
constexpr uint32 slotBytes = static_cast<uint32>(sizeof(SensorRecord)) + RingStore::slotChecksumBytes;
constexpr uint64 slotsPerSector = (eraseBytes - RingStore::sectorHeaderBytes) / slotBytes;


// The clock of the store, in microseconds. The core tick is a 32-bit cycle count that wraps about every 67 s at 64 MHz, so the clock keeps the
// wrapped high bits itself. The store calls the clock around each call to the part, so the longest gap between two calls is one erase (about
// 2 s), far inside one wrap.
uint64 clockHighBits = 0;
uint32 clockLastTick = 0;


uint64 ClockMicros() {
	uint32 tick = System::GetCoreTick();
	if (tick < clockLastTick) {
		clockHighBits += 1ULL << 32U;
	}

	clockLastTick = tick;
	uint64 cycles = clockHighBits + tick;
	return cycles * 1000000ULL / System::GetCoreClock();
}


// The number of the next record to append. It counts only the records the store has accepted.
uint32 nextIndex = 0;

// True while erase-ahead is on, so the usable sectors are one fewer than the sectors of the region.
bool eraseAheadOn = true;


// The console of System, which the handler routes to rtt.
Console& Out() {
	return System::console;
}


void PrintStatus(ResultStatus status) {
	Out() << "status " << static_cast<uint32>(status);
}


// A rate of bytes over a time in microseconds, in Mbit/s with two decimals. Mbit/s is bits per microsecond.
void PrintMbit(uint64 bytes, uint64 micros) {
	uint64 hundredths = micros == 0 ? 0 : bytes * 800ULL / micros;
	Out() << hundredths / 100ULL << "." << (hundredths % 100ULL < 10ULL ? "0" : "") << hundredths % 100ULL << " Mbit/s";
}


// A count per second over a time in microseconds, as an integer.
void PrintPerSecond(uint64 count, uint64 micros) {
	Out() << (micros == 0 ? 0ULL : count * 1000000ULL / micros);
}


// A part of a total, as a whole percentage.
void PrintShare(uint64 part, uint64 total) {
	Out() << (total == 0 ? 0ULL : part * 100ULL / total) << "%";
}


uint64 Difference(uint64 after, uint64 before) {
	return after >= before ? after - before : 0ULL;
}


RingStore::StoreCounts CountsDifference(const RingStore::StoreCounts& after, const RingStore::StoreCounts& before) {
	RingStore::StoreCounts difference;
	difference.recordsAppended = Difference(after.recordsAppended, before.recordsAppended);
	difference.recordsDropped = Difference(after.recordsDropped, before.recordsDropped);
	difference.recordsInvalid = Difference(after.recordsInvalid, before.recordsInvalid);
	difference.programsIssued = Difference(after.programsIssued, before.programsIssued);
	difference.sectorsErased = Difference(after.sectorsErased, before.sectorsErased);
	return difference;
}


RingStore::StoreTiming TimingDifference(const RingStore::StoreTiming& after, const RingStore::StoreTiming& before) {
	RingStore::StoreTiming difference;
	difference.busyWaitMs = Difference(after.busyWaitMs, before.busyWaitMs);
	difference.programMs = Difference(after.programMs, before.programMs);
	difference.eraseMs = Difference(after.eraseMs, before.eraseMs);
	difference.readMs = Difference(after.readMs, before.readMs);
	difference.checksumMs = Difference(after.checksumMs, before.checksumMs);
	return difference;
}


// The usable sectors of the region: with erase-ahead, the sector after the head holds the erase, so the ring keeps one sector less.
uint64 UsableSectors() {
	return eraseAheadOn ? eraseUnitCount - 1U : eraseUnitCount;
}


// Appends the record with the next number. The latency of the call goes into worstUs when it is the largest so far.
ResultStatus AppendTimed(uint64& worstUs) {
	SensorRecord record = MakeRecord(nextIndex);
	uint64 start = ClockMicros();
	ResultStatus status = store.Append(record);
	uint64 latency = ClockMicros() - start;
	if (latency > worstUs) {
		worstUs = latency;
	}

	if (status == ResultStatus::ok) {
		nextIndex++;
	}

	return status;
}


// The figures of one phase: its wall time, its worst Append, and the counts and timing of the store during it.
struct PhaseStats {
	uint64 elapsedUs = 0;
	uint64 worstUs = 0;
	RingStore::StoreCounts counts;
	RingStore::StoreTiming timing;
};


// Appends count records back to back, then flushes. The figures are the store's change over the phase.
ResultStatus WritePhase(uint64 count, PhaseStats& stats) {
	RingStore::StoreCounts countsBefore = store.Counts();
	RingStore::StoreTiming timingBefore = store.Timing();
	stats.worstUs = 0;

	uint64 start = ClockMicros();
	ResultStatus status = ResultStatus::ok;
	for (uint64 done = 0; done < count && status == ResultStatus::ok; done++) {
		status = AppendTimed(stats.worstUs);
	}

	if (status == ResultStatus::ok) {
		status = store.Flush();
	}

	stats.elapsedUs = ClockMicros() - start;
	stats.counts = CountsDifference(store.Counts(), countsBefore);
	stats.timing = TimingDifference(store.Timing(), timingBefore);
	return status;
}


// Prints the figures of a write phase: the records and rates, the timing shares, and the counts with the worst Append.
void PrintWritePhase(uint32 number, const char* name, const PhaseStats& stats) {
	uint64 records = stats.counts.recordsAppended;
	Out() << number << " " << name << " records " << records << " usable sectors " << UsableSectors() << " of " << eraseUnitCount
		<< " erase ahead " << (eraseAheadOn ? "on" : "off") << " time " << stats.elapsedUs << " us records/s ";
	PrintPerSecond(records, stats.elapsedUs);
	Out() << " payload ";
	PrintMbit(records * sizeof(SensorRecord), stats.elapsedUs);
	Out() << " KB/s " << (stats.elapsedUs == 0 ? 0ULL : records * sizeof(SensorRecord) * 1000000ULL / 1024ULL / stats.elapsedUs);
	Out() << " slots ";
	PrintMbit(records * slotBytes, stats.elapsedUs);
	Out() << Console::endl;

	const RingStore::StoreTiming& timing = stats.timing;
	uint64 accounted = timing.busyWaitMs + timing.programMs + timing.eraseMs + timing.readMs + timing.checksumMs;
	uint64 other = Difference(stats.elapsedUs, accounted);
	Out() << number << " timing busy ";
	PrintShare(timing.busyWaitMs, stats.elapsedUs);
	Out() << " program ";
	PrintShare(timing.programMs, stats.elapsedUs);
	Out() << " erase ";
	PrintShare(timing.eraseMs, stats.elapsedUs);
	Out() << " read ";
	PrintShare(timing.readMs, stats.elapsedUs);
	Out() << " checksum ";
	PrintShare(timing.checksumMs, stats.elapsedUs);
	Out() << " other ";
	PrintShare(other, stats.elapsedUs);
	Out() << " us: busy " << timing.busyWaitMs << " program " << timing.programMs << " erase " << timing.eraseMs << " read " << timing.readMs
		<< " checksum " << timing.checksumMs << " other " << other << Console::endl;

	Out() << number << " counts dropped " << stats.counts.recordsDropped << " erased " << stats.counts.sectorsErased << " programs "
		<< stats.counts.programsIssued << " worst append " << stats.worstUs << " us" << Console::endl;
}


// Phase 1: the format. The time and the erase rate of the region.
ResultStatus FormatPhase() {
	uint64 start = ClockMicros();
	ResultStatus status = store.Format();
	uint64 micros = ClockMicros() - start;
	Out() << "1 format units " << eraseUnitCount << " of " << eraseKb << " KB status " << static_cast<uint32>(status) << " time " << micros
		<< " us erase ";
	PrintMbit(regionBytes, micros);
	Out() << " units/s ";
	PrintPerSecond(eraseUnitCount, micros);
	Out() << Console::endl;
	return status;
}


// Phase 2: a burst into the erased region, one ring's worth of usable sectors, so no sector is reused.
ResultStatus BurstPhase() {
	PhaseStats stats;
	ResultStatus status = WritePhase(UsableSectors() * slotsPerSector, stats);
	PrintWritePhase(2, "burst", stats);
	return status;
}


// Phase 3: the wrapped steady state. Two passes of the region, so every sector is erased before it is opened again.
ResultStatus SteadyPhase() {
	PhaseStats stats;
	ResultStatus status = WritePhase(2ULL * eraseUnitCount * slotsPerSector, stats);
	PrintWritePhase(3, "steady", stats);
	return status;
}


// One paced run: the producer is due records = elapsed * rate / 10^6, and the main loop appends while written is below due. The lag is
// the records due and not yet written, measured before each drain. Each figure goes to the caller.
struct PacedResult {
	uint64 writtenRecords = 0;
	uint64 maxLag = 0;
	uint64 finalLag = 0;
	uint64 worstUs = 0;
	uint64 windowUs = 0;
};


ResultStatus RunPaced(uint32 rate, uint64 windowUs, PacedResult& result) {
	result = PacedResult();
	result.windowUs = windowUs;
	uint64 start = ClockMicros();
	while (true) {
		uint64 elapsed = ClockMicros() - start;
		uint64 due = elapsed * rate / 1000000ULL;
		if (elapsed >= windowUs) {
			result.finalLag = due - result.writtenRecords;
			break;
		}

		uint64 lag = due - result.writtenRecords;
		if (lag > result.maxLag) {
			result.maxLag = lag;
		}

		while (result.writtenRecords < due) {
			ResultStatus status = AppendTimed(result.worstUs);
			if (status != ResultStatus::ok) {
				return status;
			}

			result.writtenRecords++;
		}
	}

	return ResultStatus::ok;
}


// Phase 4: the paced producers in the wrapped state, for each rate, with erase-ahead on and then off.
constexpr std::array<uint32, 4> pacedRates = { 100U, 1000U, 5000U, 10000U };
constexpr uint64 pacedWindowUs = 3000000ULL;


ResultStatus PacedPhase() {
	ResultStatus status = ResultStatus::ok;
	for (uint32 pass = 0; pass < 2U && status == ResultStatus::ok; pass++) {
		eraseAheadOn = pass == 0U;
		store.SetEraseAhead(eraseAheadOn);
		for (uint32 rate : pacedRates) {
			PacedResult result;
			status = RunPaced(rate, pacedWindowUs, result);
			if (status != ResultStatus::ok) {
				break;
			}

			Out() << "4 paced erase ahead " << (eraseAheadOn ? "on" : "off") << " rate " << rate << " records/s window " << result.windowUs
				<< " us written " << result.writtenRecords << " achieved ";
			PrintPerSecond(result.writtenRecords, result.windowUs);
			Out() << " records/s max lag " << result.maxLag << " records (" << result.maxLag * sizeof(SensorRecord) << " bytes) final lag "
				<< result.finalLag << " kept up " << (result.finalLag <= 1U ? "yes" : "no") << " worst append " << result.worstUs << " us"
				<< Console::endl;
		}
	}

	eraseAheadOn = true;
	store.SetEraseAhead(true);
	return status;
}


// Phase 5: the read-back. Every record from the first one the store holds is checked against its number, byte by byte.
ResultStatus ReadBackPhase() {
	SensorStore::Cursor cursor;
	ResultStatus status = store.Find(0, cursor);
	if (status != ResultStatus::ok) {
		Out() << "5 find status " << static_cast<uint32>(status) << Console::endl;
		return status;
	}

	uint64 start = ClockMicros();
	uint64 records = 0;
	uint64 invalid = 0;
	uint64 mismatchedRecords = 0;
	uint64 mismatchedBytes = 0;
	uint64 sequenceBreaks = 0;
	bool haveFirst = false;
	uint64 previousIndex = 0;
	while (true) {
		SensorRecord record{};
		ResultStatus next = cursor.Next(record);
		if (next == ResultStatus::notFound) {
			break;
		}

		if (next == ResultStatus::invalidData) {
			invalid++;
			continue;
		}

		if (next != ResultStatus::ok) {
			status = next;
			break;
		}

		records++;
		uint64 index = record.unixMs >= firstUnixMs ? (record.unixMs - firstUnixMs) / recordSpacingMs : 0ULL;
		if (haveFirst && index != previousIndex + 1U) {
			sequenceBreaks++;
		}

		haveFirst = true;
		previousIndex = index;

		SensorRecord expected = MakeRecord(static_cast<uint32>(index));
		std::array<uint8, sizeof(SensorRecord)> got{};
		std::array<uint8, sizeof(SensorRecord)> want{};
		std::memcpy(got.data(), &record, sizeof(SensorRecord));
		std::memcpy(want.data(), &expected, sizeof(SensorRecord));
		uint64 differing = 0;
		for (std::size_t offset = 0; offset < sizeof(SensorRecord); offset++) {
			if (got[offset] != want[offset]) {
				differing++;
			}
		}

		if (differing != 0U) {
			mismatchedRecords++;
			mismatchedBytes += differing;
		}
	}

	uint64 micros = ClockMicros() - start;
	Out() << "5 read back records " << records << " invalid " << invalid << " mismatched records " << mismatchedRecords << " mismatched bytes "
		<< mismatchedBytes << " sequence breaks " << sequenceBreaks << " time " << micros << " us payload ";
	PrintMbit(records * sizeof(SensorRecord), micros);
	Out() << " status " << static_cast<uint32>(status) << Console::endl;
	return status;
}


// The counts of the store since the format, and the number of the last record appended.
void PrintTotals() {
	const RingStore::StoreCounts& counts = store.Counts();
	Out() << "counts appended " << counts.recordsAppended << " dropped " << counts.recordsDropped << " invalid " << counts.recordsInvalid
		<< " programs " << counts.programsIssued << " sectors erased " << counts.sectorsErased << " sectors in ring " << store.SectorCount()
		<< Console::endl;
}


// Runs the phases in order. A phase that fails ends the run; the phases after it are not run.
void RunPhases() {
	ResultStatus status = FormatPhase();
	if (status != ResultStatus::ok) {
		return;
	}

	status = BurstPhase();
	if (status != ResultStatus::ok) {
		return;
	}

	status = SteadyPhase();
	if (status != ResultStatus::ok) {
		return;
	}

	status = PacedPhase();
	if (status != ResultStatus::ok) {
		return;
	}

	ReadBackPhase();
	PrintTotals();
}


}


void Run() {
	rtt.Start();
	System::SetWriteHandler([](const char* text, size_t length) {
		rtt.Write(text, length);
	});
	System::SetReadHandler([]() -> int {
		return rtt.Read();
	});

	Out() << "nRF52840 ring store: spi " << flashClockMhz << " MHz, erase " << eraseKb << " KB, region " << regionKb << " KB at " << regionStart
		<< ", slots per sector " << slotsPerSector << ", record " << static_cast<uint32>(sizeof(SensorRecord)) << " B" << Console::endl;

	SpiAdapterNRF52::Parameters parameters;
	parameters.maxSpeedHz = flashClockMhz * 1000000U;
	parameters.chipSelectPin = &Bsp::flashChipSelect;
	Result<uint32> set = Bsp::flashSpi.SetParameters(parameters);
	if (!set.IsOk()) {
		Out() << "spi setup failed, no phase can run" << Console::endl;
		Out() << "done" << Console::endl;
		return;
	}

	Out() << "spi clock " << set.Value() << " Hz" << Console::endl;

	ResultStatus status = flash.Init();
	Out() << "init ";
	PrintStatus(status);
	Out() << Console::endl;
	if (status != ResultStatus::ok) {
		Out() << "done" << Console::endl;
		return;
	}

	store.SetClock(ClockMicros);
	RunPhases();
	Out() << "done" << Console::endl;
}


}
