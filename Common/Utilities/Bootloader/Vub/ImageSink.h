#pragma once
#include <Protocols/VUB/Requests/Transfer.h>
#include <Utilities/Bootloader/ImageCore.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// The sink of an upload to the image: each part goes into the core's write stream, and only the next offset is taken. The CBC and CTR
// chains and the write position need the bytes in order, and the receiver holds a part only after the sink accepted it.
//
// A part past the declared size, or past the region without its header, is outOfRange. A part beyond the next offset is busy: the receiver
// drops it unmarked and asks for it again, which paces the sender. A part below the next offset cannot come from a receiver that holds a
// part only after it was taken, so it is invalidData. A core write error, or a part the write gate refuses, ends the transfer; the core
// keeps the error for Finalize.
//
// Finish is not used: the core keeps no tail. A plain loader pads an unaligned last write with 0xFF inside its own write, and an AES
// loader in ECB or CBC needs whole blocks, which the host pads as it does today. Finalize checks the result end to end.
namespace VubBootloader {


template<typename Core>
class ImageSink : public VUB::ISink {
public:
	using BootloaderStatus = typename Core::BootloaderStatus;


private:
	Core& core;
	uint32 declaredBytes = 0;
	uint32 capacityBytes = 0;
	uint32 nextOffset = 0;


public:
	explicit ImageSink(Core& coreRef) :
		core(coreRef)
	{
	}


	// Begins an upload of size bytes. The region takes capacity bytes, the header excluded. The write stream must be at its start.
	void Start(uint32 size, uint32 capacity) {
		declaredBytes = size;
		capacityBytes = capacity;
		nextOffset = 0;
	}


	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
		const uint64 end = static_cast<uint64>(offset) + bytes.size();
		if (end > declaredBytes || end > capacityBytes) {
			return ResultStatus::outOfRange;
		}

		if (offset > nextOffset) {
			return ResultStatus::busy;
		}

		if (offset < nextOffset) {
			return ResultStatus::invalidData;
		}

		// The gate runs on every part: an erase, a new vector or an unlock may have changed the image since the upload began. A refusal
		// fails the core's stream and ends the transfer. Busy is stored as Error, so that Finalize does not ask for a retry forever.
		BootloaderStatus gate = core.WriteGate(bytes.size());
		if (gate != BootloaderStatus::Success) {
			core.FailWriteStream(gate == BootloaderStatus::Busy ? BootloaderStatus::Error : gate);
			return ResultStatus::error;
		}

		BootloaderStatus status = core.WriteUnchecked(bytes);
		if (status != BootloaderStatus::Success) {
			return ResultStatus::error;
		}

		nextOffset += static_cast<uint32>(bytes.size());
		return ResultStatus::ok;
	}


	// Finish is not used: see the notes above.
	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		(void)result;
		(void)size;
		(void)crc;
	}
};


}
