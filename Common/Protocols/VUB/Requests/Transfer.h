#pragma once
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Protocols/VUB/Requests/Wire.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


namespace VUB {


// The direction of a transfer engine, a template parameter. A download is sent by the responder, and its engines use the download kinds
// (START, ASK and PART). An upload is sent by the requester, and its engines use the upload kinds (the START tail of the request, UPLOAD ASK
// and UPLOAD PART). An engine has one direction, so a layer pays only for the directions its Plan has.
enum class TransferDirection : uint8 {
	download,
	upload
};


// The kind of the ASK of a direction: the download's ASK, or the UPLOAD ASK, which has the same layout.
constexpr uint8 AskKindOf(TransferDirection direction) {
	return direction == TransferDirection::download ? RequestWire::KindAsk : RequestWire::KindUploadAsk;
}


// The kind of the PART of a direction: the download's PART, or the UPLOAD PART, which has the same layout.
constexpr uint8 PartKindOf(TransferDirection direction) {
	return direction == TransferDirection::download ? RequestWire::KindPart : RequestWire::KindUploadPart;
}


// The data a download sends. Size is its length in bytes. Tag changes whenever the data changes, and a receiver that resumes compares it.
// Read copies the bytes at an offset: busy means the data is not ready, so nothing is sent this time and the same part is read again at the
// next call. Any other error ends the transfer. Crc32 is the CRC-32 of the whole data when the source knows it in advance, for example a file;
// the default says it does not.
class ISource {
public:
	virtual uint32 Size() const = 0;


	virtual uint32 Tag() const = 0;


	virtual ResultStatus Read(uint32 offset, std::span<uint8> bytes) = 0;


	virtual Result<uint32> Crc32() const {
		return ResultStatus::notSupported;
	}


protected:
	// Not deleted through the base: the destructor is protected and non-virtual, so no deleting destructor (and no heap free) is linked
	// into a program that never deletes a source.
	~ISource() = default;
};


// The place an upload writes to. Write stores the bytes at an offset: busy means the part is not taken now, so it is dropped unmarked and the
// receiver asks for it again, which paces the sender by this sink. Any other error ends the transfer. The size of the transfer is the peer's
// claim, so Write checks its own bounds and answers outOfRange past what it can take. ReadBack copies stored bytes, for the
// CRC check; the default says it cannot. Commit is called once, when every byte of the transfer is written and before the transfer is reported as
// complete: busy asks again at the next Process, and any other error ends the transfer with it. A sink that has nothing to flush keeps the
// default, which is ok. Finish is called once, with the result, the size of the data and the CRC-32 when it is known.
class ISink {
public:
	virtual ResultStatus Write(uint32 offset, std::span<const uint8> bytes) = 0;


	virtual ResultStatus ReadBack(uint32 offset, std::span<uint8> bytes) {
		(void)offset;
		(void)bytes;
		return ResultStatus::notSupported;
	}


	virtual ResultStatus Commit() {
		return ResultStatus::ok;
	}


	virtual void Finish(ResultStatus result, uint32 size, Result<uint32> crc) = 0;


protected:
	// Not deleted through the base: the destructor is protected and non-virtual, so no deleting destructor (and no heap free) is linked
	// into a program that never deletes a sink.
	~ISink() = default;
};


// The resume of a download after a restart: the size and data tag the transfer had, and the bytes already written. The new START must carry
// the same size and tag, or the transfer ends with invalidData and DataChanged. The transfer starts at base rounded down to a part.
struct ResumeAt {
	uint32 size = 0;
	uint32 dataTag = 0;
	uint32 base = 0;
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


// A sink over a window of a random-access memory: the window starts at offset and holds capacity bytes. The part at o is written to offset + o.
// The size of a transfer is the peer's claim, so the sink checks its own bounds: a write that ends past capacity is outOfRange, and the memory
// is not written. The result of Finish is kept, so the application can read it after the transfer.
class MemorySink : public ISink {
public:
	MemorySink(IRandomAccessMemory& memory, uint32 offset, uint32 capacity) :
		memory(memory), offset(offset), capacity(capacity)
	{
	}


	ResultStatus Write(uint32 at, std::span<const uint8> bytes) override {
		uint32 address = 0;
		if (!MemoryAddress(at, bytes.size(), address)) {
			return ResultStatus::outOfRange;
		}

		return memory.Write(address, bytes);
	}


	ResultStatus ReadBack(uint32 at, std::span<uint8> bytes) override {
		uint32 address = 0;
		if (!MemoryAddress(at, bytes.size(), address)) {
			return ResultStatus::outOfRange;
		}

		return memory.Read(address, bytes);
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
	// The memory address of a range at, when the range of length bytes lies inside the window; false when it leaves the window or the memory.
	bool MemoryAddress(uint32 at, std::size_t length, uint32& address) const {
		if (at > capacity || length > static_cast<std::size_t>(capacity - at)) {
			return false;
		}

		const uint64 wide = static_cast<uint64>(offset) + at;
		if (wide > 0xFFFFFFFFu) {
			return false;
		}

		address = static_cast<uint32>(wide);
		return true;
	}


	IRandomAccessMemory& memory;
	uint32 offset;
	uint32 capacity;
	bool finished = false;
	ResultStatus finalResult = ResultStatus::notAvailable;
	uint32 finalSize = 0;
	Result<uint32> finalCrc = ResultStatus::notSupported;
};


}
