#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// A random-access memory over an IBlockDevice: any byte range of the device's blocks can be read and written. The block buffer is a
// member array of MaxBlockSize bytes, so the view does not allocate. Init checks the device's block size against MaxBlockSize and
// refuses a larger block with invalidParameter. Until a successful Init, GetCapacity returns 0 and Read and Write return noInit.
//
// Read: whole blocks go from the device straight into the caller's span. A partial block at either end is read into the buffer,
// and only the bytes of the range are copied out.
// Write: whole blocks go from the caller's span straight to the device. A partial block at either end is read into the buffer,
// changed and written back (read, modify, write), so the bytes of the block outside the range keep their value.
//
// Capacity: the block count times the block size, clamped to 0xFFFFFFFF, the 32-bit range of the memory contract. A device larger
// than that is reachable only up to the clamp.
//
// Errors: the device's error is returned as it is. A write is a sequence of device calls, one per whole-block run and one per partial
// block, in address order. When a call fails, the calls before it are complete, the failing call may have written some of its blocks
// (the device decides which), and the bytes after it are not written. A read that fails may leave bytes of the caller's span unset.
//
// Durability: the view has no Sync(). A write is durable when the device's own Sync() returns ok, and the owner of the device calls it.
// Atomicity: the view promises nothing beyond the device. IBlockDevice has no query for what a block write keeps on power loss.
//
// Threads: thread context only, like the device.
//
//   RamBlockDevice<512, 128> disk(Image::Bytes);
//   BlockDeviceMemory<512> memory(disk);
//   if (memory.Init() == ResultStatus::ok) {
//       memory.Write(100, payload);
//   }
template<uint32 MaxBlockSize>
class BlockDeviceMemory : public IRandomAccessMemory {
	static_assert(MaxBlockSize > 0, "the buffer holds at least one byte");

private:
	static constexpr uint64 maxCapacity = 0xFFFFFFFFU;

	IBlockDevice& device;
	std::array<uint8, MaxBlockSize> buffer{};
	uint32 blockSize = 0;
	uint32 capacity = 0;
	bool initialized = false;


public:
	explicit BlockDeviceMemory(IBlockDevice& blockDevice) : device(blockDevice) {
	}


	// Reads the block size and the block count of the device and sets the capacity. invalidParameter for a block size of 0 or a block
	// larger than MaxBlockSize; the view is then not initialised.
	ResultStatus Init() {
		initialized = false;
		capacity = 0;

		uint32 size = device.GetBlockSize();
		if (size == 0 || size > MaxBlockSize) {
			return ResultStatus::invalidParameter;
		}

		uint64 bytes = static_cast<uint64>(size) * device.GetBlockCount();
		capacity = bytes > maxCapacity ? static_cast<uint32>(maxCapacity) : static_cast<uint32>(bytes);
		blockSize = size;
		initialized = true;
		return ResultStatus::ok;
	}


	uint32 GetCapacity() const override {
		return capacity;
	}


	ResultStatus Read(uint32 address, std::span<uint8> data) override {
		if (!initialized) {
			return ResultStatus::noInit;
		}

		ResultStatus status = CheckRange(capacity, address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 position = address;
		while (!data.empty()) {
			uint32 block = position / blockSize;
			uint32 offset = position % blockSize;

			if (offset == 0 && data.size() >= blockSize) {
				std::size_t wholeBytes = WholeBlockBytes(data.size());
				status = device.Read(block, data.first(wholeBytes));
				if (status != ResultStatus::ok) {
					return status;
				}

				data = data.subspan(wholeBytes);
				position += static_cast<uint32>(wholeBytes);
			} else {
				status = device.Read(block, BlockBuffer());
				if (status != ResultStatus::ok) {
					return status;
				}

				std::size_t chunk = PartialBytes(data.size(), offset);
				for (std::size_t index = 0; index < chunk; index++) {
					data[index] = buffer[offset + index];
				}

				data = data.subspan(chunk);
				position += static_cast<uint32>(chunk);
			}
		}

		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 address, std::span<const uint8> data) override {
		if (!initialized) {
			return ResultStatus::noInit;
		}

		ResultStatus status = CheckRange(capacity, address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 position = address;
		while (!data.empty()) {
			uint32 block = position / blockSize;
			uint32 offset = position % blockSize;

			if (offset == 0 && data.size() >= blockSize) {
				std::size_t wholeBytes = WholeBlockBytes(data.size());
				status = device.Write(block, data.first(wholeBytes));
				if (status != ResultStatus::ok) {
					return status;
				}

				data = data.subspan(wholeBytes);
				position += static_cast<uint32>(wholeBytes);
			} else {
				std::size_t chunk = PartialBytes(data.size(), offset);

				status = device.Read(block, BlockBuffer());
				if (status != ResultStatus::ok) {
					return status;
				}

				for (std::size_t index = 0; index < chunk; index++) {
					buffer[offset + index] = data[index];
				}

				status = device.Write(block, BlockBufferView());
				if (status != ResultStatus::ok) {
					return status;
				}

				data = data.subspan(chunk);
				position += static_cast<uint32>(chunk);
			}
		}

		return ResultStatus::ok;
	}


private:
	// The bytes of a range that are whole blocks: the range rounded down to a block multiple.
	std::size_t WholeBlockBytes(std::size_t remaining) const {
		return remaining / blockSize * blockSize;
	}


	// The bytes of a range that fall in the block from offset to the block's end.
	std::size_t PartialBytes(std::size_t remaining, uint32 offset) const {
		std::size_t room = blockSize - offset;
		return remaining < room ? remaining : room;
	}


	std::span<uint8> BlockBuffer() {
		return std::span<uint8>(buffer.data(), blockSize);
	}


	std::span<const uint8> BlockBufferView() const {
		return std::span<const uint8>(buffer.data(), blockSize);
	}
};
