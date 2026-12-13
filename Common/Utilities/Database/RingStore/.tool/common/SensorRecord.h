#pragma once
#include <cstddef>
#include <cstdint>


// The record of the nRF52840 ring store demos and of the ring store download demo, shared with the PC tool that decodes the store. The order of
// the fields keeps every field on its natural alignment, so the record is 32 bytes with no padding and no packing.


// The record of the owner's scenario: a Unix time, then the gyroscope, the accelerometer, the heart rate and the position.
struct SensorRecord {
	std::uint64_t unixMs;          // milliseconds since 1970
	std::int32_t latitude;         // 1e-7 deg
	std::int32_t longitude;        // 1e-7 deg
	std::int16_t gyro[3];          // 0.01 deg/s
	std::int16_t accel[3];         // mg
	std::uint16_t heartRate;       // 0.1 bpm
	std::int16_t altitude;         // m
};


static_assert(sizeof(SensorRecord) == 32U, "SensorRecord is 32 bytes");
static_assert(offsetof(SensorRecord, unixMs) == 0U, "unixMs is at offset 0");
static_assert(offsetof(SensorRecord, latitude) == 8U, "latitude is at offset 8");
static_assert(offsetof(SensorRecord, longitude) == 12U, "longitude is at offset 12");
static_assert(offsetof(SensorRecord, gyro) == 16U, "gyro is at offset 16");
static_assert(offsetof(SensorRecord, accel) == 22U, "accel is at offset 22");
static_assert(offsetof(SensorRecord, heartRate) == 28U, "heartRate is at offset 28");
static_assert(offsetof(SensorRecord, altitude) == 30U, "altitude is at offset 30");


// The time of record number 0 and the spacing of the times: record number index has the time firstUnixMs + index * recordSpacingMs,
// so a record read back gives its number from its time.
inline constexpr std::uint64_t firstUnixMs = 1765584000000ULL;
inline constexpr std::uint64_t recordSpacingMs = 10ULL;


// An integer hash of the record number, mixed with a salt, so every field draws its own bits.
inline std::uint32_t MixRecordBits(std::uint32_t index, std::uint32_t salt) {
	std::uint32_t value = index * 0x9E3779B1U + salt * 0x85EBCA77U;
	value ^= value >> 16U;
	value *= 0x7FEB352DU;
	value ^= value >> 15U;
	value *= 0x846CA68BU;
	value ^= value >> 16U;
	return value;
}


// The record of number index. The time follows from the number; the other fields are a hash of the number, kept in plausible ranges, so
// no record repeats its neighbour.
inline SensorRecord MakeRecord(std::uint32_t index) {
	SensorRecord record{};
	record.unixMs = firstUnixMs + static_cast<std::uint64_t>(index) * recordSpacingMs;
	record.latitude = 557500000 + static_cast<std::int32_t>(MixRecordBits(index, 1U) % 20000U) - 10000;
	record.longitude = 376000000 + static_cast<std::int32_t>(MixRecordBits(index, 2U) % 20000U) - 10000;
	for (std::uint32_t axis = 0; axis < 3U; axis++) {
		record.gyro[axis] = static_cast<std::int16_t>(static_cast<std::int32_t>(MixRecordBits(index, 3U + axis) % 4000U) - 2000);
		record.accel[axis] = static_cast<std::int16_t>(static_cast<std::int32_t>(MixRecordBits(index, 6U + axis) % 4000U) - 2000);
	}

	record.heartRate = static_cast<std::uint16_t>(400U + MixRecordBits(index, 9U) % 1401U);
	record.altitude = static_cast<std::int16_t>(100U + MixRecordBits(index, 10U) % 500U);
	return record;
}
