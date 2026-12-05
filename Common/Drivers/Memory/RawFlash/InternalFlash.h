#pragma once
#include <VHAL.h>
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <Utilities/DataTypes.h>
#include <cstdint>
#include <span>


// The MCU's own flash as an IRawFlash, over one region of a port FLASH adapter (Periphery/Adapter/Port/STM32/F4, G0 and G4 hold
// them). The region is whole erase units of one size, and the start and the size are given in device addresses. The class does
// not erase the code: a region that starts below protectedEnd is refused at Init.
//
// The adapter type must provide: SetParameters, Unlock, Lock, Read(const uint8*, span), WriteData, StartSectorErase, WaitOperation,
// IsOperationBusy, GetSectorNumber, GetSectorStart, GetSectorSize, GetEraseTimeoutMs, GetProgramUnitBytes, GetParameters, NoSector and
// ProgramOnce. The write unit is read from the adapter when the region is checked, because a port's parallelism can depend on
// its parameters (the F4 PSIZE follows the supply). A
// family with ECC also provides static HandleNmi(), which InternalFlash forwards.
//
// Addresses are relative to the region: the first byte of the region is address 0. Program and Erase unlock the flash with the keys
// given at Init. A program is refused unless its address and size are whole write units, so no unit is programmed twice in
// pieces: a unit left partly programmed would be programmed again later, which a once-only part refuses. The caller erases first.
// Erase starts the erase and returns. WaitReady ends it, and never waits longer than the datasheet maximum of the sector.
//
// Context: thread context only, like every IRawFlash. Read takes the flash's ECC state into account on the families that have it.
template<typename AdapterType>
class InternalFlash : public IRawFlash {
public:
	// A region of the device flash, in device addresses. Its start and size must be whole erase units of one size.
	struct FlashRegion {
		uint32 start = 0;
		uint32 size = 0;
	};


private:
	AdapterType* flash = nullptr;
	FlashRegion region{};
	uint32 eraseUnit = 0;
	uint32 keyOne = 0;
	uint32 keyTwo = 0;
	uint32 eraseBoundMs = 0;
	uint64 eraseStartMs = 0;
	bool erasing = false;
	bool ready = false;


public:
	using IRawFlash::Read;


	// Checks the region against the device, then starts the adapter on it. The region must be whole erase units of one size (the
	// sectors of the device map, or the pages), start on a unit boundary and lie above protectedEnd. key1 and key2 unlock the flash
	// for each program and erase. Any refusal returns invalidParameter before the adapter is touched.
	ResultStatus Init(AdapterType& flashAdapter, FlashRegion newRegion, uint32 protectedEnd, uint32 key1, uint32 key2) {
		ready = false;

		ResultStatus status = CheckRegion(flashAdapter, newRegion, protectedEnd);
		if (status != ResultStatus::ok) {
			return status;
		}

		// The adapter's own parameters, so the supply the port was given is kept, and only the region is changed.
		typename AdapterType::Parameters parameters = flashAdapter.GetParameters();
		parameters.startAddress = newRegion.start;
		parameters.endAddress = newRegion.start + newRegion.size;

		status = flashAdapter.SetParameters(parameters);
		if (status != ResultStatus::ok) {
			return status;
		}

		flash = &flashAdapter;
		region = newRegion;
		eraseUnit = flashAdapter.GetSectorSize(flashAdapter.GetSectorNumber(newRegion.start));
		keyOne = key1;
		keyTwo = key2;
		erasing = false;
		eraseBoundMs = 0;
		eraseStartMs = 0;
		ready = true;

		return ResultStatus::ok;
	}


	RawFlashGeometry GetGeometry() const override {
		RawFlashGeometry geometry;
		if (!ready) {
			return geometry;
		}

		geometry.capacity = region.size;
		geometry.addressUnit = 1;
		geometry.programSize = eraseUnit;
		geometry.eraseSize = eraseUnit;
		geometry.dieCount = 1;
		geometry.writeUnit = flash->GetProgramUnitBytes();
		geometry.rewrite = AdapterType::ProgramOnce ? RewriteRule::once : RewriteRule::clearBits;

		return geometry;
	}


	// The MCU has no identity to read through this path.
	ResultStatus Identify(RawFlashIdentity& identity) override {
		identity = RawFlashIdentity{};
		return ResultStatus::notSupported;
	}


	// Reads data.size() bytes. A read that hits a double ECC error on a family with ECC returns readError.
	ResultStatus Read(RawFlashAddress address, std::span<uint8> data) override {
		if (!ready) {
			return ResultStatus::noInit;
		}

		ResultStatus status = CheckRange(GetGeometry(), address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		return flash->Read(DeviceBytes(address.unit), data);
	}


	// Programs data at a whole number of write units. The write happens inside this call, so WaitReady has nothing to end.
	ResultStatus Program(RawFlashAddress address, std::span<const uint8> data) override {
		if (!ready) {
			return ResultStatus::noInit;
		}

		ResultStatus status = CheckRange(GetGeometry(), address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		uint64 size = data.size();
		uint64 unit = flash->GetProgramUnitBytes();
		if (unit == 0) {
			return ResultStatus::invalidParameter;
		}

		if (size == 0) {
			return ResultStatus::ok;
		}

		if (address.unit % unit != 0 || size % unit != 0) {
			return ResultStatus::invalidParameter;
		}

		// A program stays inside one erase unit (programSize is the erase unit).
		if (static_cast<uint64>(address.unit % eraseUnit) + size > eraseUnit) {
			return ResultStatus::invalidParameter;
		}

		status = flash->Unlock(keyOne, keyTwo);
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32* target = reinterpret_cast<uint32*>(static_cast<uintptr_t>(region.start + address.unit));
		status = flash->WriteData(target, data.data(), data.size());
		flash->Lock();

		return status;
	}


	// Starts the erase of the erase unit that begins at address. invalidParameter unless the address starts a unit of the region.
	ResultStatus Erase(RawFlashAddress address) override {
		if (!ready) {
			return ResultStatus::noInit;
		}

		if (address.offset != 0 || address.unit >= region.size) {
			return ResultStatus::invalidParameter;
		}

		if (address.unit % eraseUnit != 0) {
			return ResultStatus::invalidParameter;
		}

		uint32 sector = flash->GetSectorNumber(region.start + address.unit);
		if (sector == AdapterType::NoSector) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus status = flash->Unlock(keyOne, keyTwo);
		if (status != ResultStatus::ok) {
			return status;
		}

		uint64 startMs = System::GetMs();
		status = flash->StartSectorErase(sector);
		if (status == ResultStatus::ok) {
			erasing = true;
			eraseStartMs = startMs;
			eraseBoundMs = flash->GetEraseTimeoutMs(sector);
		}

		return status;
	}


	// The whole device is not this region's to erase.
	ResultStatus EraseAll() override {
		return ResultStatus::notSupported;
	}


	bool IsBusy() override {
		return ready && flash->IsOperationBusy();
	}


	// Waits up to timeoutMs for the erase that Erase started. The erase has eraseBoundMs from its start in all: the waits after the first
	// share what is left of that, and once it is spent WaitReady returns timeout at once.
	ResultStatus WaitReady(uint32 timeoutMs) override {
		if (!ready) {
			return ResultStatus::noInit;
		}

		uint32 waitMs = timeoutMs;
		if (erasing) {
			uint64 spentMs = System::GetMs() - eraseStartMs;
			if (spentMs >= eraseBoundMs) {
				return ResultStatus::timeout;
			}

			uint64 leftMs = eraseBoundMs - spentMs;
			if (leftMs < waitMs) {
				waitMs = static_cast<uint32>(leftMs);
			}
		}

		ResultStatus status = flash->WaitOperation(waitMs);
		if (status != ResultStatus::timeout) {
			erasing = false;
			flash->Lock();
		}

		return status;
	}


	// Called first from the BSP's NMI_Handler. Returns true when the NMI was a double ECC error of the flash. Only families with ECC
	// have it; without the hook a double ECC error stays fatal.
	static bool HandleNmi() requires requires { AdapterType::HandleNmi(); } {
		return AdapterType::HandleNmi();
	}


private:
	// The region of the device as a pointer to a byte at offset.
	const uint8* DeviceBytes(uint32 offset) const {
		return reinterpret_cast<const uint8*>(static_cast<uintptr_t>(region.start + offset));
	}


	// The region is whole erase units of one size, starting on a unit boundary and above protectedEnd.
	static ResultStatus CheckRegion(AdapterType& flashAdapter, FlashRegion candidate, uint32 protectedEnd) {
		uint64 start = candidate.start;
		uint64 end = start + candidate.size;
		if (candidate.size == 0 || end > (static_cast<uint64>(1) << 32)) {
			return ResultStatus::invalidParameter;
		}

		if (candidate.start < protectedEnd) {
			return ResultStatus::invalidParameter;
		}

		uint32 first = flashAdapter.GetSectorNumber(candidate.start);
		if (first == AdapterType::NoSector) {
			return ResultStatus::invalidParameter;
		}

		uint32 unit = flashAdapter.GetSectorSize(first);
		if (unit == 0 || flashAdapter.GetSectorStart(first) != candidate.start || candidate.size % unit != 0) {
			return ResultStatus::invalidParameter;
		}

		uint32 writeUnit = flashAdapter.GetProgramUnitBytes();
		if (writeUnit == 0 || unit % writeUnit != 0) {
			return ResultStatus::invalidParameter;
		}

		for (uint64 position = start; position < end; position += unit) {
			uint32 sector = flashAdapter.GetSectorNumber(static_cast<uint32>(position));
			if (sector == AdapterType::NoSector || flashAdapter.GetSectorStart(sector) != position || flashAdapter.GetSectorSize(sector) != unit) {
				return ResultStatus::invalidParameter;
			}
		}

		return ResultStatus::ok;
	}
};
