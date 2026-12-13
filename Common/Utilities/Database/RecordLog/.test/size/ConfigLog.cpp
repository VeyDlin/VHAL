#include <Utilities/Database/RecordLog/Log.h>
#include <Utilities/DataTypes.h>
#include "SizeFlash.h"
#include <cstddef>


// The log without statistics: the mount, an append, a flush, a find and a read of one record, for a 32-byte record.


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
	static RecordLog::Log<SizeSample, SizeSampleTime> log(flash, RecordLog::Region{ 0, 16 });
	uint64 sum = static_cast<uint64>(length);
	sum += static_cast<uint64>(log.Mount());

	SizeSample sample {};
	sample.time = data[0];
	sum += static_cast<uint64>(log.Append(sample));
	sum += static_cast<uint64>(log.Flush());

	RecordLog::Log<SizeSample, SizeSampleTime>::Cursor cursor;
	sum += static_cast<uint64>(log.Find(data[1], cursor));
	sum += static_cast<uint64>(cursor.Next(sample));
	return sum;
}
