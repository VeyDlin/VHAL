#pragma once
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


namespace VUB {


// The data a download sends. Size is its length in bytes. Tag changes whenever the data changes, and a receiver that resumes compares it.
// Read copies the bytes at an offset: busy means the data is not ready, so nothing is sent this time and the same part is read again at the
// next call. Any other error ends the transfer. Crc32 is the CRC-32 of the whole data when the source knows it in advance, for example a file;
// the default says it does not.
class ISource {
public:
	virtual ~ISource() = default;


	virtual uint32 Size() const = 0;


	virtual uint32 Tag() const = 0;


	virtual ResultStatus Read(uint32 offset, std::span<uint8> bytes) = 0;


	virtual Result<uint32> Crc32() const {
		return ResultStatus::notSupported;
	}
};


// The place an upload writes to. Write stores the bytes at an offset: busy means the part is not taken now, so it is dropped unmarked and the
// receiver asks for it again, which paces the sender by this sink. Any other error ends the transfer. ReadBack copies stored bytes, for the
// CRC check; the default says it cannot. Finish is called once, with the result, the size of the data and the CRC-32 when it is known.
class ISink {
public:
	virtual ~ISink() = default;


	virtual ResultStatus Write(uint32 offset, std::span<const uint8> bytes) = 0;


	virtual ResultStatus ReadBack(uint32 offset, std::span<uint8> bytes) {
		(void)offset;
		(void)bytes;
		return ResultStatus::notSupported;
	}


	virtual void Finish(ResultStatus result, uint32 size, Result<uint32> crc) = 0;
};


// A source over a readable memory: the bytes from offset to offset + size of the memory, with the tag the application gives. A read that
// leaves the source is outOfRange, and so is one past the memory's end.
class MemorySource : public ISource {
public:
	MemorySource(IReadableMemory& memory, uint32 offset, uint32 size, uint32 tag) :
		memory(memory), offset(offset), size(size), tag(tag)
	{
	}


	uint32 Size() const override {
		return size;
	}


	uint32 Tag() const override {
		return tag;
	}


	ResultStatus Read(uint32 at, std::span<uint8> bytes) override {
		if (at > size || bytes.size() > static_cast<std::size_t>(size - at)) {
			return ResultStatus::outOfRange;
		}

		const uint64 address = static_cast<uint64>(offset) + at;
		if (address > 0xFFFFFFFFu) {
			return ResultStatus::outOfRange;
		}

		return memory.Read(static_cast<uint32>(address), bytes);
	}


private:
	IReadableMemory& memory;
	uint32 offset;
	uint32 size;
	uint32 tag;
};


// A sink over a random-access memory: the part at offset is written to the same address of the memory. The result of Finish is kept, so the
// application can read it after the transfer.
class MemorySink : public ISink {
public:
	explicit MemorySink(IRandomAccessMemory& memory) : memory(memory)
	{
	}


	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
		return memory.Write(offset, bytes);
	}


	ResultStatus ReadBack(uint32 offset, std::span<uint8> bytes) override {
		return memory.Read(offset, bytes);
	}


	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		finished = true;
		finalResult = result;
		finalSize = size;
		finalCrc = crc;
	}


	bool Finished() const {
		return finished;
	}


	ResultStatus FinalResult() const {
		return finalResult;
	}


	uint32 FinalSize() const {
		return finalSize;
	}


private:
	IRandomAccessMemory& memory;
	bool finished = false;
	ResultStatus finalResult = ResultStatus::notAvailable;
	uint32 finalSize = 0;
	Result<uint32> finalCrc = ResultStatus::notSupported;
};


}
