#include <Utilities/Database/RingStore/RingStore.h>
#include <Utilities/DataTypes.h>
#include "SizeFlash.h"
#include <cstddef>


// The store with statistics: the same calls as ConfigStore, with the clock set and the timing read back.


namespace {


struct SizeSample {
	uint64 time;
	uint8 payload[24];
};


uint64 SizeSampleTime(const SizeSample& sample) {
	return sample.time;
}


uint64 SizeClock() {
	return 0;
}


}


uint64 SizeRun(const uint8* data, std::size_t length) {
	static SizeFlash flash;
	static RingStore::Store<SizeSample, SizeSampleTime, true> store(flash, RingStore::Region{ 0, 16 });
	store.SetClock(&SizeClock);
	uint64 sum = static_cast<uint64>(length);
	sum += static_cast<uint64>(store.Mount());

	SizeSample sample {};
	sample.time = data[0];
	sum += static_cast<uint64>(store.Append(sample));
	sum += static_cast<uint64>(store.Flush());

	RingStore::Store<SizeSample, SizeSampleTime, true>::Cursor cursor;
	sum += static_cast<uint64>(store.Find(data[1], cursor));
	sum += static_cast<uint64>(cursor.Next(sample));
	sum += store.Timing().busyWaitMs;
	return sum;
}
