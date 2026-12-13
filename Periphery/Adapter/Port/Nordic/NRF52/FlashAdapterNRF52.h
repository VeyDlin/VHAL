#pragma once
#include <Adapter/FlashAdapter.h>
#include <Adapter/Port/Nordic/NRF52/Helper/NvmcRegion.h>
#include <nrf52/nrf52_erratas.h>
#include <System/System.h>
#include <Utilities/Time/Ticks.h>
#include <cstddef>
#include <cstdint>
#include <span>

using AFlash = class FlashAdapterNRF52;


// Code flash of the nRF52840 through the NVMC: page erase, 32-bit word writes, and the read of the memory-mapped flash. The erase unit is
// the page (4 KB on the nRF52840, FICR CODEPAGESIZE), and the write unit is the word.
//
// The region. Parameters::startAddress and endAddress are the region the BSP gives. Every erase, write and read is checked against it
// before the NVMC is touched (NvmcRegion::IsInRegion), so an address below the region, across its start or end, or after it is refused
// with invalidParameter. SetParameters() refuses a region that is not whole pages or does not end inside the code flash. The UICR is
// never written: the port never sets the NVMC to erase or write UICR, and ERASEALL and ERASEUICR are not used.
//
// The sector map is the page map: sector n is the page at n * CODEPAGESIZE, and an address at or above CODESIZE pages has NoSector. The
// map reads FICR on each call, so InternalFlash can check its region before SetParameters(). The page count and size are the FICR values
// that nrfx reads (nrfx_nvmc.c lines 64 to 92).
//
// Waits. A word write waits up to wordTimeoutMs for the NVMC to accept it, and an erase waits for READY up to its erase timeout. The
// erase timeout of GetEraseTimeoutMs() is a GUARD, not a datasheet figure: the local sources give no page-erase time (nrfx_nvmc.c line 284
// names NVMC_PAGE_ERASE_DURATION_MS, and no header of the local nrfx defines it). The guard must be replaced with the Product Specification
// figure before the port is relied on for erases. The lead owns that value.
//
// The write rule. A word can be written again over bits that are 0 (the NVMC clears bits; it sets them only by an erase). ProgramOnce is
// false, so InternalFlash reports the clearBits rule.
//
// Errata. Errata 233 decides which NVMC flag a word write waits for: nrfx_nvmc.c line 188 uses the write-ready flag (READYNEXT) unless
// errata 233 holds, and then the ready flag (READY). The predicate is nrf52_erratas.h line 12047.
//
// SoftDevice. With a SoftDevice, flash writes and erases go through sd_flash_write and sd_flash_page_erase (the SoftDevice owns the NVMC
// while it runs). This port does not implement those paths; see the wiki page.
class FlashAdapterNRF52 : public FlashAdapter<NRF_NVMC_Type> {
public:
	// The write unit: one 32-bit word (nrfx_nvmc.c line 35, NVMC_BYTES_IN_WORD).
	static constexpr uint32 wordBytes = 4U;

	// The page size the port accepts. A chip whose FICR reports another size is refused, so the arithmetic of this class holds.
	static constexpr uint32 nvmcPageBytes = 4096U;

	// The erase guard of a page, in milliseconds. A guard, not a datasheet value; see the comment at the top of the class.
	static constexpr uint32 pageEraseGuardMs = 1000U;

	// The wait of one word write for the NVMC to accept it, and for the last word to finish. A word takes tens of microseconds.
	static constexpr uint32 wordTimeoutMs = 10U;

	// A word write can clear bits again, and an erase sets them. A once-only program is refused by InternalFlash.
	static constexpr bool ProgramOnce = false;


private:
	bool erasing = false;


public:
	FlashAdapterNRF52() : FlashAdapter(NRF_NVMC) {
	}


	~FlashAdapterNRF52() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// The NVMC has no keys: the unlock is the write enable of each operation, and the keys are not used.
	virtual ResultStatus Unlock(uint32, uint32) override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::ok;
	}


	// Returns the NVMC to read-only access.
	virtual ResultStatus Lock() override {
		flashHandle->CONFIG = NVMC_CONFIG_WEN_Ren;
		return ResultStatus::ok;
	}


	// Reads data.size() bytes from the flash. The range must lie in the region.
	virtual ResultStatus Read(const uint8 *address, std::span<uint8> data) override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		const uint32 start = static_cast<uint32>(reinterpret_cast<uintptr_t>(address));
		if(!NvmcRegion::IsInRegion(parameters.startAddress, parameters.endAddress, start, static_cast<uint32>(data.size()))) {
			return ResultStatus::invalidParameter;
		}

		for(size_t index = 0; index < data.size(); index++) {
			data[index] = address[index];
		}

		return ResultStatus::ok;
	}


	// Writes the words of data at address: both must be word aligned, and the size a whole number of words, all inside the region. The
	// NVMC is in write mode for the whole write, and each word waits for the NVMC to accept it (nrfx_nvmc.c lines 186 to 197).
	virtual ResultStatus WriteData(uint32 *address, const void *data, size_t size) override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		const uint32 start = static_cast<uint32>(reinterpret_cast<uintptr_t>(address));
		if((start % wordBytes) != 0U || (size % wordBytes) != 0U || size == 0U) {
			return ResultStatus::invalidParameter;
		}

		if(!NvmcRegion::IsInRegion(parameters.startAddress, parameters.endAddress, start, static_cast<uint32>(size))) {
			return ResultStatus::invalidParameter;
		}

		const uint8 *source = static_cast<const uint8 *>(data);
		flashHandle->CONFIG = NVMC_CONFIG_WEN_Wen;
		ResultStatus status = ResultStatus::ok;
		for(size_t offset = 0; offset < size && status == ResultStatus::ok; offset += wordBytes) {
			status = WaitForWriteReady();
			if(status != ResultStatus::ok) {
				break;
			}

			uint32 word = 0U;
			for(uint32 byte = 0; byte < wordBytes; byte++) {
				word |= static_cast<uint32>(source[offset + byte]) << (8U * byte);
			}

			const uint32 target = start + static_cast<uint32>(offset);
			*reinterpret_cast<volatile uint32 *>(static_cast<uintptr_t>(target)) = word;
			__DMB();
		}

		if(status == ResultStatus::ok) {
			status = WaitForReady(wordTimeoutMs);
		}

		flashHandle->CONFIG = NVMC_CONFIG_WEN_Ren;
		return status;
	}


	// A halfword write is not a unit of this flash.
	virtual ResultStatus Write(uint16 *, uint16) override {
		return ResultStatus::notSupported;
	}


	// Erases the page that holds address, and waits for it.
	virtual ResultStatus PageErase(uint8 *address) override {
		const uint32 sector = GetSectorNumber(static_cast<uint32>(reinterpret_cast<uintptr_t>(address)));
		if(sector == NoSector) {
			return ResultStatus::invalidParameter;
		}

		return SectorErase(sector);
	}


	// Erases the page of a sector and waits for it, up to pageEraseGuardMs.
	virtual ResultStatus SectorErase(uint32 sectorNumber) override {
		ResultStatus status = StartSectorErase(sectorNumber);
		if(status != ResultStatus::ok) {
			return status;
		}

		return WaitOperation(GetEraseTimeoutMs(sectorNumber));
	}


	// The chip erase is not used: ERASEALL would erase the UICR and the bootloader as well.
	virtual ResultStatus MassErase() override {
		return ResultStatus::notSupported;
	}


	// Sets the NVMC to erase and starts the page erase (nrfx_nvmc.c lines 208 to 224). The page must lie inside the region. Returns when the
	// erase is started; WaitOperation() ends it.
	virtual ResultStatus StartSectorErase(uint32 sectorNumber) override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		const uint32 pageBytes = PageBytes();
		if(static_cast<uint64>(sectorNumber) * static_cast<uint64>(pageBytes) >= FlashBytes()) {
			return ResultStatus::invalidParameter;
		}

		const uint32 pageStart = sectorNumber * pageBytes;
		if(!NvmcRegion::IsInRegion(parameters.startAddress, parameters.endAddress, pageStart, pageBytes)) {
			return ResultStatus::invalidParameter;
		}

		flashHandle->CONFIG = NVMC_CONFIG_WEN_Een;
		flashHandle->ERASEPAGE = pageStart;
		erasing = true;
		return ResultStatus::ok;
	}


	// Waits for the erase that StartSectorErase() started, up to timeoutMs. The NVMC is returned to read-only when the erase ends.
	virtual ResultStatus WaitOperation(uint32 timeoutMs) override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		ResultStatus status = WaitForReady(timeoutMs);
		if(status == ResultStatus::ok) {
			erasing = false;
			flashHandle->CONFIG = NVMC_CONFIG_WEN_Ren;
		}

		return status;
	}


	virtual bool IsOperationBusy() override {
		return flashHandle->READY == NVMC_READY_READY_Busy;
	}


	// The page of an address, counted from address 0. NoSector outside the code flash.
	virtual uint32 GetSectorNumber(uint32 address) const override {
		return NvmcRegion::PageOf(address, PageBytes(), FlashBytes());
	}


	virtual uint32 GetSectorStart(uint32 sectorNumber) const override {
		if(GetSectorSize(sectorNumber) == 0U) {
			return 0U;
		}

		return sectorNumber * PageBytes();
	}


	virtual uint32 GetSectorSize(uint32 sectorNumber) const override {
		if(static_cast<uint64>(sectorNumber) * static_cast<uint64>(PageBytes()) >= FlashBytes()) {
			return 0U;
		}

		return PageBytes();
	}


	// The guard of pageEraseGuardMs for a page of the flash, and zero for a sector outside it.
	virtual uint32 GetEraseTimeoutMs(uint32 sectorNumber) const override {
		return GetSectorSize(sectorNumber) == 0U ? 0U : pageEraseGuardMs;
	}


	// The word, the unit of the program.
	uint32 GetProgramUnitBytes() const {
		return wordBytes;
	}


	virtual ResultStatus GetStatus() override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		return flashHandle->READY == NVMC_READY_READY_Busy ? ResultStatus::busy : ResultStatus::ok;
	}


	// The NVMC has no error flags.
	virtual ResultStatus ClearStatusFlags() override {
		return ResultStatus::ok;
	}


	// The option bytes are the UICR of the nRF52840, which the port never reads or writes.
	virtual Result<uint32> ReadOptionBytes() override {
		return { ResultStatus::notSupported };
	}


	virtual ResultStatus WriteOptionBytes(uint32) override {
		return ResultStatus::notSupported;
	}


	// The read protection is APPROTECT in the UICR, which the port does not read. It reports no protection.
	virtual bool IsReadProtected() const override {
		return false;
	}


	virtual uint8 GetReadProtectionLevel() const override {
		return 0U;
	}


	virtual FlashProtectionLevel GetProtectionLevel() const override {
		return FlashProtectionLevel::Unknown;
	}


	virtual ResultStatus SetReadProtectionLevel(FlashProtectionLevel) override {
		return ResultStatus::notSupported;
	}


	virtual ResultStatus DisableReadProtection() override {
		return ResultStatus::notSupported;
	}


	virtual ResultStatus UnlockOptionBytes() override {
		return ResultStatus::notSupported;
	}


	virtual ResultStatus LockOptionBytes() override {
		return ResultStatus::notSupported;
	}


	virtual bool IsOptionBytesLocked() const override {
		return true;
	}


	// Sets the NVMC to read-only and turns the port off. The region is kept; the next SetParameters() sets it again.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		flashHandle->CONFIG = NVMC_CONFIG_WEN_Ren;
		erasing = false;
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	// Checks the region against FICR, then starts the port on it (the region is whole pages inside the code flash).
	virtual ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		if(PageBytes() != nvmcPageBytes) {
			return ResultStatus::notSupported;
		}

		if(!NvmcRegion::IsValidRegion(parameters.startAddress, parameters.endAddress, nvmcPageBytes, FlashBytes())) {
			return ResultStatus::invalidParameter;
		}

		flashHandle->CONFIG = NVMC_CONFIG_WEN_Ren;
		return AfterInitialization();
	}


private:
	// The page size and the count of the code flash, from FICR (nrfx_nvmc.c lines 64 to 92 read them the same way).
	static uint32 PageBytes() {
		return NRF_FICR->CODEPAGESIZE;
	}


	static uint64 FlashBytes() {
		return static_cast<uint64>(NRF_FICR->CODESIZE) * static_cast<uint64>(PageBytes());
	}


	// READYNEXT for a word write, or READY when errata 233 holds (nrfx_nvmc.c line 188).
	ResultStatus WaitForWriteReady() {
		if(nrf52_errata_233()) {
			return WaitForReady(wordTimeoutMs);
		}

		const uint32 startTick = System::GetTick32();
		while(flashHandle->READYNEXT == NVMC_READYNEXT_READYNEXT_Busy) {
			if(Ticks::Exceeded(System::GetTick32(), startTick, wordTimeoutMs)) {
				return ResultStatus::timeout;
			}
		}

		return ResultStatus::ok;
	}


	// Waits for READY up to timeoutMs. The NVMC is busy from an erase or a write until READY is set again.
	ResultStatus WaitForReady(uint32 timeoutMs) {
		const uint32 startTick = System::GetTick32();
		while(flashHandle->READY == NVMC_READY_READY_Busy) {
			if(Ticks::Exceeded(System::GetTick32(), startTick, timeoutMs)) {
				return ResultStatus::timeout;
			}
		}

		return ResultStatus::ok;
	}
};
