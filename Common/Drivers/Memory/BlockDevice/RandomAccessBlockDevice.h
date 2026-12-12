#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// A block device over a random-access memory: an EEPROM, a FRAM, an SPI PSRAM. Block n is the bytes from n * BlockSize to the end of
// that block in the memory, so a whole-block read or write is one call of the memory. The block count is the memory's capacity divided
// by BlockSize; a tail shorter than one block is not part of the device.
//
// The memory must be initialised before the device is made, because the capacity is read once, in the constructor. A memory whose
// capacity is 0 before its initialisation gives a device of 0 blocks, and every call on it is outOfRange.
//
// Errors: the memory's error is returned as it is, so a write to a part that is not ready returns noInit, and a range error of the
// memory returns outOfRange. The memory has no write-protect or presence query, so IsReadOnly() and IsPresent() return ok, and a
// medium that fails reports through its Read or Write.
// Durability: a memory write is complete when Write returns, so Sync() returns ok at once.
// Threads: thread context only, like every IBlockDevice.
//
//   SpiPsram<...> psram;   // initialised
//   RandomAccessBlockDevice<512> disk(psram);
//   Volume<FatFileSystem<>> volume;
//   volume.Mount(disk);
template<uint32 BlockSize>
class RandomAccessBlockDevice : public IBlockDevice {
	static_assert(BlockSize > 0, "a block holds at least one byte");


private:
	IRandomAccessMemory& memory;
	uint32 blockCount = 0;


public:
	explicit RandomAccessBlockDevice(IRandomAccessMemory& randomAccessMemory) : memory(randomAccessMemory) {
		blockCount = memory.GetCapacity() / BlockSize;
	}


	uint32 GetBlockSize() const override {
		return BlockSize;
	}


	uint32 GetBlockCount() const override {
		return blockCount;
	}


	ResultStatus Read(uint32 firstBlock, std::span<uint8> data) override {
		ResultStatus status = CheckRange(BlockSize, blockCount, firstBlock, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		return memory.Read(firstBlock * BlockSize, data);
	}


	ResultStatus Write(uint32 firstBlock, std::span<const uint8> data) override {
		ResultStatus status = CheckRange(BlockSize, blockCount, firstBlock, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		return memory.Write(firstBlock * BlockSize, data);
	}


	ResultStatus Sync() override {
		return ResultStatus::ok;
	}


	ResultStatus IsReadOnly() override {
		return ResultStatus::ok;
	}


	ResultStatus IsPresent() override {
		return ResultStatus::ok;
	}
};
