#include <Utilities/Database/RingStore/RingStore.h>
#include "TestSupport.h"
#include <cstdio>


// The statistics build of the store on the simulated clock, and the erase-ahead overlap. The clock moves only when the driver waits (a
// busy part, a delay) or the test moves it, so the times are the part's operation times, and the CPU work costs nothing here.
// The 1 MB runs write 32768 records of 32 bytes into a 32-sector region, which wraps, so erases run. Each run is paced like a sensor
// (one record every 10 ms of the clock) or back to back, with the erase-ahead on or off.


namespace {


using namespace RingStoreTest;


// The timing of a small script, derived by hand. The header program is busy for 3 ms. The erase-ahead reads the next sector's header
// straight after it, and that read waits 3 ms for busy (a read waits for the part too). The page program is then issued at 3 ms and is busy
// until 6 ms, so the flush's program waits 3 ms in its call, and the flush is busy for 3 ms, which the flush waits for. The script ends at 9 ms.
// The three programs are the header, the page and the flush.
void TestTimingOfSmallScript() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStoreWithStatistics store(rig.flash, RingStore::Region{ 0, 16 });
	store.SetClock(&SimulatedMs);
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 8; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}
	RING_STORE_EQ(store.Flush(), ResultStatus::ok);

	const RingStore::StoreTiming& timing = store.Timing();
	RING_STORE_EQ(timing.busyWaitMs, 3);
	RING_STORE_EQ(timing.readMs, 3);
	RING_STORE_EQ(timing.programMs, 3);
	RING_STORE_EQ(timing.eraseMs, 0);
	RING_STORE_EQ(timing.checksumMs, 0);
	RING_STORE_EQ(store.Counts().programsIssued, 3);
	RING_STORE_EQ(System::GetMs(), 9);
}


struct MegabyteRun {
	uint64 elapsedMs = 0;
	uint64 worstLagMs = 0;
	uint64 sectorsErased = 0;
	uint64 recordsDropped = 0;
	RingStore::StoreTiming timing;
};


// Writes 1 MB of records (32768) into the 32-sector region. paced: the test moves the clock to each record's time before the append, and
// the worst lag is the largest time by which an append ends after its record's time, so a stall of the store shows as a lag.
MegabyteRun RunMegabyte(bool eraseAhead, bool paced) {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStoreWithStatistics store(rig.flash, RingStore::Region{ 0, 32 });
	store.SetClock(&SimulatedMs);
	store.SetEraseAhead(eraseAhead);
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);

	const uint32 recordCount = 32768;
	uint64 start = System::GetMs();
	uint64 worstLagMs = 0;
	for (uint32 index = 0; index < recordCount; index++) {
		Sample sample = MakeSample(index);
		sample.time = start + static_cast<uint64>(index) * 10ULL;
		if (paced && System::GetMs() < sample.time) {
			VhalSim::SetMs(sample.time);
		}

		RING_STORE_EQ(store.Append(sample), ResultStatus::ok);
		if (paced && System::GetMs() > sample.time && System::GetMs() - sample.time > worstLagMs) {
			worstLagMs = System::GetMs() - sample.time;
		}
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	MegabyteRun run;
	run.elapsedMs = System::GetMs() - start;
	run.worstLagMs = worstLagMs;
	run.sectorsErased = store.Counts().sectorsErased;
	run.recordsDropped = store.Counts().recordsDropped;
	run.timing = store.Timing();
	return run;
}


void PrintRun(const char* label, const MegabyteRun& run) {
	std::printf("%s: %llu ms simulated, worst append lag %llu ms, %llu sectors erased, %llu records dropped, busy wait %llu ms, "
		"program calls %llu ms, erase calls %llu ms, read calls %llu ms\n",
		label, static_cast<unsigned long long>(run.elapsedMs), static_cast<unsigned long long>(run.worstLagMs),
		static_cast<unsigned long long>(run.sectorsErased), static_cast<unsigned long long>(run.recordsDropped),
		static_cast<unsigned long long>(run.timing.busyWaitMs), static_cast<unsigned long long>(run.timing.programMs),
		static_cast<unsigned long long>(run.timing.eraseMs), static_cast<unsigned long long>(run.timing.readMs));
}


// The sensor-paced run: 32768 records at 10 ms each. The erase of a sector (45 ms) is hidden in the 1.1 s the sector takes to fill when
// the erase-ahead runs, so an append ends within a few milliseconds of its record's time. Without it, the append that opens a sector
// waits for the erase, and that lag is the erase time. The end of the run is the sensor's, in both.
void TestEraseAheadOverlapPaced() {
	MegabyteRun ahead = RunMegabyte(true, true);
	MegabyteRun plain = RunMegabyte(false, true);
	PrintRun("paced, erase-ahead on", ahead);
	PrintRun("paced, erase-ahead off", plain);

	RING_STORE_TRUE(ahead.sectorsErased > 200);
	RING_STORE_EQ(ahead.sectorsErased, plain.sectorsErased + 1);
	RING_STORE_EQ(ahead.recordsDropped, plain.recordsDropped + 112);
	RING_STORE_TRUE(ahead.elapsedMs <= 32767ULL * 10ULL + 100ULL);
	RING_STORE_TRUE(ahead.worstLagMs <= 10U);
	RING_STORE_TRUE(plain.worstLagMs >= 45U);
}


// Back to back, with no time between records: the part cannot program while it erases, so the erase-ahead gains nothing here. Both
// runs wait for the erase and the program of each page in turn. Reported, not asserted against a number.
void TestEraseAheadBackToBack() {
	MegabyteRun ahead = RunMegabyte(true, false);
	MegabyteRun plain = RunMegabyte(false, false);
	PrintRun("back to back, erase-ahead on", ahead);
	PrintRun("back to back, erase-ahead off", plain);
	// The erase-ahead erases the sector after the last head when that head opens, one sector before the plain run would at the next
	// open. So it has one more erase, and its drops are one sector (112 records) ahead.
	RING_STORE_EQ(ahead.sectorsErased, plain.sectorsErased + 1);
	RING_STORE_EQ(ahead.recordsDropped, plain.recordsDropped + 112);
}


struct WrappedRun {
	uint64 sectorsErased = 0;
	uint64 programsIssued = 0;
	RingStore::StoreTiming timing;
};


// 1000 records, back to back, into a 4-sector region: the store wraps, and every sector after the first lap is erased before it is
// programmed. The clock moves only in the store's waits, so each erase's wait is the whole sector erase time.
WrappedRun RunWrapped(bool eraseAhead) {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStoreWithStatistics store(rig.flash, RingStore::Region{ 0, 4 });
	store.SetClock(&SimulatedMs);
	store.SetEraseAhead(eraseAhead);
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 1000; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	WrappedRun run;
	run.sectorsErased = store.Counts().sectorsErased;
	run.programsIssued = store.Counts().programsIssued;
	run.timing = store.Timing();
	return run;
}


// The wait for an erase is erase time, with the erase-ahead on and off. Each erase is waited for in full, so eraseMs holds at least the
// sim's sector erase time per erased sector. A program waits at most its own busy time (3 ms), so programMs, which holds the programs
// and the driver's wait before each, is at most 3 ms per program: an erase wait in it would be 45 ms.
void TestEraseWaitIsEraseTime() {
	const uint64 sectorEraseMs = SimNorTiming::Typical().sectorEraseMs;
	const uint64 programBusyMs = SimNorTiming::Typical().programMs;
	const bool choices[2] = { true, false };
	for (bool eraseAhead : choices) {
		WrappedRun run = RunWrapped(eraseAhead);
		RING_STORE_TRUE(run.sectorsErased >= 4);
		RING_STORE_TRUE(run.timing.eraseMs >= run.sectorsErased * sectorEraseMs);
		RING_STORE_TRUE(run.timing.programMs <= run.programsIssued * programBusyMs);
	}
}


}


int main() {
	TestTimingOfSmallScript();
	TestEraseAheadOverlapPaced();
	TestEraseAheadBackToBack();
	TestEraseWaitIsEraseTime();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRingStoreTiming: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRingStoreTiming: all checks passed\n");
	return 0;
}
