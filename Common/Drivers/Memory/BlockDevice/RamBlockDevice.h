#pragma once
#include <Drivers/Memory/BlockDevice/MemoryBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


// The array of a RamBlockDevice. It is a base of the device and comes before MemoryBlockDevice in the base list, so the array exists
// when the device's span is made over it.
template<std::size_t Capacity>
class RamBlockStorage {
protected:
	std::array<uint8, Capacity> ramBytes{};
};


// A block device in RAM: BlockCount blocks of BlockSize bytes, held in the object. It is a MemoryBlockDevice over its own array. The
// image constructor copies a volume into it, such as the one Fat12Image builds, so the disk mounts with no formatting. Set the write
// protection and the presence with SetReadOnly() and SetPresent(), for example to model an ejected medium.
//
// The storage is a member array, so the device is as large as its capacity in the object that holds it. Each call is a copy of
// the requested blocks. The device holds a span of its own array, so it is not copied; move and copy are deleted. Thread context
// only, like every IBlockDevice.
template<uint32 BlockSize, uint32 BlockCount>
class RamBlockDevice : private RamBlockStorage<static_cast<std::size_t>(BlockSize) * BlockCount>, public MemoryBlockDevice<BlockSize> {
	static_assert(BlockSize > 0, "a block holds at least one byte");
	static_assert(BlockCount > 0, "a device holds at least one block");


public:
	static constexpr std::size_t Capacity = static_cast<std::size_t>(BlockSize) * BlockCount;


public:
	RamBlockDevice() : RamBlockStorage<Capacity>(), MemoryBlockDevice<BlockSize>(RamBlockStorage<Capacity>::ramBytes) {
	}


	// Copies the image into the start of the device. A shorter image leaves the rest zero, and a longer one is cut to the capacity.
	explicit RamBlockDevice(std::span<const uint8> image) : RamBlockDevice() {
		std::size_t count = std::min(image.size(), Capacity);
		std::copy_n(image.begin(), count, RamBlockStorage<Capacity>::ramBytes.begin());
	}


	RamBlockDevice(const RamBlockDevice&) = delete;
	RamBlockDevice& operator=(const RamBlockDevice&) = delete;
	RamBlockDevice(RamBlockDevice&&) = delete;
	RamBlockDevice& operator=(RamBlockDevice&&) = delete;


	// The whole storage, for a test or an application that reads the medium directly.
	std::span<uint8> Storage() {
		return RamBlockStorage<Capacity>::ramBytes;
	}
};
