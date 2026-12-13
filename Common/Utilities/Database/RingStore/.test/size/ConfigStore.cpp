#include <Utilities/Database/RingStore/RingStore.h>
#include <Utilities/DataTypes.h>
#include "SizeFlash.h"
#include <cstddef>


// The store without statistics: the mount, an append, a flush, a find and a read of one record, for a 32-byte record.


namespace {


struct SizeSample {
	uint64 time;
	uint8 payload[24];
};


uint64 SizeSampleTime(const SizeSample& sample) {
	return sample.time;
}


}


uint64 SizeRun(const uint8* data, std::size_t length) {
	static SizeFlash flash;
	static RingStore::Store<SizeSample, SizeSampleTime> store(flash, RingStore::Region{ 0, 16 });
	uint64 sum = static_cast<uint64>(length);
	sum += static_cast<uint64>(store.Mount());

	SizeSample sample {};
	sample.time = data[0];
	sum += static_cast<uint64>(store.Append(sample));
	sum += static_cast<uint64>(store.Flush());

	RingStore::Store<SizeSample, SizeSampleTime>::Cursor cursor;
	sum += static_cast<uint64>(store.Find(data[1], cursor));
	sum += static_cast<uint64>(cursor.Next(sample));
	return sum;
}
