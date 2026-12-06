#pragma once
#include <Adapter/FLASHAdapter.h>
#include <Utilities/Time/Ticks.h>


using AFLASH = class FLASHAdapter001;

class FLASHAdapter001 : public FLASHAdapter<CMSDK_MTPREG_TypeDef> {
public:
	static inline constexpr uint32 MtpBase = CMSDK_MTP_BASE;      // 0x10000000
	static inline constexpr uint32 MtpSize = 0x8000;              // 32 KB
	static inline constexpr uint32 SectorSize = 1024;             // 1024 bytes per sector
	static inline constexpr uint32 SectorCount = 8;               // 8 sectors (sector 7 reserved for bootloader)
	static inline constexpr uint32 UnlockKey = 0x5A5A5A5A;

	uint32 inputBusClockHz = 0;

	FLASHAdapter001() = default;
	FLASHAdapter001(CMSDK_MTPREG_TypeDef *mtp, uint32 busClockHz) : FLASHAdapter(mtp), inputBusClockHz(busClockHz) {}

	virtual ~FLASHAdapter001() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}



	// Stops the controller: the interrupt enables are cleared, and the control register is locked with the clock setting that
	// Initialization wrote, as Lock() does. The sector lock register (MTP_ACLR) stays as it was.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		flashHandle->MTP_IER = 0;
		flashHandle->MTP_CR = GetCrClockValue();

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}



	// Defaults match the other ports, so generic code (FLASHBootloader) can call Unlock() without platform keys.
	ResultStatus Unlock(uint32 key1 = UnlockKey, uint32 key2 = 0) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// The part has one key register, so a second key cannot be applied and is refused before any register is written
		if (key2 != 0) {
			return ResultStatus::notSupported;
		}

		flashHandle->MTP_CLR = 0xFFFFFFFF;
		flashHandle->MTP_CR = 0x00000002;
		flashHandle->MTP_ACLR = 0x00000000;   // Unlock sectors 0-6 (sector 7 = bootloader)
		flashHandle->MTP_KEYR = key1;
		return ResultStatus::ok;
	}

	ResultStatus Lock() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		flashHandle->MTP_CR = GetCrClockValue();
		return ResultStatus::ok;
	}

	ResultStatus Read(const uint8 *address, std::span<uint8> data) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		for (size_t index = 0; index < data.size(); index++) {
			data[index] = address[index];
		}

		return ResultStatus::ok;
	}

	ResultStatus WriteData(uint32 *address, const void *data, size_t size) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		auto status = Unlock(UnlockKey, 0);
		if (status != ResultStatus::ok) {
			return status;
		}

		auto *src = static_cast<const uint8 *>(data);
		uintptr_t addr = reinterpret_cast<uintptr_t>(address);

		// MTP writes 32 bits at a time
		size_t offset = 0;
		while (offset < size) {
			uint32 word = 0;
			size_t remaining = size - offset;
			size_t chunk = (remaining < 4) ? remaining : 4;

			for (size_t i = 0; i < chunk; i++) {
				word |= static_cast<uint32>(src[offset + i]) << (i * 8);
			}
			// Pad with 0xFF if partial word
			for (size_t i = chunk; i < 4; i++) {
				word |= 0xFFu << (i * 8);
			}

			*reinterpret_cast<volatile uint32 *>(addr + offset) = word;
			WaitBusy();
			offset += 4;
		}

		Lock();
		return ResultStatus::ok;
	}

	ResultStatus Write(uint16 *address, uint16 data) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		auto status = Unlock(UnlockKey, 0);
		if (status != ResultStatus::ok) {
			return status;
		}

		// MTP requires 32-bit writes, read-modify-write the aligned word
		uintptr_t addr = reinterpret_cast<uintptr_t>(address);
		auto alignedAddr = addr & ~0x3u;
		uint32 word = *reinterpret_cast<volatile uint32 *>(alignedAddr);

		if (addr & 0x2) {
			word = (word & 0x0000FFFF) | (static_cast<uint32>(data) << 16);
		} else {
			word = (word & 0xFFFF0000) | data;
		}

		*reinterpret_cast<volatile uint32 *>(alignedAddr) = word;
		WaitBusy();

		Lock();
		return ResultStatus::ok;
	}

	ResultStatus PageErase(uint8 *address) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// MTP uses sector erase, map page to sector
		uintptr_t addr = reinterpret_cast<uintptr_t>(address);
		if (addr < MtpBase || addr >= MtpBase + MtpSize) {
			return ResultStatus::error;
		}
		uint32 sector = (addr - MtpBase) / SectorSize;
		return SectorErase(sector);
	}

	ResultStatus SectorErase(uint32 sectorNumber) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (sectorNumber >= SectorCount) {
			return ResultStatus::error;
		}

		auto status = Unlock(UnlockKey, 0);
		if (status != ResultStatus::ok) {
			return status;
		}

		// Erase sector by writing 0xFFFFFFFF to all words in the sector
		uint32 base = MtpBase + sectorNumber * SectorSize;
		for (uint32 i = 0; i < SectorSize; i += 4) {
			*reinterpret_cast<volatile uint32 *>(base + i) = 0xFFFFFFFF;
			WaitBusy();
		}

		Lock();
		return ResultStatus::ok;
	}

	ResultStatus MassErase() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		for (uint32 i = 0; i < SectorCount; i++) {
			auto status = SectorErase(i);
			if (status != ResultStatus::ok) {
				return status;
			}
		}
		return ResultStatus::ok;
	}

	ResultStatus GetStatus() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		uint32 sr = flashHandle->MTP_SR;
		// Bit 1: busy
		if (sr & 0x02) {
			return ResultStatus::busy;
		}
		return ResultStatus::ok;
	}

	ResultStatus ClearStatusFlags() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		flashHandle->MTP_CLR = 0xFFFFFFFF;
		return ResultStatus::ok;
	}

	// Option bytes - not supported on MTP
	Result<uint32> ReadOptionBytes() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}

	ResultStatus WriteOptionBytes(uint32 /*optionBytes*/) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}

	// Read protection
	bool IsReadProtected() const override {
		return false;
	}

	uint8 GetReadProtectionLevel() const override {
		return 0;
	}

	FlashProtectionLevel GetProtectionLevel() const override {
		return FlashProtectionLevel::Level0;
	}

	ResultStatus SetReadProtectionLevel(FlashProtectionLevel /*level*/) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}

	ResultStatus DisableReadProtection() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}

	ResultStatus UnlockOptionBytes() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}

	ResultStatus LockOptionBytes() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}

	bool IsOptionBytesLocked() const override {
		return true;
	}


protected:
	ResultStatus Initialization() override {
		auto status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		flashHandle->MTP_CR = GetCrClockValue();

		return AfterInitialization();
	}

private:
	static constexpr uint32 MtpTimeout = 1000; // ms

	bool WaitBusy() {
		uint32 tickStart = System::GetTick32();
		while (flashHandle->MTP_SR & 0x02) {
			if (Ticks::Exceeded(System::GetTick32(), tickStart, MtpTimeout)) {
				return false;
			}
		}
		return true;
	}

	uint32 GetCrClockValue() {
		// MTP_CR clock config: bits <1:0>
		// 0x01 = 16 MHz, 0x03 = 32 MHz
		if (inputBusClockHz >= 32000000) {
			return 0x03;
		}
		return 0x01;
	}
};
