#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <span>


// A block device over a span the caller owns: RAM, a PSRAM window the bus maps into the address space, or any mapped memory. The
// block count is the span's size divided by BlockSize, and a tail shorter than one block is not part of the device. Each call is a
// copy of the requested blocks, so the device needs no driver and no bus.
//
// The view does not own the span; the caller keeps the memory alive for as long as the device is used. SetReadOnly() and
// SetPresent() model a write-protected medium and an ejected one, as for RamBlockDevice.
//
// Durability: a copy into memory is complete when Write returns, so Sync() returns ok at once.
// Threads: thread context only, like every IBlockDevice.
//
//   std::array<uint8, 8192> storage{};
//   MemoryBlockDevice<512> disk(storage);
//   Volume<FatFileSystem<>> volume;
//   volume.Mount(disk);
template<uint32 BlockSize>
class MemoryBlockDevice : public IBlockDevice {
	static_assert(BlockSize > 0, "a block holds at least one byte");


private:
	std::span<uint8> storage;
	bool readOnly = false;
	bool present = true;


public:
	explicit MemoryBlockDevice(std::span<uint8> memory) : storage(memory) {
	}


	uint32 GetBlockSize() const override {
		return BlockSize;
	}


	uint32 GetBlockCount() const override {
		return static_cast<uint32>(storage.size() / BlockSize);
	}


	ResultStatus Read(uint32 firstBlock, std::span<uint8> data) override {
		ResultStatus status = CheckRange(BlockSize, GetBlockCount(), firstBlock, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!present) {
			return ResultStatus::notExist;
		}

		std::size_t offset = static_cast<std::size_t>(firstBlock) * BlockSize;
		std::copy_n(storage.begin() + static_cast<std::ptrdiff_t>(offset), data.size(), data.begin());
		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 firstBlock, std::span<const uint8> data) override {
		ResultStatus status = CheckRange(BlockSize, GetBlockCount(), firstBlock, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!present) {
			return ResultStatus::notExist;
		}

		if (readOnly) {
			return ResultStatus::readOnly;
		}

		std::size_t offset = static_cast<std::size_t>(firstBlock) * BlockSize;
		std::copy_n(data.begin(), data.size(), storage.begin() + static_cast<std::ptrdiff_t>(offset));
		return ResultStatus::ok;
	}


	ResultStatus Sync() override {
		return present ? ResultStatus::ok : ResultStatus::notExist;
	}


	ResultStatus IsReadOnly() override {
		return readOnly ? ResultStatus::readOnly : ResultStatus::ok;
	}


	ResultStatus IsPresent() override {
		return present ? ResultStatus::ok : ResultStatus::notExist;
	}


	// Write protection of the medium. A write to a protected device returns readOnly.
	void SetReadOnly(bool value) {
		readOnly = value;
	}


	// False models an ejected medium: IsPresent() returns notExist and every access returns notExist.
	void SetPresent(bool value) {
		present = value;
	}
};
