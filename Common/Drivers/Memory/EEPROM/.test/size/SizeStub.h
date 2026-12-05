#pragma once
#include <VHAL.h>
#include <Drivers/Memory/RandomAccess/BumpAllocator.h>
#include <Drivers/Memory/RandomAccess/Record.h>
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// The I2C adapter of a probe: the calls the EEPROM driver makes, with no effect. A read returns 0, and a probe runs no bus
// transaction.
struct SizeI2C : public AI2C {
	ResultStatus CheckDevice(uint8 deviceAddress, uint16 repeat = 1) override {
		(void)deviceAddress;
		(void)repeat;
		return ResultStatus::ok;
	}


	ResultStatus WriteByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* writeData, uint32 dataSize) override {
		(void)device;
		(void)address;
		(void)addressSize;
		(void)writeData;
		(void)dataSize;
		return ResultStatus::ok;
	}


	ResultStatus ReadByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* readData, uint32 dataSize) override {
		(void)device;
		(void)address;
		(void)addressSize;

		for (uint32 index = 0; index < dataSize; index++) {
			readData[index] = 0;
		}

		return ResultStatus::ok;
	}
};


// A small random-access memory with no bus, so the Record<T> row shows the wrapper and the interface calls without a driver.
class StubMemory : public IRandomAccessMemory {
public:
	static constexpr uint32 capacityBytes = 64;

	uint8 bytes[capacityBytes] = {};


	uint32 GetCapacity() const override {
		return capacityBytes;
	}


	ResultStatus Read(uint32 address, std::span<uint8> data) override {
		ResultStatus status = CheckRange(capacityBytes, address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::size_t index = 0; index < data.size(); index++) {
			data[index] = bytes[static_cast<std::size_t>(address) + index];
		}

		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 address, std::span<const uint8> data) override {
		ResultStatus status = CheckRange(capacityBytes, address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::size_t index = 0; index < data.size(); index++) {
			bytes[static_cast<std::size_t>(address) + index] = data[index];
		}

		return ResultStatus::ok;
	}
};


// The Record<T> program of the EEPROM and stub rows: a record is placed, written, read and compared. The body is the same in both
// programs, so the difference between the rows is the memory the record calls.
template<typename Memory>
uint64 SizeRecordRun(Memory &memory, MemoryRange range, const uint8* data, std::size_t length) {
	RandomAccess::BumpAllocator allocator(memory, range);
	RandomAccess::Record<uint32> record(allocator);

	uint32 value = static_cast<uint32>(data[0]) | (static_cast<uint32>(data[1]) << 8);
	uint64 sum = static_cast<uint64>(record.Set(value)) + length;

	Result<uint32> read = record.Get();
	if (read.IsOk()) {
		sum += read.Value();
	}

	Result<bool> equal = record == value;
	if (equal.IsOk() && equal.Value()) {
		sum++;
	}

	Result<bool> less = record < value;
	if (less.IsOk() && less.Value()) {
		sum++;
	}

	return sum;
}
