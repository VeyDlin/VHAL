#pragma once
#include <cstring>
#include <Adapter/FLASHAdapter.h>
#include <Utilities/Time/Ticks.h>


// STM32F4 FLASH adapter, register level (RM0383, STM32F411 sector map of Table 4).
//
// Layout: the sectors of the F411 main memory, 16 KB x4, 64 KB, then 128 KB x3. The sectors are not uniform, so the
// region of an InternalFlash must be whole sectors of one size. The sector count is 8, the F411 (512 KB).
//
// Programming: the program size (PSIZE) is x32, so a program writes 4-byte words. That needs VDD 2.7 to 3.6 V (DS10314
// Table 45); the erase times below are the x32 maxima of the same table. ProgramUnitBytes is the write unit.
// The part only clears bits on programming, so ProgramOnce is false (RewriteRule::clearBits).
//
// Erase: StartSectorErase() sets the erase going and returns. WaitOperation() ends it. SectorErase() does both, bounded by
// GetEraseTimeoutMs(). While an erase runs, every fetch from the flash stalls on the single-bank F411.


using AFLASH = class FLASHAdapterF4;

class FLASHAdapterF4: public FLASHAdapter<FLASH_TypeDef> {
public:
	// The write unit of a program at PSIZE x32, and whether a unit may be programmed again after its erase.
	static constexpr uint32 ProgramUnitBytes = 4;
	static constexpr bool ProgramOnce = false;


protected:
	static constexpr uint32 FLASH_KEY1 = 0x45670123UL;
	static constexpr uint32 FLASH_KEY2 = 0xCDEF89ABUL;

	// Option Bytes keys for STM32F4
	static constexpr uint32 OPT_KEY1 = 0x08192A3BUL;
	static constexpr uint32 OPT_KEY2 = 0x4C5D6E7FUL;

	// Program size for STM32F4
	static constexpr uint32 FLASH_PSIZE_BYTE = 0x00000000UL;
	static constexpr uint32 FLASH_PSIZE_HALF_WORD = 0x00000100UL;
	static constexpr uint32 FLASH_PSIZE_WORD = 0x00000200UL;
	static constexpr uint32 FLASH_PSIZE_DOUBLE_WORD = 0x00000300UL;

	// The sector map of the F411: the start of each sector, and the end of the last one.
	static constexpr uint32 SectorCount = 8;
	static constexpr uint32 SectorStarts[SectorCount + 1] = {
		0x08000000UL,
		0x08004000UL,
		0x08008000UL,
		0x0800C000UL,
		0x08010000UL,
		0x08020000UL,
		0x08040000UL,
		0x08060000UL,
		0x08080000UL
	};

	// The datasheet maxima of an erase at x32 (DS10314 Table 45): 16 KB 500 ms, 64 KB 1100 ms, 128 KB 2000 ms.
	static constexpr uint32 Erase16KbTimeoutMs = 500;
	static constexpr uint32 Erase64KbTimeoutMs = 1100;
	static constexpr uint32 Erase128KbTimeoutMs = 2000;
	// The longest erase of the family. A start waits this long for an earlier operation to end.
	static constexpr uint32 MaxEraseTimeoutMs = 2000;

public:
	FLASHAdapterF4() : FLASHAdapter(FLASH) { }
	FLASHAdapterF4(FLASH_TypeDef *flash) : FLASHAdapter(flash) { }

	virtual ResultStatus Unlock(uint32 key1 = FLASH_KEY1, uint32 key2 = FLASH_KEY2) override {
		if (IsLocked()) {
			flashHandle->KEYR = key1;
			flashHandle->KEYR = key2;
			if (IsLocked()) {
				return ResultStatus::error;
			}
		}
		return ResultStatus::ok;
	}

	virtual ResultStatus Lock() override {
		flashHandle->CR |= FLASH_CR_LOCK;
		return ResultStatus::ok;
	}

	// Reads data.size() bytes. The range must lie inside the region of the parameters. The F4 flash has no ECC reporting here.
	virtual ResultStatus Read(const uint8 *address, std::span<uint8> data) override {
		if (!IsFlashArea(reinterpret_cast<uintptr_t>(address), data.size())) {
			return ResultStatus::invalidParameter;
		}

		std::memcpy(data.data(), address, data.size());
		return ResultStatus::ok;
	}

	virtual ResultStatus Write(uint16 *address, uint16 data) override {
		if (!IsFlashArea(reinterpret_cast<uintptr_t>(address), sizeof(*address))) {
			return ResultStatus::error;
		}

		if (IsLocked()) {
			return ResultStatus::error;
		}

		while (IsBusy());

		ClearStatusFlags();
		flashHandle->CR &= ~(FLASH_CR_PSIZE);
		flashHandle->CR |= FLASH_PSIZE_HALF_WORD;
		flashHandle->CR |= FLASH_CR_PG;
		*address = data;

		while (IsBusy());
		flashHandle->CR &= ~FLASH_CR_PG;

		return GetStatus();
	}

	virtual ResultStatus WriteData(uint32 *address, const void *data, size_t size) override {
		if (!IsFlashArea(reinterpret_cast<uintptr_t>(address), size)) {
			return ResultStatus::error;
		}

		if (IsLocked()) {
			return ResultStatus::error;
		}

		// Never read past 'size' bytes of the source: full words are copied with memcpy,
		// a trailing partial word is padded with 0xFF (erased flash state)
		const uint8 *src = static_cast<const uint8*>(data);
		uint32 *dst = address;
		size_t fullWordCount = size / 4;
		size_t tailSize = size % 4;

		for (size_t i = 0; i < fullWordCount; i++) {
			uint32 word = 0;
			std::memcpy(&word, src, sizeof(word));
			if (ProgramWord(dst, word) != ResultStatus::ok) {
				return ResultStatus::error;
			}
			dst++;
			src += sizeof(word);
		}

		if (tailSize != 0) {
			uint8 tailBytes[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
			std::memcpy(tailBytes, src, tailSize);
			uint32 word = 0;
			std::memcpy(&word, tailBytes, sizeof(word));
			if (ProgramWord(dst, word) != ResultStatus::ok) {
				return ResultStatus::error;
			}
		}

		return ResultStatus::ok;
	}

	virtual ResultStatus PageErase(uint8 *address) override {
		return SectorErase(GetSectorNumber(static_cast<uint32>(reinterpret_cast<uintptr_t>(address))));
	}

	// Erases one sector and waits for it, bounded by the datasheet maximum of the sector.
	virtual ResultStatus SectorErase(uint32 sectorNumber) override {
		ResultStatus status = StartSectorErase(sectorNumber);
		if (status != ResultStatus::ok) {
			return status;
		}

		return WaitOperation(GetEraseTimeoutMs(sectorNumber));
	}

	// Sets the erase of one sector going and returns once the flash accepts it. invalidParameter for a sector the map does not
	// hold. A previous operation that is still running is waited for, up to MaxEraseTimeoutMs.
	virtual ResultStatus StartSectorErase(uint32 sectorNumber) override {
		if (sectorNumber >= SectorCount) {
			return ResultStatus::invalidParameter;
		}

		if (IsLocked()) {
			return ResultStatus::error;
		}

		if (!WaitNotBusy(MaxEraseTimeoutMs)) {
			return ResultStatus::timeout;
		}

		ClearStatusFlags();
		flashHandle->CR &= ~(FLASH_CR_PSIZE | FLASH_CR_SNB);
		flashHandle->CR |= FLASH_PSIZE_WORD;
		flashHandle->CR |= FLASH_CR_SER | (sectorNumber << FLASH_CR_SNB_Pos);
		flashHandle->CR |= FLASH_CR_STRT;

		return ResultStatus::ok;
	}

	// Waits up to timeoutMs for the erase or program that StartSectorErase started. ok when it ends and the status is clean.
	virtual ResultStatus WaitOperation(uint32 timeoutMs) override {
		if (!WaitNotBusy(timeoutMs)) {
			return ResultStatus::timeout;
		}

		flashHandle->CR &= ~(FLASH_CR_SER | FLASH_CR_MER);
		return GetStatus();
	}

	virtual bool IsOperationBusy() override {
		return IsBusy();
	}

	virtual uint32 GetSectorNumber(uint32 address) const override {
		for (uint32 sector = 0; sector < SectorCount; sector++) {
			if (address >= SectorStarts[sector] && address < SectorStarts[sector + 1]) {
				return sector;
			}
		}

		return NoSector;
	}

	virtual uint32 GetSectorStart(uint32 sectorNumber) const override {
		return sectorNumber < SectorCount ? SectorStarts[sectorNumber] : 0;
	}

	virtual uint32 GetSectorSize(uint32 sectorNumber) const override {
		return sectorNumber < SectorCount ? SectorStarts[sectorNumber + 1] - SectorStarts[sectorNumber] : 0;
	}

	virtual uint32 GetEraseTimeoutMs(uint32 sectorNumber) const override {
		switch (GetSectorSize(sectorNumber)) {
			case 16UL * 1024UL:
				return Erase16KbTimeoutMs;

			case 64UL * 1024UL:
				return Erase64KbTimeoutMs;

			case 128UL * 1024UL:
				return Erase128KbTimeoutMs;

			default:
				return 0;
		}
	}

	virtual ResultStatus MassErase() override {
		if (IsLocked()) {
			return ResultStatus::error;
		}

		while (IsBusy());

		ClearStatusFlags();
		flashHandle->CR &= ~FLASH_CR_PSIZE;
		flashHandle->CR |= FLASH_CR_MER | FLASH_PSIZE_WORD;
		flashHandle->CR |= FLASH_CR_STRT;

		while (IsBusy());
		flashHandle->CR &= ~FLASH_CR_MER;

		return GetStatus();
	}

	virtual ResultStatus GetStatus() override {
		uint32 sr = READ_REG(flashHandle->SR);
		if (sr & (FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR)) {
			return ResultStatus::error;
		}
		return ResultStatus::ok;
	}

	virtual ResultStatus ClearStatusFlags() override {
		SET_BIT(flashHandle->SR, FLASH_SR_EOP | FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR);
		return ResultStatus::ok;
	}

	virtual Result<uint32> ReadOptionBytes() override {
		// Option Bytes can be read directly from OPTCR register
		// Values are already available in FLASH->OPTCR
		return static_cast<uint32>(flashHandle->OPTCR);
	}

	virtual ResultStatus WriteOptionBytes(uint32 optionBytes) override {
		// Unlock Option Bytes
		ResultStatus status = UnlockOptionBytes();
		if (status != ResultStatus::ok) {
			return status;
		}

		// Write new option bytes value
		flashHandle->OPTCR = optionBytes;

		// Start programming
		flashHandle->OPTCR |= FLASH_OPTCR_OPTSTRT;

		// Wait for completion
		while (IsBusy());

		// Lock Option Bytes
		LockOptionBytes();

		return GetStatus();
	}


	virtual bool IsReadProtected() const override {
		uint8 rdpLevel = GetReadProtectionLevel();
		return rdpLevel != 0xAA;  // Level 0 = no protection
	}

	virtual uint8 GetReadProtectionLevel() const override {
		// RDP level is located in bits 8-15 of OPTCR register
		return (flashHandle->OPTCR >> 8) & 0xFF;
	}

	virtual FlashProtectionLevel GetProtectionLevel() const override {
		uint8 rdpLevel = GetReadProtectionLevel();

		// STM32F4 specific RDP level interpretation
		if (rdpLevel == 0xAA) {
			return FlashProtectionLevel::Level0;
		} else if (rdpLevel == 0xCC) {
			return FlashProtectionLevel::Level2;
		} else {
			// For STM32F4: any other value means Level 1
			return FlashProtectionLevel::Level1;
		}
	}

	virtual ResultStatus SetReadProtectionLevel(FlashProtectionLevel level) override {
		uint8 rdpValue;

		// Convert abstract level to STM32F4 specific values
		switch (level) {
			case FlashProtectionLevel::Level0:
				rdpValue = 0xAA;
				break;
			case FlashProtectionLevel::Level1:
				rdpValue = 0x55;  // Any value except 0xAA and 0xCC
				break;
			case FlashProtectionLevel::Level2:
				rdpValue = 0xCC;
				break;
			default:
				return ResultStatus::invalidParameter;
		}

		// Unlock Option Bytes
		ResultStatus status = UnlockOptionBytes();
		if (status != ResultStatus::ok) {
			return status;
		}

		// Set new RDP level
		uint32 optcr = flashHandle->OPTCR;
		optcr &= ~(0xFF << 8);     // Clear RDP bits
		optcr |= (rdpValue << 8);  // Set new level
		flashHandle->OPTCR = optcr;

		// Start programming
		flashHandle->OPTCR |= FLASH_OPTCR_OPTSTRT;

		// Wait for completion
		while (IsBusy());

		// Lock Option Bytes
		LockOptionBytes();

		return GetStatus();
	}

	virtual ResultStatus DisableReadProtection() override {
		// Remove RDP (set Level 0)
		return SetReadProtectionLevel(FlashProtectionLevel::Level0);
	}

	// Additional convenience methods for RDP level checking
	bool IsRDPLevel0() const {
		return GetReadProtectionLevel() == 0xAA;
	}

	bool IsRDPLevel1() const {
		uint8 level = GetReadProtectionLevel();
		return level != 0xAA && level != 0xCC;
	}

	bool IsRDPLevel2() const {
		return GetReadProtectionLevel() == 0xCC;
	}

	// Option Bytes methods (public implementation)
	virtual ResultStatus UnlockOptionBytes() override {
		if (IsOptionBytesLocked()) {
			flashHandle->OPTKEYR = OPT_KEY1;
			flashHandle->OPTKEYR = OPT_KEY2;
			if (IsOptionBytesLocked()) {
				return ResultStatus::error;
			}
		}
		return ResultStatus::ok;
	}

	virtual ResultStatus LockOptionBytes() override {
		flashHandle->OPTCR |= FLASH_OPTCR_OPTLOCK;
		return ResultStatus::ok;
	}

	virtual bool IsOptionBytesLocked() const override {
		return (flashHandle->OPTCR & FLASH_OPTCR_OPTLOCK) != 0;
	}

protected:
	virtual ResultStatus Initialization() override {
		auto status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		return AfterInitialization();
	}

	// The region is compared in 64 bits so that address + size cannot wrap.
	bool IsFlashArea(uint64 address, uint64 size) const {
		return address >= parameters.startAddress && address + size <= parameters.endAddress;
	}

	bool IsLocked(void) const {
		return (flashHandle->CR & FLASH_CR_LOCK) != 0;
	}

	bool IsBusy(void) const {
		return (flashHandle->SR & FLASH_SR_BSY) != 0;
	}

	// Waits until the flash is not busy, up to timeoutMs. False when it is still busy at the end.
	bool WaitNotBusy(uint32 timeoutMs) const {
		uint32 startMs = static_cast<uint32>(System::GetMs());
		while (IsBusy()) {
			if (Ticks::Exceeded(static_cast<uint32>(System::GetMs()), startMs, timeoutMs)) {
				return false;
			}
		}
		return true;
	}

private:
	// Programs one 32-bit word at 'address' using the STM32F4 word program sequence
	ResultStatus ProgramWord(uint32 *address, uint32 word) {
		while (IsBusy()) {
		}
		ClearStatusFlags();
		flashHandle->CR &= ~(FLASH_CR_PSIZE);
		flashHandle->CR |= FLASH_PSIZE_WORD;
		flashHandle->CR |= FLASH_CR_PG;
		*address = word;
		while (IsBusy()) {
		}
		flashHandle->CR &= ~FLASH_CR_PG;
		return GetStatus();
	}
};
