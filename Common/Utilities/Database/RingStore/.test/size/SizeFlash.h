#pragma once
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <span>


// A raw flash with no array, for the probes: its reads return erased bytes, and its programs and erases are accepted and dropped. A
// probe measures the code of the store, not a part. The geometry is a W25Q16JV's: 4 KB erase units and 256-byte pages.
class SizeFlash : public IRawFlash {
public:
	RawFlashGeometry GetGeometry() const override {
		RawFlashGeometry geometry;
		geometry.capacity = 2ULL * 1024ULL * 1024ULL;
		geometry.programSize = 256U;
		geometry.eraseSize = 4096U;
		return geometry;
	}


	ResultStatus Identify(RawFlashIdentity& identity) override {
		(void)identity;
		return ResultStatus::notSupported;
	}


	ResultStatus Read(RawFlashAddress address, std::span<uint8> data) override {
		(void)address;
		for (uint8& value : data) {
			value = 0xFFU;
		}

		return ResultStatus::ok;
	}


	ResultStatus Program(RawFlashAddress address, std::span<const uint8> data) override {
		(void)address;
		(void)data;
		return ResultStatus::ok;
	}


	ResultStatus Erase(RawFlashAddress address) override {
		(void)address;
		return ResultStatus::ok;
	}


	ResultStatus EraseAll() override {
		return ResultStatus::notSupported;
	}


	bool IsBusy() override {
		return false;
	}


	ResultStatus WaitReady(uint32 timeoutMs) override {
		(void)timeoutMs;
		return ResultStatus::ok;
	}
};
