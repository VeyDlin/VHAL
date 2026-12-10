#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <span>
#include <utility>
#include <vector>


// The medium of the FAT tests: an image in memory, a removable card, a read-only switch and a write cut for the power-loss
// tests. A cut makes the first write at the cut position fail with powerFailure and every later write fail too, so the image
// holds the state of a power loss at that write. Bytes() gives the image for the cross-link check.

namespace FatTest {


// The entries of a log whose first block lies in [firstBlock, endBlock).
inline uint32 CountIn(const std::vector<uint32>& blocks, uint32 firstBlock, uint32 endBlock) {
	uint32 count = 0;
	for (uint32 block : blocks) {
		if (block >= firstBlock && block < endBlock) {
			count++;
		}
	}

	return count;
}


class Disk : public IBlockDevice {
private:
	uint32 blockSize;
	uint32 blockCount;
	std::vector<uint8> bytes;
	bool present = true;
	bool readOnly = false;
	uint32 writeCount = 0;
	uint32 cutAfter = 0;
	bool cut = false;
	std::vector<uint32> readBlocks;
	std::vector<uint32> writeBlocks;


public:
	Disk(uint32 size, std::vector<uint8> image) : blockSize(size), blockCount(static_cast<uint32>(image.size() / size)), bytes(std::move(image)) {
	}


	uint32 GetBlockSize() const override {
		return blockSize;
	}


	uint32 GetBlockCount() const override {
		return blockCount;
	}


	ResultStatus Read(uint32 firstBlock, std::span<uint8> data) override {
		ResultStatus status = CheckRange(blockSize, blockCount, firstBlock, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!present) {
			return ResultStatus::notExist;
		}

		readBlocks.push_back(firstBlock);
		std::size_t offset = static_cast<std::size_t>(firstBlock) * blockSize;
		std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(offset), data.size(), data.begin());
		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 firstBlock, std::span<const uint8> data) override {
		ResultStatus status = CheckRange(blockSize, blockCount, firstBlock, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!present) {
			return ResultStatus::notExist;
		}

		writeBlocks.push_back(firstBlock);
		if (readOnly) {
			return ResultStatus::readOnly;
		}

		if (cutAfter != 0 && writeCount >= cutAfter) {
			cut = true;
			return ResultStatus::powerFailure;
		}

		std::size_t offset = static_cast<std::size_t>(firstBlock) * blockSize;
		std::copy_n(data.begin(), data.size(), bytes.begin() + static_cast<std::ptrdiff_t>(offset));
		writeCount++;
		return ResultStatus::ok;
	}


	ResultStatus Sync() override {
		return ResultStatus::ok;
	}


	ResultStatus IsReadOnly() override {
		return readOnly ? ResultStatus::readOnly : ResultStatus::ok;
	}


	ResultStatus IsPresent() override {
		return present ? ResultStatus::ok : ResultStatus::notExist;
	}


	void SetPresent(bool value) {
		present = value;
	}


	void SetReadOnly(bool value) {
		readOnly = value;
	}


	void SetCutAfter(uint32 writes) {
		cutAfter = writes;
		writeCount = 0;
		cut = false;
	}


	uint32 WriteCount() const {
		return writeCount;
	}


	bool WasCut() const {
		return cut;
	}


	// Forgets the logged reads and writes, so a count starts from a known point.
	void ClearLogs() {
		readBlocks.clear();
		writeBlocks.clear();
	}


	// The successful reads whose first block lies in [firstBlock, endBlock).
	uint32 ReadsIn(uint32 firstBlock, uint32 endBlock) const {
		return CountIn(readBlocks, firstBlock, endBlock);
	}


	// The writes whose first block lies in [firstBlock, endBlock), counting the writes that failed too.
	uint32 WritesIn(uint32 firstBlock, uint32 endBlock) const {
		return CountIn(writeBlocks, firstBlock, endBlock);
	}


	// The first block of the last write attempt, or zero when there was none.
	uint32 LastWriteBlock() const {
		return writeBlocks.empty() ? 0 : writeBlocks.back();
	}


	std::vector<uint8>& Bytes() {
		return bytes;
	}


	const std::vector<uint8>& Bytes() const {
		return bytes;
	}
};
}
