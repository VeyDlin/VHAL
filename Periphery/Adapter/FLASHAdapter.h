#pragma once
#include <cstddef>
#include <span>
#include "IAdapter.h"

#define VHAL_FLASH_ADAPTER


template<typename HandleType>
class FLASHAdapter : public IAdapter {
public:
	enum class FlashProtectionLevel {
	    Level0,     // No protection - full access (debug/programming allowed)
	    Level1,     // Partial protection - external access blocked, code runs
	    Level2,     // Maximum protection - permanent, cannot downgrade
	    Unknown     // Unrecognized protection level
	};

	struct Parameters {
		uint32 startAddress = 0;
		uint32 endAddress = 0;
		// The VDD supply in millivolts. Only a port whose program parallelism follows the supply reads it (F4, RM0383 section
		// 3.5.2); the others ignore it. 0 means not given, and such a port refuses the parameters.
		uint32 supplyMv = 0;
	};


	// The sector of an address when no sector holds it.
	static constexpr uint32 NoSector = 0xFFFFFFFFUL;


protected:
	HandleType *flashHandle = nullptr;
	Parameters parameters{};

public:
	FLASHAdapter() = default;
	FLASHAdapter(HandleType *flash) : flashHandle(flash) { }

	virtual ResultStatus SetParameters(const Parameters &params) {
		parameters = params;
		ResultStatus status = Initialization();
		if(status == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		return status;
	}

	// The parameters the port holds, so a caller can change one field and set them again.
	const Parameters &GetParameters() const {
		return parameters;
	}

	virtual ResultStatus Unlock(uint32 key1, uint32 key2) = 0;
	virtual ResultStatus Lock() = 0;

	// Reads data.size() bytes at address. The range must lie inside the parameters' region (invalidParameter otherwise).
	// A read that hits an uncorrectable ECC error on a part with ECC returns readError.
	virtual ResultStatus Read(const uint8 *address, std::span<uint8> data) = 0;

	virtual ResultStatus WriteData(uint32 *address, const void *data, size_t size) = 0;
	virtual ResultStatus Write(uint16 *address, uint16 data) = 0;

	virtual ResultStatus PageErase(uint8 *address) = 0;
	virtual ResultStatus SectorErase(uint32 sectorNumber) = 0;
	virtual ResultStatus MassErase() = 0;

	// Start and wait erase. StartSectorErase sets the erase going and returns once the part accepts it; WaitOperation ends it,
	// or returns timeout after timeoutMs. A port that cannot split the erase keeps these defaults: the erase runs in
	// StartSectorErase, and there is nothing to wait for.
	virtual ResultStatus StartSectorErase(uint32 sectorNumber) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return SectorErase(sectorNumber);
	}


	virtual ResultStatus WaitOperation(uint32 timeoutMs) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		static_cast<void>(timeoutMs);
		return ResultStatus::ok;
	}


	virtual bool IsOperationBusy() {
		return false;
	}


	// The sector map. A port reports NoSector for an address outside its flash, and the erase unit of each sector. The erase
	// time bound is the datasheet maximum for the sector, in milliseconds.
	virtual uint32 GetSectorNumber(uint32 address) const {
		static_cast<void>(address);
		return NoSector;
	}


	virtual uint32 GetSectorStart(uint32 sectorNumber) const {
		static_cast<void>(sectorNumber);
		return 0;
	}


	virtual uint32 GetSectorSize(uint32 sectorNumber) const {
		static_cast<void>(sectorNumber);
		return 0;
	}


	virtual uint32 GetEraseTimeoutMs(uint32 sectorNumber) const {
		static_cast<void>(sectorNumber);
		return 0;
	}

	virtual ResultStatus GetStatus() = 0;
	virtual ResultStatus ClearStatusFlags() = 0;

	virtual Result<uint32> ReadOptionBytes() = 0;
	virtual ResultStatus WriteOptionBytes(uint32 optionBytes) = 0;

	virtual bool IsReadProtected() const = 0;
	virtual uint8 GetReadProtectionLevel() const = 0;
	virtual FlashProtectionLevel GetProtectionLevel() const = 0;
	virtual ResultStatus SetReadProtectionLevel(FlashProtectionLevel level) = 0;
	virtual ResultStatus DisableReadProtection() = 0;

	virtual ResultStatus UnlockOptionBytes() = 0;
	virtual ResultStatus LockOptionBytes() = 0;
	virtual bool IsOptionBytesLocked() const = 0;


protected:
	virtual ResultStatus Initialization() = 0;
};
