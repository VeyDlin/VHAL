#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// A port FLASH adapter for the size probes: the calls InternalFlash makes, with no effect. The sector map is uniform, of 16 KB sectors
// from 0x08000000, and the reads return 0xFF, as an erased flash does.
struct SizeFlashAdapter {
	static constexpr uint32 NoSector = 0xFFFFFFFFUL;
	static constexpr bool ProgramOnce = true;


	struct Parameters {
		uint32 startAddress = 0;
		uint32 endAddress = 0;
	};


	Parameters parameters;


	Parameters GetParameters() {
		return parameters;
	}


	ResultStatus SetParameters(const Parameters& value) {
		parameters = value;
		return ResultStatus::ok;
	}


	ResultStatus Unlock(uint32 keyOne, uint32 keyTwo) {
		(void)keyOne;
		(void)keyTwo;
		return ResultStatus::ok;
	}


	void Lock() {
	}


	ResultStatus Read(const uint8* source, std::span<uint8> data) {
		(void)source;
		for (std::size_t index = 0; index < data.size(); index++) {
			data[index] = 0xFF;
		}
		return ResultStatus::ok;
	}


	ResultStatus WriteData(uint32* target, const uint8* data, std::size_t size) {
		(void)target;
		(void)data;
		(void)size;
		return ResultStatus::ok;
	}


	uint32 GetSectorNumber(uint32 address) {
		return (address - 0x08000000UL) / 16384UL;
	}


	uint32 GetSectorStart(uint32 sector) {
		return 0x08000000UL + sector * 16384UL;
	}


	uint32 GetSectorSize(uint32 sector) {
		(void)sector;
		return 16384;
	}


	uint32 GetEraseTimeoutMs(uint32 sector) {
		(void)sector;
		return 1000;
	}


	uint32 GetProgramUnitBytes() {
		return 1;
	}


	ResultStatus StartSectorErase(uint32 sector) {
		(void)sector;
		return ResultStatus::ok;
	}


	ResultStatus WaitOperation(uint32 timeoutMs) {
		(void)timeoutMs;
		return ResultStatus::ok;
	}


	bool IsOperationBusy() {
		return false;
	}
};
