#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Storage.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <concepts>
#include <cstddef>
#include <span>
#include <utility>


// A block device over memory, with the memory chosen by a storage policy from Utilities/Memory/Storage.h, as Vector and String choose
// theirs. The policy's storage is a member, so the device holds its memory the way the policy says:
//
//   External (the default) gives a span the caller owns: RAM, a PSRAM window the bus maps into the address space, or any mapped memory.
//     The device holds the span, so it is the span's size: the block count is the span size over BlockSize, and a tail shorter than one
//     block is not part of the device.
//   Inside gives an array of Capacity bytes in the object, which is RamBlockDevice. The block count is Capacity over BlockSize.
//
// Each call is a copy of the requested blocks, so the device needs no driver and no bus. SetReadOnly() and SetPresent() model a
// write-protected medium and an ejected one.
//
// Durability: a copy into memory is complete when Write returns, so Sync() returns ok at once.
// Threads: thread context only, like every IBlockDevice.
//
//   std::array<uint8, 8192> storage{};
//   MemoryBlockDevice<512> disk(storage);
//   Volume<FatFileSystem<>> volume;
//   volume.Mount(disk);
template<uint32 BlockSize, typename Policy = Memory::External, std::size_t Capacity = 0>
class MemoryBlockDevice : public IBlockDevice {
	static_assert(BlockSize > 0, "a block holds at least one byte");


private:
	using MemoryStorage = typename Policy::template Storage<uint8, Capacity>;

	MemoryStorage memory;
	bool readOnly = false;
	bool present = true;


public:
	// Builds the storage from the arguments: the span for External, and none for Inside, which is zeroed.
	template <typename... Arguments>
	requires std::constructible_from<MemoryStorage, Arguments...>
	explicit MemoryBlockDevice(Arguments&&... arguments)
		: memory(std::forward<Arguments>(arguments)...) {
	}


	uint32 GetBlockSize() const override {
		return BlockSize;
	}


	uint32 GetBlockCount() const override {
		return static_cast<uint32>(memory.Size() / BlockSize);
	}


	ResultStatus Read(uint32 firstBlock, std::span<uint8> data) override {
		ResultStatus status = CheckRange(BlockSize, GetBlockCount(), firstBlock, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!present) {
			return ResultStatus::notExist;
		}

		std::span<uint8> bytes = Storage();
		std::size_t offset = static_cast<std::size_t>(firstBlock) * BlockSize;
		std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(offset), data.size(), data.begin());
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

		std::span<uint8> bytes = Storage();
		std::size_t offset = static_cast<std::size_t>(firstBlock) * BlockSize;
		std::copy_n(data.begin(), data.size(), bytes.begin() + static_cast<std::ptrdiff_t>(offset));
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


	// The whole memory of the device, for a test or an application that reads the medium directly.
	std::span<uint8> Storage() {
		return std::span<uint8>(memory.Data(), memory.Size());
	}
};
