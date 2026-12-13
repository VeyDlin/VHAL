#pragma once
#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/Nor/IC/W25Q16JV.h>
#include <Drivers/Memory/Nor/SpiNor.h>
#include <Utilities/Database/RingStore/RingStore.h>
#include <Utilities/DataTypes.h>
#include "SimSpiNor.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <span>
#include <vector>


// The shared parts of the ring store tests: the 32-byte test record, a W25Q16JV model behind the SPI NOR driver, the expectation macros,
// and an independent CRC-32, bitwise and written out here, so no test takes its expected CRC from the store's own engine.


namespace RingStoreTest {


// The test record: 32 bytes of a time, the gyro and accelerometer axes, the heart rate, the position and padding.
struct Sample {
	uint64 time;
	int16 gyro[3];
	int16 accel[3];
	uint8 heartRate;
	uint8 padding[3];
	int32 latitude;
	int32 longitude;
};


static_assert(sizeof(Sample) == 32, "the test record is 32 bytes");


inline uint64 SampleTime(const Sample& sample) {
	return sample.time;
}


using TestStore = RingStore::Store<Sample, SampleTime>;
using TestStoreWithStatistics = RingStore::Store<Sample, SampleTime, true>;


// The first time of the script, and the spacing of its records: 10 ms.
inline constexpr uint64 firstSampleTime = 1000000ULL;
inline constexpr uint64 sampleSpacingMs = 10ULL;


// Record number index of the script: a fixed pattern of every field, so a record read back can be checked against its number.
inline Sample MakeSample(uint32 index) {
	Sample sample {};
	sample.time = firstSampleTime + static_cast<uint64>(index) * sampleSpacingMs;
	sample.gyro[0] = static_cast<int16>(index);
	sample.gyro[1] = static_cast<int16>(0 - static_cast<int32>(index));
	sample.gyro[2] = static_cast<int16>(index * 3U);
	sample.accel[0] = static_cast<int16>(index * 5U);
	sample.accel[1] = static_cast<int16>(index + 7U);
	sample.accel[2] = static_cast<int16>(0x1234);
	sample.heartRate = static_cast<uint8>(60U + index % 40U);
	sample.latitude = static_cast<int32>(index) * 1000;
	sample.longitude = -static_cast<int32>(index) * 999;
	return sample;
}


inline bool SameSample(const Sample& left, const Sample& right) {
	return left.time == right.time && left.gyro[0] == right.gyro[0] && left.gyro[1] == right.gyro[1] && left.gyro[2] == right.gyro[2] &&
		left.accel[0] == right.accel[0] && left.accel[1] == right.accel[1] && left.accel[2] == right.accel[2] &&
		left.heartRate == right.heartRate && left.latitude == right.latitude && left.longitude == right.longitude;
}


// CRC-32 (ISO-HDLC): reflected polynomial 0xEDB88320, initial and final XOR 0xFFFFFFFF, bit by bit.
inline uint32 ReferenceCrc32(std::span<const uint8> bytes) {
	uint32 remainder = 0xFFFFFFFFU;
	for (uint8 value : bytes) {
		remainder ^= value;
		for (uint32 bit = 0; bit < 8; bit++) {
			if ((remainder & 1U) != 0) {
				remainder = (remainder >> 1U) ^ 0xEDB88320U;
			}
			else {
				remainder >>= 1U;
			}
		}
	}

	return remainder ^ 0xFFFFFFFFU;
}


inline uint64 SimulatedMs() {
	return System::GetMs();
}


inline int failureCount = 0;


inline void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "line %d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


inline void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "line %d: %s is false\n", line, expression);
	}
}


#define RING_STORE_EQ(actual, expected) ::RingStoreTest::ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)
#define RING_STORE_TRUE(condition) ::RingStoreTest::ExpectTrue((condition), #condition, __LINE__)


// The W25Q16JV model (2 MiB, 4 KB sectors, 256-byte pages) on the plain SPI bus, with the driver on top. Init is done by Start.
struct FlashRig {
	SimSpiNor chip;
	SpiFlashBus<SimSpiNor> bus;
	SpiNor<Address3> flash;


	FlashRig() : chip(Fixture()), bus(chip), flash(bus, PartConfig()) {
	}


	static SimNorFixture Fixture() {
		SimNorFixture fixture;
		fixture.capacity = static_cast<uint32>(SpiNorIC::W25Q16JV.capacity);
		fixture.jedecId = SpiNorIC::W25Q16JV.jedecId;
		fixture.deviceId = 0x14;
		fixture.timing = SimNorTiming::Typical();
		return fixture;
	}


	static SpiNor<Address3>::Config PartConfig() {
		SpiNor<Address3>::Config config;
		config.part = &SpiNorIC::W25Q16JV;
		return config;
	}


	ResultStatus Start() {
		VhalSim::SetMs(0);
		return flash.Init();
	}
};


// The bytes of a raw read of the part.
inline std::vector<uint8> ReadRaw(IRawFlash& flash, uint32 address, uint32 length) {
	std::vector<uint8> bytes(length, 0);
	RawFlashAddress raw;
	raw.unit = address;
	flash.Read(raw, std::span<uint8>(bytes));
	return bytes;
}


}
