#pragma once
#include <Protocols/VUB/Requests/Transfer.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <span>


namespace VUB {


// A decorator of a sink that writes behind: the parts of a transfer are copied into the stage, one contiguous run at a time, and the inner sink gets
// the run in one write when it is full, when the next part is not its end, or when the transfer commits. The parts are small and the storage
// pays its command cost per write, so a run of parts costs one write of the inner sink. The stage belongs to the caller, so the caller can place
// it in memory that a DMA reads with no bounce copy. A busy flush keeps the run and is returned, so the transfer asks again; any other error of a
// flush is returned from the call that flushed, and the run is dropped. A write longer than the stage is written to the inner sink directly.
// ReadBack flushes the run when the range reads back is in it, so the inner sink holds the bytes it reads. Commit flushes, then commits the inner
// sink. Finish flushes on a best-effort basis, and then finishes the inner sink with its result. The bounds of a write are checked by the inner
// sink, when the run is flushed: a part past its capacity ends the transfer at the flush.
class WriteBehindSink : public ISink {
public:
	WriteBehindSink(ISink& inner, std::span<uint8> stage) :
		inner(inner), stage(stage)
	{
	}


	ResultStatus Write(uint32 at, std::span<const uint8> bytes) override {
		if (bytes.empty()) {
			return ResultStatus::ok;
		}

		if (bytes.size() > stage.size()) {
			const ResultStatus flushed = Flush();
			if (flushed != ResultStatus::ok) {
				return flushed;
			}

			return inner.Write(at, bytes);
		}

		if (filled > 0 && (!Continues(at) || bytes.size() > stage.size() - filled)) {
			const ResultStatus flushed = Flush();
			if (flushed != ResultStatus::ok) {
				return flushed;
			}
		}

		if (filled == 0) {
			start = at;
		}

		std::copy(bytes.begin(), bytes.end(), stage.subspan(filled).begin());
		filled += bytes.size();
		// A full run is written now. A busy answer here keeps the bytes in the run, and the part is asked again: the second write of it goes into
		// the run again or, when the run has been written, into a new one.
		if (filled == stage.size()) {
			return Flush();
		}

		return ResultStatus::ok;
	}


	ResultStatus ReadBack(uint32 at, std::span<uint8> bytes) override {
		// The probe of a transfer, an empty span, goes to the inner sink as it is, so the inner sink answers whether it reads back.
		if (!bytes.empty() && Overlaps(at, bytes.size())) {
			const ResultStatus flushed = Flush();
			if (flushed != ResultStatus::ok) {
				return flushed;
			}
		}

		return inner.ReadBack(at, bytes);
	}


	ResultStatus Commit() override {
		const ResultStatus flushed = Flush();
		if (flushed != ResultStatus::ok) {
			return flushed;
		}

		return inner.Commit();
	}


	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		static_cast<void>(Flush());
		inner.Finish(result, size, crc);
	}


private:
	// The run is written to the inner sink. A busy answer keeps it for the next call; any other answer empties it, since a write that failed is not
	// written again, and the answer is returned.
	ResultStatus Flush() {
		if (filled == 0) {
			return ResultStatus::ok;
		}

		const ResultStatus status = inner.Write(start, stage.first(filled));
		if (status == ResultStatus::busy) {
			return status;
		}

		filled = 0;
		return status;
	}


	// True when a write at the offset starts where the run ends.
	bool Continues(uint32 at) const {
		return static_cast<uint64>(at) == static_cast<uint64>(start) + filled;
	}


	// True when the range of length bytes at the offset shares a byte with the run.
	bool Overlaps(uint32 at, std::size_t length) const {
		if (filled == 0) {
			return false;
		}

		const uint64 end = static_cast<uint64>(start) + filled;
		return static_cast<uint64>(at) < end && static_cast<uint64>(at) + length > start;
	}


	ISink& inner;
	std::span<uint8> stage;
	uint32 start = 0;
	std::size_t filled = 0;
};


}
