#include <Drivers/Memory/BlockDevice/BlockDeviceMemory.h>
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Drivers/Memory/BlockDevice/RamBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <cstdio>
#include <span>
#include <vector>


// Host tests of the random-access view of a block device. The device is a RAM disk of 512-byte blocks behind a counting wrapper,
// which counts the blocks each call moves and fails a chosen call. A whole-block access makes no read; a partial block is read,
// changed and written; a range past the capacity is refused before any call; a device error is passed back.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
    if (actual != expected) {
        failureCount++;
        std::fprintf(stderr, "TestBlockDeviceMemory.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
    }
}


void ExpectBytes(std::span<const uint8> actual, std::span<const uint8> expected, const char* expression, int line) {
    if (actual.size() != expected.size()) {
        failureCount++;
        std::fprintf(stderr, "TestBlockDeviceMemory.cpp:%d: %s has %zu bytes, expected %zu\n", line, expression, actual.size(), expected.size());
        return;
    }

    for (std::size_t index = 0; index < actual.size(); index++) {
        if (actual[index] != expected[index]) {
            failureCount++;
            std::fprintf(stderr, "TestBlockDeviceMemory.cpp:%d: %s differs at byte %zu\n", line, expression, index);
            return;
        }
    }
}


#define BDM_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)
#define BDM_BYTES(actual, expected) ExpectBytes(std::span<const uint8>(actual), std::span<const uint8>(expected), #actual, __LINE__)


constexpr uint32 blockSize = 512;
constexpr uint32 blockCount = 64;
constexpr std::size_t deviceBytes = static_cast<std::size_t>(blockSize) * blockCount;


using Disk = RamBlockDevice<blockSize, blockCount>;


// Forwards to the RAM disk and counts the blocks of each call. Call numbers count from 1, in the order of the calls of each kind;
// failReadCall or failWriteCall names the call that returns the device error without touching the medium. 0 names no call.
class CountingBlockDevice : public IBlockDevice {
public:
    uint32 readCalls = 0;
    uint32 readBlocks = 0;
    uint32 writeCalls = 0;
    uint32 writeBlocks = 0;
    uint32 failReadCall = 0;
    uint32 failWriteCall = 0;


private:
    IBlockDevice& inner;


public:
    explicit CountingBlockDevice(IBlockDevice& device) : inner(device) {
    }


    uint32 GetBlockSize() const override {
        return inner.GetBlockSize();
    }


    uint32 GetBlockCount() const override {
        return inner.GetBlockCount();
    }


    ResultStatus Read(uint32 firstBlock, std::span<uint8> data) override {
        readCalls++;
        readBlocks += static_cast<uint32>(data.size() / blockSize);
        if (readCalls == failReadCall) {
            return ResultStatus::readError;
        }

        return inner.Read(firstBlock, data);
    }


    ResultStatus Write(uint32 firstBlock, std::span<const uint8> data) override {
        writeCalls++;
        writeBlocks += static_cast<uint32>(data.size() / blockSize);
        if (writeCalls == failWriteCall) {
            return ResultStatus::writeError;
        }

        return inner.Write(firstBlock, data);
    }


    ResultStatus Sync() override {
        return inner.Sync();
    }


    ResultStatus IsReadOnly() override {
        return inner.IsReadOnly();
    }


    ResultStatus IsPresent() override {
        return inner.IsPresent();
    }
};


// A device of 2^24 blocks of 512 bytes: 8 GiB, which the 32-bit capacity clamps. It holds no data.
class HugeBlockDevice : public IBlockDevice {
public:
    uint32 GetBlockSize() const override {
        return blockSize;
    }


    uint32 GetBlockCount() const override {
        return 0x01000000u;
    }


    ResultStatus Read(uint32 firstBlock, std::span<uint8> data) override {
        (void)firstBlock;
        (void)data;
        return ResultStatus::ok;
    }


    ResultStatus Write(uint32 firstBlock, std::span<const uint8> data) override {
        (void)firstBlock;
        (void)data;
        return ResultStatus::ok;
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


// The byte at index of a disk that FillPattern wrote.
uint8 PatternAt(std::size_t index) {
    return static_cast<uint8>(index * 7u + 3u);
}


void FillPattern(Disk& disk) {
    std::span<uint8> bytes = disk.Storage();
    for (std::size_t index = 0; index < bytes.size(); index++) {
        bytes[index] = PatternAt(index);
    }
}


// The whole medium as FillPattern leaves it.
std::vector<uint8> Pattern() {
    std::vector<uint8> bytes(deviceBytes);
    for (std::size_t index = 0; index < bytes.size(); index++) {
        bytes[index] = PatternAt(index);
    }

    return bytes;
}


// The medium after data is written at start: the pattern, with the bytes of the range replaced.
std::vector<uint8> WithWrite(std::size_t start, std::span<const uint8> data) {
    std::vector<uint8> expected = Pattern();
    for (std::size_t index = 0; index < data.size(); index++) {
        expected[start + index] = data[index];
    }

    return expected;
}


std::vector<uint8> Payload(std::size_t count, uint8 seed) {
    std::vector<uint8> bytes(count);
    for (std::size_t index = 0; index < count; index++) {
        bytes[index] = static_cast<uint8>(seed + index);
    }

    return bytes;
}


std::span<const uint8> Window(const std::vector<uint8>& bytes, std::size_t start, std::size_t count) {
    return std::span<const uint8>(bytes).subspan(start, count);
}


// An aligned read of whole blocks takes the blocks straight from the device: one call, and each block is read once.
void TestAlignedRead() {
    Disk disk;
    FillPattern(disk);
    CountingBlockDevice counting(disk);
    BlockDeviceMemory<blockSize> memory(counting);
    BDM_EQ(memory.Init(), ResultStatus::ok);

    std::array<uint8, 4 * blockSize> out{};
    BDM_EQ(memory.Read(3 * blockSize, out), ResultStatus::ok);
    BDM_EQ(counting.readCalls, 1);
    BDM_EQ(counting.readBlocks, 4);
    BDM_BYTES(out, Window(Pattern(), 3 * blockSize, 4 * blockSize));
}


// An aligned write of whole blocks goes straight to the device, with no read of any block.
void TestAlignedWrite() {
    Disk disk;
    FillPattern(disk);
    CountingBlockDevice counting(disk);
    BlockDeviceMemory<blockSize> memory(counting);
    BDM_EQ(memory.Init(), ResultStatus::ok);

    std::vector<uint8> payload = Payload(4 * blockSize, 0x11);
    BDM_EQ(memory.Write(2 * blockSize, payload), ResultStatus::ok);
    BDM_EQ(counting.readCalls, 0);
    BDM_EQ(counting.writeCalls, 1);
    BDM_EQ(counting.writeBlocks, 4);
    BDM_BYTES(disk.Storage(), WithWrite(2 * blockSize, payload));
}


// A read that starts inside a block: the block is read once, and only the requested bytes are copied out.
void TestUnalignedHeadRead() {
    Disk disk;
    FillPattern(disk);
    CountingBlockDevice counting(disk);
    BlockDeviceMemory<blockSize> memory(counting);
    BDM_EQ(memory.Init(), ResultStatus::ok);

    std::vector<uint8> out(300);
    BDM_EQ(memory.Read(2 * blockSize + 100, out), ResultStatus::ok);
    BDM_EQ(counting.readCalls, 1);
    BDM_EQ(counting.readBlocks, 1);
    BDM_BYTES(out, Window(Pattern(), 2 * blockSize + 100, 300));
}


// A read that starts in one block and ends in another: both ends go through the buffer, the whole block between them does not.
void TestReadHeadAndTail() {
    Disk disk;
    FillPattern(disk);
    CountingBlockDevice counting(disk);
    BlockDeviceMemory<blockSize> memory(counting);
    BDM_EQ(memory.Init(), ResultStatus::ok);

    std::vector<uint8> out(512 + 400);
    BDM_EQ(memory.Read(8 * blockSize + 300, out), ResultStatus::ok);
    BDM_EQ(counting.readBlocks, 3);
    BDM_EQ(counting.readCalls, 3);
    BDM_BYTES(out, Window(Pattern(), 8 * blockSize + 300, 512 + 400));
}


// A write from the middle of a block to its end: the block is read, changed and written, and the bytes before the range are kept.
void TestUnalignedHeadWrite() {
    Disk disk;
    FillPattern(disk);
    CountingBlockDevice counting(disk);
    BlockDeviceMemory<blockSize> memory(counting);
    BDM_EQ(memory.Init(), ResultStatus::ok);

    std::vector<uint8> payload = Payload(412, 0x21);
    BDM_EQ(memory.Write(2 * blockSize + 100, payload), ResultStatus::ok);
    BDM_EQ(counting.readBlocks, 1);
    BDM_EQ(counting.writeBlocks, 1);
    BDM_BYTES(disk.Storage(), WithWrite(2 * blockSize + 100, payload));
}


// A write from a block's start that ends in the middle of the next: the tail block is read, changed and written.
void TestUnalignedTailWrite() {
    Disk disk;
    FillPattern(disk);
    CountingBlockDevice counting(disk);
    BlockDeviceMemory<blockSize> memory(counting);
    BDM_EQ(memory.Init(), ResultStatus::ok);

    std::vector<uint8> payload = Payload(512 + 100, 0x31);
    BDM_EQ(memory.Write(5 * blockSize, payload), ResultStatus::ok);
    BDM_EQ(counting.readBlocks, 1);
    BDM_EQ(counting.readCalls, 1);
    BDM_EQ(counting.writeBlocks, 2);
    BDM_EQ(counting.writeCalls, 2);
    BDM_BYTES(disk.Storage(), WithWrite(5 * blockSize, payload));
}


// A write that starts and ends inside blocks: the head and the tail are read and written, the whole block between them is not read.
void TestUnalignedHeadAndTailWrite() {
    Disk disk;
    FillPattern(disk);
    CountingBlockDevice counting(disk);
    BlockDeviceMemory<blockSize> memory(counting);
    BDM_EQ(memory.Init(), ResultStatus::ok);

    std::vector<uint8> payload = Payload(512 + 400, 0x41);
    BDM_EQ(memory.Write(8 * blockSize + 300, payload), ResultStatus::ok);
    BDM_EQ(counting.readBlocks, 2);
    BDM_EQ(counting.readCalls, 2);
    BDM_EQ(counting.writeBlocks, 3);
    BDM_EQ(counting.writeCalls, 3);
    BDM_BYTES(disk.Storage(), WithWrite(8 * blockSize + 300, payload));
}


// A write inside one block: the block is read and written once, and the bytes around the range stay.
void TestWriteInsideOneBlock() {
    Disk disk;
    FillPattern(disk);
    CountingBlockDevice counting(disk);
    BlockDeviceMemory<blockSize> memory(counting);
    BDM_EQ(memory.Init(), ResultStatus::ok);

    std::vector<uint8> payload = Payload(20, 0x51);
    BDM_EQ(memory.Write(4 * blockSize + 10, payload), ResultStatus::ok);
    BDM_EQ(counting.readBlocks, 1);
    BDM_EQ(counting.readCalls, 1);
    BDM_EQ(counting.writeBlocks, 1);
    BDM_EQ(counting.writeCalls, 1);
    BDM_BYTES(disk.Storage(), WithWrite(4 * blockSize + 10, payload));
}


// A write across many blocks with partial blocks at both ends: head, a whole run and tail, in that order.
void TestWriteAcrossManyBlocks() {
    Disk disk;
    FillPattern(disk);
    CountingBlockDevice counting(disk);
    BlockDeviceMemory<blockSize> memory(counting);
    BDM_EQ(memory.Init(), ResultStatus::ok);

    std::vector<uint8> payload = Payload(3 * blockSize + 100, 0x61);
    BDM_EQ(memory.Write(12 * blockSize + 200, payload), ResultStatus::ok);
    BDM_EQ(counting.readBlocks, 2);
    BDM_EQ(counting.readCalls, 2);
    BDM_EQ(counting.writeBlocks, 4);
    BDM_EQ(counting.writeCalls, 3);
    BDM_BYTES(disk.Storage(), WithWrite(12 * blockSize + 200, payload));
}


// A write that ends exactly at the capacity is accepted: the last block is the tail.
void TestWriteEndingAtCapacity() {
    Disk disk;
    FillPattern(disk);
    CountingBlockDevice counting(disk);
    BlockDeviceMemory<blockSize> memory(counting);
    BDM_EQ(memory.Init(), ResultStatus::ok);

    std::vector<uint8> payload = Payload(100, 0x71);
    BDM_EQ(memory.Write(static_cast<uint32>(deviceBytes - 100), payload), ResultStatus::ok);
    BDM_BYTES(disk.Storage(), WithWrite(deviceBytes - 100, payload));
}


// A range past the capacity is refused before any device call, and nothing is written: a write that starts inside and ends past
// the end, a write that starts at the end, and a read of the same ranges.
void TestRangePastCapacity() {
    Disk disk;
    FillPattern(disk);
    CountingBlockDevice counting(disk);
    BlockDeviceMemory<blockSize> memory(counting);
    BDM_EQ(memory.Init(), ResultStatus::ok);

    std::vector<uint8> payload = Payload(200, 0x81);
    uint32 end = static_cast<uint32>(deviceBytes);
    BDM_EQ(memory.Write(end - 100, payload), ResultStatus::outOfRange);
    BDM_EQ(memory.Write(end, payload), ResultStatus::outOfRange);

    std::vector<uint8> out(200);
    BDM_EQ(memory.Read(end - 100, out), ResultStatus::outOfRange);
    BDM_EQ(memory.Read(end, out), ResultStatus::outOfRange);

    BDM_EQ(counting.readCalls, 0);
    BDM_EQ(counting.writeCalls, 0);
    BDM_BYTES(disk.Storage(), Pattern());
}


// A device read error on the first call is returned by the read, and no byte is read through the view.
void TestReadDeviceError() {
    Disk disk;
    FillPattern(disk);
    CountingBlockDevice counting(disk);
    counting.failReadCall = 1;
    BlockDeviceMemory<blockSize> memory(counting);
    BDM_EQ(memory.Init(), ResultStatus::ok);

    std::array<uint8, 2 * blockSize> out{};
    BDM_EQ(memory.Read(0, out), ResultStatus::readError);
    BDM_EQ(counting.readCalls, 1);
}


// A device read error on the read of a partial block is returned, and the write does not reach the device.
void TestReadErrorInWrite() {
    Disk disk;
    FillPattern(disk);
    CountingBlockDevice counting(disk);
    counting.failReadCall = 1;
    BlockDeviceMemory<blockSize> memory(counting);
    BDM_EQ(memory.Init(), ResultStatus::ok);

    std::vector<uint8> payload = Payload(10, 0x91);
    BDM_EQ(memory.Write(100, payload), ResultStatus::readError);
    BDM_EQ(counting.writeCalls, 0);
    BDM_BYTES(disk.Storage(), Pattern());
}


// A device write error on a whole-block write is returned, and the medium keeps its bytes.
void TestWriteDeviceError() {
    Disk disk;
    FillPattern(disk);
    CountingBlockDevice counting(disk);
    counting.failWriteCall = 1;
    BlockDeviceMemory<blockSize> memory(counting);
    BDM_EQ(memory.Init(), ResultStatus::ok);

    std::vector<uint8> payload = Payload(2 * blockSize, 0xA1);
    BDM_EQ(memory.Write(0, payload), ResultStatus::writeError);
    BDM_BYTES(disk.Storage(), Pattern());
}


// A write that fails on its second device call: the head block, written by the first call, is on the medium; the whole run and
// the tail, which are not written, keep their bytes. The failing call writes nothing in this device.
void TestWriteFailsMidway() {
    Disk disk;
    FillPattern(disk);
    CountingBlockDevice counting(disk);
    counting.failWriteCall = 2;
    BlockDeviceMemory<blockSize> memory(counting);
    BDM_EQ(memory.Init(), ResultStatus::ok);

    std::vector<uint8> payload = Payload(412 + 2 * blockSize + 100, 0xB1);
    std::size_t start = 2 * blockSize + 100;
    BDM_EQ(memory.Write(static_cast<uint32>(start), payload), ResultStatus::writeError);
    BDM_EQ(counting.writeCalls, 2);
    BDM_BYTES(disk.Storage(), WithWrite(start, std::span<const uint8>(payload).first(412)));
}


// A device with a block larger than the buffer is refused by Init with invalidParameter: the view holds nothing, so every call is
// noInit.
void TestBlockLargerThanBuffer() {
    RamBlockDevice<1024, 16> disk;
    BlockDeviceMemory<blockSize> memory(disk);
    BDM_EQ(memory.Init(), ResultStatus::invalidParameter);
    BDM_EQ(memory.GetCapacity(), 0);

    std::array<uint8, 16> out{};
    BDM_EQ(memory.Read(0, out), ResultStatus::noInit);
    BDM_EQ(memory.Write(0, out), ResultStatus::noInit);
}


// Before Init the capacity is 0 and every access is noInit.
void TestBeforeInit() {
    Disk disk;
    CountingBlockDevice counting(disk);
    BlockDeviceMemory<blockSize> memory(counting);
    BDM_EQ(memory.GetCapacity(), 0);

    std::array<uint8, 16> out{};
    BDM_EQ(memory.Read(0, out), ResultStatus::noInit);
    BDM_EQ(memory.Write(0, out), ResultStatus::noInit);
    BDM_EQ(counting.readCalls, 0);
    BDM_EQ(counting.writeCalls, 0);
}


// The capacity is the block count times the block size. A device larger than 32 bits is clamped to the 32-bit maximum.
void TestCapacity() {
    Disk disk;
    BlockDeviceMemory<blockSize> memory(disk);
    BDM_EQ(memory.Init(), ResultStatus::ok);
    BDM_EQ(memory.GetCapacity(), deviceBytes);

    HugeBlockDevice huge;
    BlockDeviceMemory<blockSize> clamped(huge);
    BDM_EQ(clamped.Init(), ResultStatus::ok);
    BDM_EQ(clamped.GetCapacity(), 0xFFFFFFFFu);
}


} // namespace


int main() {
    TestAlignedRead();
    TestAlignedWrite();
    TestUnalignedHeadRead();
    TestReadHeadAndTail();
    TestUnalignedHeadWrite();
    TestUnalignedTailWrite();
    TestUnalignedHeadAndTailWrite();
    TestWriteInsideOneBlock();
    TestWriteAcrossManyBlocks();
    TestWriteEndingAtCapacity();
    TestRangePastCapacity();
    TestReadDeviceError();
    TestReadErrorInWrite();
    TestWriteDeviceError();
    TestWriteFailsMidway();
    TestBlockLargerThanBuffer();
    TestBeforeInit();
    TestCapacity();

    if (failureCount != 0) {
        std::fprintf(stderr, "TestBlockDeviceMemory: %d check(s) failed\n", failureCount);
        return 1;
    }

    std::printf("TestBlockDeviceMemory: all checks passed\n");
    return 0;
}
