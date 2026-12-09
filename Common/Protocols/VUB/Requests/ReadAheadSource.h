#pragma once
#include <Protocols/VUB/Requests/Transfer.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <span>


namespace VUB {


// A decorator of a source that reads ahead: a read that is not in the stage refills it with one read of the inner source, of the stage's size or
// of the data that is left, whichever is less. The parts of a transfer are small, so one inner read serves many of them; a device's storage pays
// its command cost once per stage, not once per part. The stage belongs to the caller, so the caller can place it in memory that a DMA reads
// with no bounce copy. A read inside the staged range is copied from the stage, and a read longer than the stage goes to the inner source
// directly, into the caller's span. Size, Tag and Crc32 are the inner source's. The stage is empty before every inner read, so a busy or an error
// of the inner source leaves nothing staged, and the next read asks the inner source again.
class ReadAheadSource : public ISource {
public:
	ReadAheadSource(ISource& inner, std::span<uint8> stage) :
		inner(inner), stage(stage)
	{
	}


	uint32 Size() const override {
		return inner.Size();
	}


	uint32 Tag() const override {
		return inner.Tag();
	}


	Result<uint32> Crc32() const override {
		return inner.Crc32();
	}


	ResultStatus Read(uint32 at, std::span<uint8> bytes) override {
		const uint32 size = inner.Size();
		if (at > size || bytes.size() > static_cast<std::size_t>(size - at)) {
			return ResultStatus::outOfRange;
		}

		if (bytes.empty()) {
			return ResultStatus::ok;
		}

		if (Staged(at, bytes.size())) {
			std::copy_n(stage.data() + static_cast<std::size_t>(at - start), bytes.size(), bytes.data());
			return ResultStatus::ok;
		}

		// The stage is empty while the inner source runs, so a busy or an error leaves it so.
		filled = 0;
		if (bytes.size() > stage.size()) {
			return inner.Read(at, bytes);
		}

		const std::size_t length = std::min<std::size_t>(stage.size(), static_cast<std::size_t>(size - at));
		const ResultStatus status = inner.Read(at, stage.first(length));
		if (status != ResultStatus::ok) {
			return status;
		}

		start = at;
		filled = length;
		std::copy_n(stage.data(), bytes.size(), bytes.data());
		return ResultStatus::ok;
	}


	// Drops the staged range, so the next read asks the inner source again. A caller whose inner data changed calls it, for example a file
	// service when its volume changes, so that no read is served from the old data.
	void Invalidate() {
		filled = 0;
	}


private:
	// True when the range of length bytes at the offset lies inside the staged range.
	bool Staged(uint32 at, std::size_t length) const {
		if (filled == 0 || at < start) {
			return false;
		}

		const uint64 end = static_cast<uint64>(start) + filled;
		return static_cast<uint64>(at) + length <= end;
	}


	ISource& inner;
	std::span<uint8> stage;
	uint32 start = 0;
	std::size_t filled = 0;
};


}
