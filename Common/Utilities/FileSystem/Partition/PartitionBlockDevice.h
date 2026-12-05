#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/FileSystem/Partition/PartitionTable.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// A partition as a block device of its own: a range of the parent medium's blocks, with the parent's block size. Attach checks
// the range against the parent's geometry, so a partition that starts past the medium, ends past it, or holds no blocks is
// refused before any data is read.
//
//   PartitionBlockDevice partition(disk, table.At(0));
//   ResultStatus attached = partition.Attach();
//
// Read and Write map the partition's block number to the parent's, and a range past the partition's end is outOfRange without a
// call to the parent. The presence and the write protection are the parent's, so an ejected medium or a protected card is
// reported as it is.
//
// The geometry is the parent's block size and the partition's block count. The count is 0 until Attach succeeds, so a device
// that was not attached refuses every read and write.
class PartitionBlockDevice : public IBlockDevice {
private:
	IBlockDevice& parent;
	PartitionRange range;
	bool attached = false;


public:
	PartitionBlockDevice(IBlockDevice& parentDevice, PartitionRange partitionRange) : parent(parentDevice), range(partitionRange) {
	}


	// Checks the range against the parent. ok, invalidParameter for no blocks, or outOfRange when the partition does not lie
	// inside the parent or its last block is past 0xFFFFFFFF.
	ResultStatus Attach() {
		uint32 parentBlocks = parent.GetBlockCount();
		if (range.blockCount == 0) {
			attached = false;
			return ResultStatus::invalidParameter;
		}

		if (range.firstBlock > parentBlocks || range.blockCount > parentBlocks - range.firstBlock) {
			attached = false;
			return ResultStatus::outOfRange;
		}

		if (static_cast<uint64>(range.firstBlock) + range.blockCount > 0x100000000ull) {
			attached = false;
			return ResultStatus::outOfRange;
		}

		attached = true;
		return ResultStatus::ok;
	}


	uint32 GetBlockSize() const override {
		return parent.GetBlockSize();
	}


	uint32 GetBlockCount() const override {
		return attached ? range.blockCount : 0;
	}


	ResultStatus Read(uint32 firstBlock, std::span<uint8> data) override {
		if (!attached) {
			return ResultStatus::noInit;
		}

		ResultStatus status = CheckRange(GetBlockSize(), range.blockCount, firstBlock, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		return parent.Read(range.firstBlock + firstBlock, data);
	}


	ResultStatus Write(uint32 firstBlock, std::span<const uint8> data) override {
		if (!attached) {
			return ResultStatus::noInit;
		}

		ResultStatus status = CheckRange(GetBlockSize(), range.blockCount, firstBlock, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		return parent.Write(range.firstBlock + firstBlock, data);
	}


	ResultStatus Sync() override {
		if (!attached) {
			return ResultStatus::noInit;
		}

		return parent.Sync();
	}


	ResultStatus IsReadOnly() override {
		if (!attached) {
			return ResultStatus::noInit;
		}

		return parent.IsReadOnly();
	}


	ResultStatus IsPresent() override {
		if (!attached) {
			return ResultStatus::noInit;
		}

		return parent.IsPresent();
	}
};
