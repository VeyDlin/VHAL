#include <Drivers/Memory/BlockDevice/MemoryBlockDevice.h>
#include <Drivers/Memory/BlockDevice/RamBlockDevice.h>
#include <Drivers/Memory/BlockDevice/RandomAccessBlockDevice.h>
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Drivers/Memory/RandomAccess/MappedMemory.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <span>
#include <vector>


// Host tests of the block devices over memory: MemoryBlockDevice over a span, and RandomAccessBlockDevice over a random-access memory.
// The block count is the memory's size over the block size, a read and a write are whole blocks, and the refusals and the device
// errors are those of IBlockDevice. Each check names the defect it covers.


namespace {


int failureCount = 0;


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestMemoryBlockDevice.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestMemoryBlockDevice.cpp:%d: %s is %u, expected %u\n", line, expression, static_cast<unsigned>(actual), static_cast<unsigned>(expected));
	}
}


#define MBD_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)
#define MBD_STATUS(actual, expected) ExpectStatus(actual, expected, #actual, __LINE__)


constexpr uint32 blockSize = 512;


// A RAM disk is its array and its two flags, with the vtable pointer, rounded up to the pointer's alignment. It holds no span of its own
// array, so this is the size the device had before the storage policies: pinned here for a 32-bit and a 64-bit target.
constexpr std::size_t pointerBytes = sizeof(void*);
constexpr std::size_t ramDiskBytes = (pointerBytes + 65536 + 2 + pointerBytes - 1) / pointerBytes * pointerBytes;
static_assert(sizeof(RamBlockDevice<512, 128>) == ramDiskBytes, "RamBlockDevice is its array and two flags, with no span to it");


// A memory whose reads and writes count the calls and the bytes, and return a fixed status when one is set. The device's calls become
// the memory's calls: a whole-block read is one call at block times block size.
struct CountingMemory : public IRandomAccessMemory {
	std::vector<uint8> bytes;
	uint32 readCalls = 0;
	uint32 writeCalls = 0;
	uint32 lastAddress = 0;
	ResultStatus writeStatus = ResultStatus::ok;


	explicit CountingMemory(uint32 size) : bytes(size, 0) {
	}


	uint32 GetCapacity() const override {
		return static_cast<uint32>(bytes.size());
	}


	ResultStatus Read(uint32 address, std::span<uint8> data) override {
		readCalls++;
		lastAddress = address;
		ResultStatus status = CheckRange(GetCapacity(), address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(address), data.size(), data.begin());
		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 address, std::span<const uint8> data) override {
		writeCalls++;
		lastAddress = address;
		if (writeStatus != ResultStatus::ok) {
			return writeStatus;
		}

		ResultStatus status = CheckRange(GetCapacity(), address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		std::copy_n(data.begin(), data.size(), bytes.begin() + static_cast<std::ptrdiff_t>(address));
		return ResultStatus::ok;
	}
};


// A memory that is not initialised: its capacity is 0 and every call returns noInit.
struct UninitialisedMemory : public IRandomAccessMemory {
	uint32 GetCapacity() const override {
		return 0;
	}


	ResultStatus Read(uint32 /*address*/, std::span<uint8> /*data*/) override {
		return ResultStatus::noInit;
	}


	ResultStatus Write(uint32 /*address*/, std::span<const uint8> /*data*/) override {
		return ResultStatus::noInit;
	}
};


// The block count is the span's size over the block size; a tail shorter than a block is not part of the device.
void TestBlockCountFromSpan() {
	std::array<uint8, 8 * blockSize + 100> storage{};
	MemoryBlockDevice<blockSize> disk(storage);

	MBD_EQ(disk.GetBlockSize(), blockSize);
	MBD_EQ(disk.GetBlockCount(), 8);
}


// A whole-block write is visible in the span at block times block size, and a read returns the same bytes.
void TestWholeBlockRoundTrip() {
	std::array<uint8, 4 * blockSize> storage{};
	MemoryBlockDevice<blockSize> disk(storage);
	std::array<uint8, blockSize> payload{};
	for (std::size_t index = 0; index < payload.size(); index++) {
		payload[index] = static_cast<uint8>(index * 3 + 1);
	}

	MBD_STATUS(disk.Write(2, payload), ResultStatus::ok);
	MBD_EQ(storage[2 * blockSize], 1);
	MBD_EQ(storage[2 * blockSize + 10], 31);

	std::array<uint8, blockSize> readBack{};
	MBD_STATUS(disk.Read(2, readBack), ResultStatus::ok);
	MBD_EQ(readBack[10], 31);
	MBD_EQ(readBack[blockSize - 1], static_cast<uint8>((blockSize - 1) * 3 + 1));
}


// A read or a write must take whole blocks (invalidParameter), and must lie inside the device (outOfRange).
void TestRangeRefusals() {
	std::array<uint8, 4 * blockSize> storage{};
	MemoryBlockDevice<blockSize> disk(storage);
	std::array<uint8, blockSize + 1> partial{};
	std::array<uint8, 2 * blockSize> two{};

	MBD_STATUS(disk.Read(0, std::span<uint8>(partial).first(blockSize + 1)), ResultStatus::invalidParameter);
	MBD_STATUS(disk.Write(0, std::span<const uint8>(partial).first(blockSize + 1)), ResultStatus::invalidParameter);
	MBD_STATUS(disk.Read(3, two), ResultStatus::outOfRange);
	MBD_STATUS(disk.Write(4, std::span<const uint8>(two).first(blockSize)), ResultStatus::outOfRange);
	MBD_STATUS(disk.Read(5, std::span<uint8>(two).first(blockSize)), ResultStatus::outOfRange);
}


// A write-protected device refuses a write with readOnly, reads its blocks, and reports readOnly from IsReadOnly().
void TestWriteProtection() {
	std::array<uint8, 2 * blockSize> storage{};
	MemoryBlockDevice<blockSize> disk(storage);
	std::array<uint8, blockSize> payload{};
	payload.fill(0x5A);

	disk.SetReadOnly(true);
	MBD_STATUS(disk.IsReadOnly(), ResultStatus::readOnly);
	MBD_STATUS(disk.Write(0, payload), ResultStatus::readOnly);
	MBD_EQ(storage[0], 0);

	std::array<uint8, blockSize> readBack{};
	MBD_STATUS(disk.Read(0, readBack), ResultStatus::ok);
	MBD_STATUS(disk.IsReadOnly(), ResultStatus::readOnly);
}


// An ejected medium: every access returns notExist, and IsPresent() says so. Presence is back when the medium is set present again.
void TestAbsentMedium() {
	std::array<uint8, 2 * blockSize> storage{};
	MemoryBlockDevice<blockSize> disk(storage);
	std::array<uint8, blockSize> block{};

	disk.SetPresent(false);
	MBD_STATUS(disk.IsPresent(), ResultStatus::notExist);
	MBD_STATUS(disk.Read(0, block), ResultStatus::notExist);
	MBD_STATUS(disk.Write(0, block), ResultStatus::notExist);
	MBD_STATUS(disk.Sync(), ResultStatus::notExist);

	disk.SetPresent(true);
	MBD_STATUS(disk.IsPresent(), ResultStatus::ok);
	MBD_STATUS(disk.Write(0, block), ResultStatus::ok);
}


// A span shorter than one block is a device of 0 blocks: every whole-block access is outOfRange.
void TestSpanShorterThanBlock() {
	std::array<uint8, blockSize - 1> storage{};
	MemoryBlockDevice<blockSize> disk(storage);
	std::array<uint8, blockSize> block{};

	MBD_EQ(disk.GetBlockCount(), 0);
	MBD_STATUS(disk.Read(0, block), ResultStatus::outOfRange);
}


// A RandomAccessBlockDevice takes the memory's capacity over the block size. The tail of the capacity is not a block.
void TestRandomAccessBlockCount() {
	CountingMemory memory(8 * blockSize + 100);
	RandomAccessBlockDevice<blockSize> disk(memory);

	MBD_EQ(disk.GetBlockSize(), blockSize);
	MBD_EQ(disk.GetBlockCount(), 8);
}


// A block is one memory call at the block's first byte. A whole-block write lands at block times block size, and nothing else changes.
void TestRandomAccessBlockAddress() {
	CountingMemory memory(8 * blockSize);
	RandomAccessBlockDevice<blockSize> disk(memory);
	std::array<uint8, blockSize> payload{};
	payload.fill(0xC3);

	MBD_STATUS(disk.Write(3, payload), ResultStatus::ok);
	MBD_EQ(memory.writeCalls, 1);
	MBD_EQ(memory.lastAddress, 3 * blockSize);
	MBD_EQ(memory.bytes[3 * blockSize], 0xC3);
	MBD_EQ(memory.bytes[2 * blockSize + blockSize - 1], 0);
	MBD_EQ(memory.bytes[4 * blockSize], 0);

	std::array<uint8, blockSize> readBack{};
	MBD_STATUS(disk.Read(3, readBack), ResultStatus::ok);
	MBD_EQ(memory.readCalls, 1);
	MBD_EQ(readBack[0], 0xC3);
}


// Partial blocks and ranges past the device are refused before the memory is called.
void TestRandomAccessRefusals() {
	CountingMemory memory(4 * blockSize);
	RandomAccessBlockDevice<blockSize> disk(memory);
	std::array<uint8, blockSize + 1> partial{};

	MBD_STATUS(disk.Read(0, std::span<uint8>(partial)), ResultStatus::invalidParameter);
	MBD_STATUS(disk.Write(0, std::span<const uint8>(partial)), ResultStatus::invalidParameter);
	MBD_EQ(memory.readCalls, 0);
	MBD_EQ(memory.writeCalls, 0);

	std::array<uint8, 2 * blockSize> two{};
	MBD_STATUS(disk.Read(3, two), ResultStatus::outOfRange);
	MBD_EQ(memory.readCalls, 0);
}


// The memory's own error is returned as it is: a write the memory refuses reports the memory's status.
void TestMemoryErrorPassesThrough() {
	CountingMemory memory(4 * blockSize);
	memory.writeStatus = ResultStatus::notReady;
	RandomAccessBlockDevice<blockSize> disk(memory);
	std::array<uint8, blockSize> payload{};

	MBD_STATUS(disk.Write(1, payload), ResultStatus::notReady);
}


// A memory that is not initialised when the device is made gives a device of 0 blocks, and the device reports outOfRange for every block.
void TestUninitialisedMemoryGivesNoBlocks() {
	UninitialisedMemory memory;
	RandomAccessBlockDevice<blockSize> disk(memory);
	std::array<uint8, blockSize> block{};

	MBD_EQ(disk.GetBlockCount(), 0);
	MBD_STATUS(disk.Read(0, block), ResultStatus::outOfRange);
}


// Over a MappedMemory, the device is the same bytes as the span the memory maps: a write through the device is seen by the span.
void TestMappedMemoryUnderDevice() {
	std::array<uint8, 6 * blockSize> storage{};
	MappedMemory mapped(storage);
	RandomAccessBlockDevice<blockSize> disk(mapped);
	std::array<uint8, blockSize> payload{};
	payload.fill(0x7E);

	MBD_EQ(disk.GetBlockCount(), 6);
	MBD_STATUS(disk.Write(5, payload), ResultStatus::ok);
	MBD_EQ(storage[5 * blockSize], 0x7E);
	MBD_EQ(storage[4 * blockSize + blockSize - 1], 0);
}


// The device is durable when its write returns, so Sync is ok and the presence and the write protection are ok for a memory.
void TestRandomAccessPresenceAndSync() {
	CountingMemory memory(4 * blockSize);
	RandomAccessBlockDevice<blockSize> disk(memory);

	MBD_STATUS(disk.Sync(), ResultStatus::ok);
	MBD_STATUS(disk.IsPresent(), ResultStatus::ok);
	MBD_STATUS(disk.IsReadOnly(), ResultStatus::ok);
}


} // namespace


int main() {
	TestBlockCountFromSpan();
	TestWholeBlockRoundTrip();
	TestRangeRefusals();
	TestWriteProtection();
	TestAbsentMedium();
	TestSpanShorterThanBlock();
	TestRandomAccessBlockCount();
	TestRandomAccessBlockAddress();
	TestRandomAccessRefusals();
	TestMemoryErrorPassesThrough();
	TestUninitialisedMemoryGivesNoBlocks();
	TestMappedMemoryUnderDevice();
	TestRandomAccessPresenceAndSync();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestMemoryBlockDevice: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestMemoryBlockDevice: all checks passed\n");
	return 0;
}
