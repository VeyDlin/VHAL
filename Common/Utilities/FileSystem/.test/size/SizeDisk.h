#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>


// The medium of the size programs. Its storage is volatile and zero, so the compiler cannot fold the signature checks of a
// scheme or a probe to a constant: the whole detection code of the listed schemes and probes must be linked, which is what the
// table measures. The baseline program reads the same medium, so the device code and the 4 KB of storage cancel in every row.
inline volatile uint8 SizeStorage[4096] = {};


class SizeDisk : public IBlockDevice {
public:
	uint32 GetBlockSize() const override {
		return 512;
	}


	uint32 GetBlockCount() const override {
		return 8;
	}


	ResultStatus Read(uint32 firstBlock, std::span<uint8> data) override {
		ResultStatus status = CheckRange(512, 8, firstBlock, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		std::size_t offset = static_cast<std::size_t>(firstBlock) * 512;
		for (std::size_t index = 0; index < data.size(); index++) {
			data[index] = SizeStorage[offset + index];
		}

		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 firstBlock, std::span<const uint8> data) override {
		(void)firstBlock;
		(void)data;
		return ResultStatus::notSupported;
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
