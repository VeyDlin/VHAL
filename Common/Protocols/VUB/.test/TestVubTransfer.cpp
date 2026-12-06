#include "SimCheck.h"
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>

using namespace VUB;

// The source and sink contracts of a transfer: MemorySource over a readable memory, MemorySink over a random-access memory, and the defaults
// a source and a sink keep when they do not know a CRC or cannot read back. The memory is a 64-byte RAM double of the memory contracts.


class RamMemory : public IRandomAccessMemory {
public:
	uint32 GetCapacity() const override {
		return static_cast<uint32>(bytes.size());
	}


	ResultStatus Read(uint32 address, std::span<uint8> data) override {
		ResultStatus status = CheckRange(GetCapacity(), address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::size_t index = 0; index < data.size(); index++) {
			data[index] = bytes[address + index];
		}

		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 address, std::span<const uint8> data) override {
		ResultStatus status = CheckRange(GetCapacity(), address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::size_t index = 0; index < data.size(); index++) {
			bytes[address + index] = data[index];
		}

		return ResultStatus::ok;
	}


	std::array<uint8, 64> bytes{};
};


// A source over the memory from offset 8, 16 bytes long, with tag 0x42: a read at 0 takes memory bytes 8 to 11.
void TestMemorySourceReadsAtOffset() {
	RamMemory memory;
	for (std::size_t index = 0; index < memory.bytes.size(); index++) {
		memory.bytes[index] = static_cast<uint8>(index);
	}

	MemorySource source(memory, 8, 16, 0x42);
	SIM_EXPECT(source.Size() == 16);
	SIM_EXPECT(source.Tag() == 0x42);
	std::array<uint8, 4> bytes{};
	SIM_EXPECT(source.Read(0, std::span<uint8>(bytes)) == ResultStatus::ok);
	SIM_EXPECT(bytes[0] == 8 && bytes[3] == 11);
	SIM_EXPECT(source.Read(12, std::span<uint8>(bytes)) == ResultStatus::ok);
	SIM_EXPECT(bytes[0] == 20 && bytes[3] == 23);
}


// A read that reaches past the source's size is outOfRange, even when the memory holds the bytes: the source is the range the sender may send.
void TestMemorySourceRangeIsItsSize() {
	RamMemory memory;
	MemorySource source(memory, 8, 16, 0x42);
	std::array<uint8, 4> bytes{};
	SIM_EXPECT(source.Read(13, std::span<uint8>(bytes)) == ResultStatus::outOfRange);
	SIM_EXPECT(source.Read(17, std::span<uint8>(bytes)) == ResultStatus::outOfRange);
	SIM_EXPECT(source.Read(16, std::span<uint8>()) == ResultStatus::ok);
}


// A source whose range runs past the memory's end is refused by the memory: outOfRange, and no bytes are copied.
void TestMemorySourcePastMemoryEnd() {
	RamMemory memory;
	MemorySource source(memory, 60, 16, 1);
	std::array<uint8, 8> bytes{};
	SIM_EXPECT(source.Read(0, std::span<uint8>(bytes)) == ResultStatus::outOfRange);
	SIM_EXPECT(source.Read(0, std::span<uint8>(bytes.data(), 4)) == ResultStatus::ok);
}


// A source's offset plus its read address past 32 bits is outOfRange, not a wrap to a low address.
void TestMemorySourceNoWrap() {
	RamMemory memory;
	MemorySource source(memory, 0xFFFFFFF0u, 0x20, 1);
	std::array<uint8, 4> bytes{};
	SIM_EXPECT(source.Read(0x10, std::span<uint8>(bytes)) == ResultStatus::outOfRange);
}


// The sink writes each part at its offset, reads it back, and keeps what Finish gave it.
void TestMemorySinkWritesAtOffset() {
	RamMemory memory;
	MemorySink sink(memory, 0, 64);
	const std::array<uint8, 3> part = {0x10, 0x20, 0x30};
	SIM_EXPECT(sink.Write(20, std::span<const uint8>(part)) == ResultStatus::ok);
	SIM_EXPECT(memory.bytes[20] == 0x10 && memory.bytes[22] == 0x30);
	std::array<uint8, 3> back{};
	SIM_EXPECT(sink.ReadBack(20, std::span<uint8>(back)) == ResultStatus::ok);
	SIM_EXPECT(back[1] == 0x20);
	SIM_EXPECT(sink.Write(63, std::span<const uint8>(part)) == ResultStatus::outOfRange);
	SIM_EXPECT(!sink.Finished());
	sink.Finish(ResultStatus::ok, 3, Result<uint32>(ResultStatus::notSupported));
	SIM_EXPECT(sink.Finished());
	SIM_EXPECT(sink.FinalResult() == ResultStatus::ok);
	SIM_EXPECT(sink.FinalSize() == 3);
}


// The sink's window is the memory from offset 8 to offset 24. A part at o is written to 8 + o, so a part that ends at the window's
// capacity passes, and one byte past it is outOfRange with the memory untouched. ReadBack keeps to the window too.
void TestMemorySinkWindowEdgePasses() {
	RamMemory memory;
	MemorySink sink(memory, 8, 16);
	const std::array<uint8, 3> part = {0x10, 0x20, 0x30};
	SIM_EXPECT(sink.Write(13, std::span<const uint8>(part)) == ResultStatus::ok);
	SIM_EXPECT(memory.bytes[21] == 0x10 && memory.bytes[23] == 0x30);
	SIM_EXPECT(sink.Write(0, std::span<const uint8>(part)) == ResultStatus::ok);
	SIM_EXPECT(memory.bytes[8] == 0x10 && memory.bytes[10] == 0x30);
	std::array<uint8, 3> back{};
	SIM_EXPECT(sink.ReadBack(13, std::span<uint8>(back)) == ResultStatus::ok);
	SIM_EXPECT(back[2] == 0x30);
}


// A write one byte past the window's capacity is refused, and the memory is not written, not even the bytes that fit.
void TestMemorySinkWindowRefusesOneBytePast() {
	RamMemory memory;
	for (std::size_t index = 0; index < memory.bytes.size(); index++) {
		memory.bytes[index] = 0xAA;
	}

	const std::array<uint8, 64> before = memory.bytes;
	MemorySink sink(memory, 8, 16);
	const std::array<uint8, 3> part = {0x10, 0x20, 0x30};
	SIM_EXPECT(sink.Write(14, std::span<const uint8>(part)) == ResultStatus::outOfRange);
	SIM_EXPECT(memory.bytes == before);
	std::array<uint8, 3> back{};
	SIM_EXPECT(sink.ReadBack(14, std::span<uint8>(back)) == ResultStatus::outOfRange);
	SIM_EXPECT(sink.Write(17, std::span<const uint8>()) == ResultStatus::outOfRange);
	SIM_EXPECT(sink.Write(16, std::span<const uint8>()) == ResultStatus::ok);
}


// The defaults: a source with no CRC says notSupported, and a sink that does not read back says notSupported.
class PlainSource : public ISource {
public:
	uint32 Size() const override {
		return 0;
	}


	uint32 Tag() const override {
		return 0;
	}


	ResultStatus Read(uint32 offset, std::span<uint8> bytes) override {
		(void)offset;
		(void)bytes;
		return ResultStatus::busy;
	}
};


class PlainSink : public ISink {
public:
	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
		(void)offset;
		(void)bytes;
		return ResultStatus::ok;
	}


	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		(void)result;
		(void)size;
		(void)crc;
	}
};


void TestDefaultsSayNotSupported() {
	PlainSource source;
	SIM_EXPECT(!source.Crc32().IsOk());
	SIM_EXPECT(source.Read(0, std::span<uint8>()) == ResultStatus::busy);
	PlainSink sink;
	std::array<uint8, 1> bytes{};
	SIM_EXPECT(sink.ReadBack(0, std::span<uint8>(bytes)) == ResultStatus::notSupported);
}


int main() {
	TestMemorySourceReadsAtOffset();
	TestMemorySourceRangeIsItsSize();
	TestMemorySourcePastMemoryEnd();
	TestMemorySourceNoWrap();
	TestMemorySinkWritesAtOffset();
	TestMemorySinkWindowEdgePasses();
	TestMemorySinkWindowRefusesOneBytePast();
	TestDefaultsSayNotSupported();
	return SimFinish("TestVubTransfer");
}
