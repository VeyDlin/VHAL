#pragma once
#include <cstring>
#include <Adapter/FLASHAdapter.h>
#include <Utilities/Time/Ticks.h>


// STM32F4 FLASH adapter, register level (RM0383, STM32F411 sector map of Table 4).
//
// Layout: the sectors of the F411 main memory, 16 KB x4, 64 KB, then 128 KB x3. The sectors are not uniform, so the
// region of an InternalFlash must be whole sectors of one size. The sector count is 8, the F411 (512 KB).
//
// Programming: the program size (PSIZE) follows the VDD supply in the parameters (RM0383 section 3.5.2, Table 6, without the
// external VPP): 2.7 to 3.6 V is x32 (4-byte words), 2.1 to 2.7 V is x16, 1.7 to 2.1 V is x8. A supply outside that range, or
// none given, refuses SetParameters, and the erase, program and mass erase refuse until the parallelism is set. The erase
// maxima (DS10314 Table 45, tERASE) depend on the PSIZE, so GetEraseTimeoutMs() follows it too. The part only clears bits on
// programming, so ProgramOnce is false (RewriteRule::clearBits).
//
// Erase: StartSectorErase() sets the erase going and returns. WaitOperation() ends it. SectorErase() does both, bounded by
// GetEraseTimeoutMs(). While an erase runs, every fetch from the flash stalls on the single-bank F411.


using AFLASH = class FLASHAdapterF4;

class FLASHAdapterF4: public FLASHAdapter<FLASH_TypeDef> {
public:
	// Whether a unit may be programmed again after its erase. The write unit follows the PSIZE, see GetProgramUnitBytes().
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

	// The datasheet maxima of a sector erase (DS10314 Table 45, tERASE), by PSIZE. Rows are x8, x16 and x32; columns are the
	// 16 KB, 64 KB and 128 KB sectors. The erase takes longer at a lower parallelism, so the bound follows the PSIZE in use.
	static constexpr uint32 EraseMaxMs[3][3] = {
		{ 2400, 4000, 16000 },
		{ 600, 1400, 2600 },
		{ 500, 1100, 2000 }
	};

	// The datasheet maximum of one word program (DS10314 Table 45, tprog): 100 us at x16 and x32, 800 us at x8. Rounded up to a
	// whole millisecond, which is a tick of margin over the longest of them.
	static constexpr uint32 ProgramTimeoutMs = 2;

	// The datasheet maximum of a mass erase (DS10314 Table 45, tME), by PSIZE: x16 11 s, x32 8 s. The x8 row is not in the text of the
	// datasheet this was checked against, so the largest bound of the table (x8, 16 s) is used there. Rows are x8, x16 and x32.
	static constexpr uint32 MassEraseMaxMs[3] = { 16000, 11000, 8000 };

	// The bound of the option-byte programming. DS10314 gives no option-byte programming time in the text checked, so the largest
	// bound of the table (a 128 KB sector erase at x8, 16 s) is used. Both are upper limits; a busy part returns timeout at them.
	static constexpr uint32 OptionByteMaxMs = 16000;

public:
	FLASHAdapterF4() : FLASHAdapter(FLASH) { }
	FLASHAdapterF4(FLASH_TypeDef *flash) : FLASHAdapter(flash) { }

	~FLASHAdapterF4() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}

	// The program parallelism of a supply, from RM0383 section 3.5.2 Table 6 (without the external VPP): 2700 to 3600 mV is x32
	// (PSIZE 10, 4-byte unit), 2100 to 2699 mV is x16 (PSIZE 01, 2-byte unit), 1700 to 2099 mV is x8 (PSIZE 00, 1-byte unit).
	// False for a supply outside 1700 to 3600 mV. A pure function, so the ranges are tested without a part.
	static bool ParallelismForSupply(uint32 supplyMv, uint32 &psizeBits, uint32 &unitBytes, uint32 &row) {
		if (supplyMv >= 2700 && supplyMv <= 3600) {
			psizeBits = FLASH_PSIZE_WORD;
			unitBytes = 4;
			row = 2;
			return true;
		}

		if (supplyMv >= 2100 && supplyMv < 2700) {
			psizeBits = FLASH_PSIZE_HALF_WORD;
			unitBytes = 2;
			row = 1;
			return true;
		}

		if (supplyMv >= 1700 && supplyMv < 2100) {
			psizeBits = FLASH_PSIZE_BYTE;
			unitBytes = 1;
			row = 0;
			return true;
		}

		return false;
	}

	virtual ResultStatus Unlock(uint32 key1 = FLASH_KEY1, uint32 key2 = FLASH_KEY2) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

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
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		flashHandle->CR |= FLASH_CR_LOCK;
		return ResultStatus::ok;
	}

	// Reads data.size() bytes. The range must lie inside the region of the parameters. The F4 flash has no ECC reporting here.
	virtual ResultStatus Read(const uint8 *address, std::span<uint8> data) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsFlashArea(reinterpret_cast<uintptr_t>(address), data.size())) {
			return ResultStatus::invalidParameter;
		}

		std::memcpy(data.data(), address, data.size());
		return ResultStatus::ok;
	}

	// A halfword write sets PSIZE x16. It needs a unit of 2 bytes or more: at x8 (1700 to 2099 mV, RM0383 Table 6) the part allows no
	// x16 program, so it is refused. The write is bounded by ProgramTimeoutMs.
	virtual ResultStatus Write(uint16 *address, uint16 data) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!parallelismSet || programUnit < 2) {
			return ResultStatus::invalidParameter;
		}

		if (!IsFlashArea(reinterpret_cast<uintptr_t>(address), sizeof(*address))) {
			return ResultStatus::error;
		}

		if (IsLocked()) {
			return ResultStatus::error;
		}

		if (!WaitNotBusy(ProgramTimeoutMs)) {
			return ResultStatus::timeout;
		}

		ClearStatusFlags();
		flashHandle->CR &= ~(FLASH_CR_PSIZE);
		flashHandle->CR |= FLASH_PSIZE_HALF_WORD;
		flashHandle->CR |= FLASH_CR_PG;
		*address = data;

		bool done = WaitNotBusy(ProgramTimeoutMs);
		flashHandle->CR &= ~FLASH_CR_PG;
		if (!done) {
			return ResultStatus::timeout;
		}

		return GetStatus();
	}

	// Programs size bytes at address, one write unit (1, 2 or 4 bytes, by the PSIZE) at a time. A unit that is only partly in 'data'
	// is padded with 0xFF (erased flash state), and the source is never read past 'size'.
	virtual ResultStatus WriteData(uint32 *address, const void *data, size_t size) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!parallelismSet) {
			return ResultStatus::invalidParameter;
		}

		if (!IsFlashArea(reinterpret_cast<uintptr_t>(address), size)) {
			return ResultStatus::error;
		}

		if (IsLocked()) {
			return ResultStatus::error;
		}

		uintptr_t base = reinterpret_cast<uintptr_t>(address);
		if (base % programUnit != 0) {
			return ResultStatus::invalidParameter;
		}

		const uint8 *src = static_cast<const uint8*>(data);

		for (size_t offset = 0; offset < size; offset += programUnit) {
			uint8 unitBytes[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
			size_t chunk = size - offset < programUnit ? size - offset : programUnit;
			std::memcpy(unitBytes, src + offset, chunk);

			if (ProgramUnit(base + offset, unitBytes) != ResultStatus::ok) {
				return ResultStatus::error;
			}
		}

		return ResultStatus::ok;
	}

	virtual ResultStatus PageErase(uint8 *address) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return SectorErase(GetSectorNumber(static_cast<uint32>(reinterpret_cast<uintptr_t>(address))));
	}

	// Erases one sector and waits for it, bounded by the datasheet maximum of the sector.
	virtual ResultStatus SectorErase(uint32 sectorNumber) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		ResultStatus status = StartSectorErase(sectorNumber);
		if (status != ResultStatus::ok) {
			return status;
		}

		return WaitOperation(GetEraseTimeoutMs(sectorNumber));
	}

	// Sets the erase of one sector going and returns once the flash accepts it. invalidParameter for a sector the map does not
	// hold. A previous operation that is still running is waited for, up to MaxEraseTimeoutMs.
	virtual ResultStatus StartSectorErase(uint32 sectorNumber) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (sectorNumber >= SectorCount || !parallelismSet) {
			return ResultStatus::invalidParameter;
		}

		if (IsLocked()) {
			return ResultStatus::error;
		}

		if (!WaitNotBusy(EraseMaxMs[parallelismRow][2])) {
			return ResultStatus::timeout;
		}

		ClearStatusFlags();
		flashHandle->CR &= ~(FLASH_CR_PSIZE | FLASH_CR_SNB);
		flashHandle->CR |= programSizeBits;
		flashHandle->CR |= FLASH_CR_SER | (sectorNumber << FLASH_CR_SNB_Pos);
		flashHandle->CR |= FLASH_CR_STRT;

		return ResultStatus::ok;
	}

	// Waits up to timeoutMs for the erase or program that StartSectorErase started. ok when it ends and the status is clean.
	virtual ResultStatus WaitOperation(uint32 timeoutMs) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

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

	// The datasheet maximum of the erase of one sector at the PSIZE in use. 0 for a sector the map does not hold, or before the
	// parallelism is given.
	virtual uint32 GetEraseTimeoutMs(uint32 sectorNumber) const override {
		if (!parallelismSet) {
			return 0;
		}

		switch (GetSectorSize(sectorNumber)) {
			case 16UL * 1024UL:
				return EraseMaxMs[parallelismRow][0];

			case 64UL * 1024UL:
				return EraseMaxMs[parallelismRow][1];

			case 128UL * 1024UL:
				return EraseMaxMs[parallelismRow][2];

			default:
				return 0;
		}
	}

	// The write unit of a program at the PSIZE in use: 4, 2 or 1 bytes. 0 before the parallelism is given.
	uint32 GetProgramUnitBytes() const {
		return parallelismSet ? programUnit : 0;
	}

	// True when a whole sector lies below the address: the code of the image that ends at 'address' does not reach the sector.
	bool EndsBelowSector(uint32 address, uint32 sectorNumber) const {
		return sectorNumber < SectorCount && address <= SectorStarts[sectorNumber];
	}

	// Gives the supply, and so the program parallelism, the port programs and erases at. A supply outside 1700 to 3600 mV, or none
	// (0), refuses the parameters with invalidParameter and changes nothing.
	virtual ResultStatus SetParameters(const Parameters &params) override {
		uint32 psizeBits = 0;
		uint32 unit = 0;
		uint32 row = 0;
		if (!ParallelismForSupply(params.supplyMv, psizeBits, unit, row)) {
			return ResultStatus::invalidParameter;
		}

		programSizeBits = psizeBits;
		programUnit = unit;
		parallelismRow = row;
		parallelismSet = true;

		return FLASHAdapter::SetParameters(params);
	}

	virtual ResultStatus MassErase() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (IsLocked() || !parallelismSet) {
			return ResultStatus::error;
		}

		if (!WaitNotBusy(MassEraseMaxMs[parallelismRow])) {
			return ResultStatus::timeout;
		}

		ClearStatusFlags();
		flashHandle->CR &= ~FLASH_CR_PSIZE;
		flashHandle->CR |= FLASH_CR_MER | programSizeBits;
		flashHandle->CR |= FLASH_CR_STRT;

		bool done = WaitNotBusy(MassEraseMaxMs[parallelismRow]);
		flashHandle->CR &= ~FLASH_CR_MER;
		if (!done) {
			return ResultStatus::timeout;
		}

		return GetStatus();
	}

	virtual ResultStatus GetStatus() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		uint32 sr = READ_REG(flashHandle->SR);
		if (sr & (FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR)) {
			return ResultStatus::error;
		}
		return ResultStatus::ok;
	}

	virtual ResultStatus ClearStatusFlags() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		SET_BIT(flashHandle->SR, FLASH_SR_EOP | FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR);
		return ResultStatus::ok;
	}

	virtual Result<uint32> ReadOptionBytes() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// Option Bytes can be read directly from OPTCR register
		// Values are already available in FLASH->OPTCR
		return static_cast<uint32>(flashHandle->OPTCR);
	}

	virtual ResultStatus WriteOptionBytes(uint32 optionBytes) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// Unlock Option Bytes
		ResultStatus status = UnlockOptionBytes();
		if (status != ResultStatus::ok) {
			return status;
		}

		// Write new option bytes value
		flashHandle->OPTCR = optionBytes;

		// Start programming
		flashHandle->OPTCR |= FLASH_OPTCR_OPTSTRT;

		// Wait for completion, bounded by OptionByteMaxMs. The option bytes are locked again either way.
		bool done = WaitNotBusy(OptionByteMaxMs);

		// Lock Option Bytes
		LockOptionBytes();

		if (!done) {
			return ResultStatus::timeout;
		}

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
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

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

		// Wait for completion, bounded by OptionByteMaxMs. The option bytes are locked again either way.
		bool done = WaitNotBusy(OptionByteMaxMs);

		// Lock Option Bytes
		LockOptionBytes();

		if (!done) {
			return ResultStatus::timeout;
		}

		return GetStatus();
	}

	virtual ResultStatus DisableReadProtection() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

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
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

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
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		flashHandle->OPTCR |= FLASH_OPTCR_OPTLOCK;
		return ResultStatus::ok;
	}

	virtual bool IsOptionBytesLocked() const override {
		return (flashHandle->OPTCR & FLASH_OPTCR_OPTLOCK) != 0;
	}

	// Ends the erase or program that is running, clears the interrupt enables of the control register and locks it. The wait
	// states and the caches in ACR are left as they are, because the code that runs from the flash depends on them. The
	// parallelism is forgotten, as in a fresh adapter, so SetParameters() sets it again; the parameters stay. A busy flash that
	// does not end within the longest erase returns timeout and changes nothing.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!WaitNotBusy(EraseMaxMs[parallelismRow][2])) {
			return ResultStatus::timeout;
		}

		flashHandle->CR &= ~(FLASH_CR_EOPIE | FLASH_CR_ERRIE);
		flashHandle->CR |= FLASH_CR_LOCK;

		programSizeBits = 0;
		programUnit = 0;
		parallelismRow = 0;
		parallelismSet = false;

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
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
	// Programs one write unit at 'address' from 'bytes', at the PSIZE in use, and waits at most ProgramTimeoutMs for it.
	ResultStatus ProgramUnit(uintptr_t address, const uint8 *bytes) {
		if (!WaitNotBusy(ProgramTimeoutMs)) {
			return ResultStatus::timeout;
		}

		ClearStatusFlags();
		flashHandle->CR &= ~FLASH_CR_PSIZE;
		flashHandle->CR |= programSizeBits;
		flashHandle->CR |= FLASH_CR_PG;

		if (programUnit == 1) {
			*reinterpret_cast<volatile uint8 *>(address) = bytes[0];
		} else if (programUnit == 2) {
			uint16 half = 0;
			std::memcpy(&half, bytes, sizeof(half));
			*reinterpret_cast<volatile uint16 *>(address) = half;
		} else {
			uint32 word = 0;
			std::memcpy(&word, bytes, sizeof(word));
			*reinterpret_cast<volatile uint32 *>(address) = word;
		}

		bool done = WaitNotBusy(ProgramTimeoutMs);
		flashHandle->CR &= ~FLASH_CR_PG;
		if (!done) {
			return ResultStatus::timeout;
		}

		return GetStatus();
	}

	// The parallelism of the supply given in the parameters. Set by SetParameters(), and read by every program and erase.
	uint32 programSizeBits = 0;
	uint32 programUnit = 0;
	uint32 parallelismRow = 0;
	bool parallelismSet = false;
};
