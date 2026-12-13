#include <Utilities/Database/RecordLog/Log.h>
#include <Utilities/DataTypes.h>
#include "SizeFlash.h"
#include <cstddef>


// The log with statistics: the same calls as ConfigLog, with the clock set and the timing read back.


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
	static RecordLog::Log<SizeSample, SizeSampleTime, true> log(flash, RecordLog::Region{ 0, 16 });
	log.SetClock(&SizeClock);
	uint64 sum = static_cast<uint64>(length);
	sum += static_cast<uint64>(log.Mount());

	SizeSample sample {};
	sample.time = data[0];
	sum += static_cast<uint64>(log.Append(sample));
	sum += static_cast<uint64>(log.Flush());

	RecordLog::Log<SizeSample, SizeSampleTime, true>::Cursor cursor;
	sum += static_cast<uint64>(log.Find(data[1], cursor));
	sum += static_cast<uint64>(cursor.Next(sample));
	sum += log.Timing().busyWaitMs;
	return sum;
}
