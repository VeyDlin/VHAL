#pragma once
#include <Drivers/Memory/BlockDevice/MemoryBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Storage.h>
#include <algorithm>
#include <cstddef>
#include <span>


// A block device in RAM: BlockCount blocks of BlockSize bytes, held in the object. It is a MemoryBlockDevice whose memory is the Inside
// policy of Utilities/Memory/Storage.h: an array of the object, with no span to it. The object is as large as its storage, and it is
// copied by value. The image constructor copies a volume into it, such as the one Fat12Image builds, so the disk mounts with no
// formatting. Set the write protection and the presence with SetReadOnly() and SetPresent(), for example to model an ejected medium.
//
//   RamBlockDevice<512, 128> disk(Image::Bytes);
//
// Each call is a copy of the requested blocks. Thread context only, like every IBlockDevice.
template<uint32 BlockSize, uint32 BlockCount>
class RamBlockDevice : public MemoryBlockDevice<BlockSize, Memory::Inside, static_cast<std::size_t>(BlockSize) * BlockCount> {
	static_assert(BlockSize > 0, "a block holds at least one byte");
	static_assert(BlockCount > 0, "a device holds at least one block");


public:
	static constexpr std::size_t Capacity = static_cast<std::size_t>(BlockSize) * BlockCount;


private:
	using Base = MemoryBlockDevice<BlockSize, Memory::Inside, Capacity>;


public:
	RamBlockDevice() : Base() {
	}


	// Copies the image into the start of the device. A shorter image leaves the rest zero, and a longer one is cut to the capacity.
	explicit RamBlockDevice(std::span<const uint8> image) : Base() {
		std::span<uint8> bytes = this->Storage();
		std::size_t count = std::min(image.size(), Capacity);
		std::copy_n(image.begin(), count, bytes.begin());
	}
};
