#pragma once
#include <cstring>
#include <Adapter/FLASHAdapter.h>
#include <Utilities/Time/Ticks.h>


// STM32G0 FLASH adapter, register level (RM0444).
//
// Layout: 2 KB pages, page n is the n-th page counted from FLASH_BASE. G071 and the other single-bank G0 parts have
// one bank. G0B0, G0B1 and G0C1 can run dual-bank: OPTR.DUAL_BANK=1 gives two equal banks, each half of the device
// flash, FLASH_CR.BKER picks the bank and PNB the page inside it; DUAL_BANK=0 gives one bank of every page, addressed
// by PNB alone. The "sector" of the FLASHAdapter interface is a page on this family.
//
// Programming is 64-bit double word only. WriteData() needs an 8-byte aligned address and a size that is a multiple of
// 8, so every double word is programmed exactly once and nothing outside the given size is written. Write() (16-bit)
// is not supported by the hardware.
//
// BSP must:
//  - Clock: nothing to enable. The flash interface sits on the AHB bus and has no RCC enable bit. The adapter never
//    configures the clock tree.
//  - Wait states: set FLASH->ACR.LATENCY for the SYSCLK the BSP configures (RM0444 flash wait-state table). The
//    adapter does not touch LATENCY.
//  - IRQ: none. Erase and program are polled, so the FLASH vector is not used and the adapter has no IrqHandler().
//  - Code location: while a bank is erased or programmed, the CPU cannot fetch from it. Code that calls PageErase(),
//    MassErase() or WriteData() must run from RAM, or from the other bank on dual-bank parts.
//  - Option bytes: a written value takes effect at the next option reload. LaunchOptionBytes() forces the reload,
//    which resets the MCU.
//  - Caches: each erase and program disables the instruction cache, resets it afterwards and restores the previous
//    enable state. The family has no data cache.
//  - Time base: System::GetMs() must run, it bounds every busy wait.


using AFLASH = class FLASHAdapterG0;


class FLASHAdapterG0: public FLASHAdapter<FLASH_TypeDef> {
public:
	// The write unit of a program is a double word, and a unit is programmed once after its erase (the all-zero value is the
	// one exception, RM0444 PROGERR).
	static constexpr uint32 ProgramUnitBytes = 8;
	static constexpr bool ProgramOnce = true;

	// The write unit of a program, as InternalFlash reads it. Fixed on this part.
	uint32 GetProgramUnitBytes() const {
		return ProgramUnitBytes;
	}


private:
	static constexpr uint32 FlashKey1 = 0x45670123UL;
	static constexpr uint32 FlashKey2 = 0xCDEF89ABUL;
	static constexpr uint32 OptionKey1 = 0x08192A3BUL;
	static constexpr uint32 OptionKey2 = 0x4C5D6E7FUL;
	static constexpr uint32 PageSize = 2048;
	static constexpr size_t WriteGranule = 8;
	static constexpr uint8 RdpLevel0 = 0xAA;
	static constexpr uint8 RdpLevel1 = 0x55;
	static constexpr uint8 RdpLevel2 = 0xCC;
	// The datasheet maximum of one 64-bit program (DS12232 Table 44, tprog: 125 us), rounded up to a whole millisecond.
	static constexpr uint32 ProgramTimeoutMs = 2;
	// The datasheet maximum of a 2 KB page erase (DS12232 Table 44, tERASE: 40.0 ms).
	static constexpr uint32 PageEraseTimeoutMs = 40;
	static constexpr uint32 MassEraseTimeoutMs = 1000;
	static constexpr uint32 OptionTimeoutMs = 1000;
	// G0 has one busy flag per bank (BSY1, BSY2 on dual-bank parts) plus CFGBSY for option and configuration writes.
#if defined(FLASH_SR_BSY2)
	static constexpr uint32 BusyMask = FLASH_SR_BSY1 | FLASH_SR_BSY2 | FLASH_SR_CFGBSY;
#else
	static constexpr uint32 BusyMask = FLASH_SR_BSY1 | FLASH_SR_CFGBSY;
#endif
	// RDERR (read-out protection error) is missing on the smallest G0 parts (G030, G050, G070, G0B0).
#if defined(FLASH_SR_RDERR)
	static constexpr uint32 ReadErrorMask = FLASH_SR_RDERR;
#else
	static constexpr uint32 ReadErrorMask = 0;
#endif
	static constexpr uint32 ErrorMask = FLASH_SR_OPERR | FLASH_SR_PROGERR | FLASH_SR_WRPERR | FLASH_SR_PGAERR |
	                                    FLASH_SR_SIZERR | FLASH_SR_PGSERR | FLASH_SR_MISERR | FLASH_SR_FASTERR |
	                                    ReadErrorMask | FLASH_SR_OPTVERR;
	static constexpr uint32 ClearMask = ErrorMask | FLASH_SR_EOP;
	static constexpr uint32 CacheEnableMask = FLASH_ACR_ICEN;
	static constexpr uint32 CacheResetMask = FLASH_ACR_ICRST;

	// The erase started by StartSectorErase() and the cache state to restore when it ends.
	bool eraseInFlight = false;
	uint32 cachesBeforeErase = 0;

	// Set by HandleNmi() when the flash reports a double ECC error. Only the NMI writes it; Read() clears it and checks it.
	static inline volatile bool eccFailed = false;
	static inline volatile uint32 eccAddress = 0;

	// FLASH_ECCR (RM0444 section 3.7.6): ECCD (bit 31) reports a double error and ECCC (bit 30) a corrected one, both cleared by
	// writing 1. ADDR_ECC[15:0] (bits 15:0) is the failing double-word offset.
	static constexpr uint32 EccDoubleErrorMask = 1UL << 31;
	static constexpr uint32 EccCorrectionMask = 1UL << 30;
	static constexpr uint32 EccAddressMask = 0x0000FFFFUL;
#if defined(FLASH_CR_BKER)
	static constexpr uint32 BankSelectMask = FLASH_CR_BKER;
	// Dual-bank parts use 8 PNB bits in single-bank mode (256 pages); the CMSIS mask only covers the dual-bank width.
	static constexpr uint32 PageNumberMask = 0xFFUL << FLASH_CR_PNB_Pos;
#else
	static constexpr uint32 BankSelectMask = 0;
	static constexpr uint32 PageNumberMask = FLASH_CR_PNB_Msk;
#endif


public:
	FLASHAdapterG0() : FLASHAdapter(FLASH) { }
	FLASHAdapterG0(FLASH_TypeDef *flash) : FLASHAdapter(flash) { }


	~FLASHAdapterG0() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// The defaults are the RM0444 keys. The bootloader calls Unlock() without arguments through the AFLASH alias.
	virtual ResultStatus Unlock(uint32 key1 = FlashKey1, uint32 key2 = FlashKey2) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsLocked()) {
			return ResultStatus::ok;
		}

		flashHandle->KEYR = key1;
		flashHandle->KEYR = key2;

		return IsLocked() ? ResultStatus::accessError : ResultStatus::ok;
	}


	virtual ResultStatus Lock() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		flashHandle->CR |= FLASH_CR_LOCK;
		return ResultStatus::ok;
	}


	// Reads data.size() bytes. A double ECC error raised by the read (see HandleNmi()) makes the result readError, because the
	// bytes that came back may be wrong.
	virtual ResultStatus Read(const uint8 *address, std::span<uint8> data) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsFlashArea(reinterpret_cast<uintptr_t>(address), data.size())) {
			return ResultStatus::invalidParameter;
		}

		ClearEccRecord();
		std::memcpy(data.data(), address, data.size());

		return EccRecordSet() ? ResultStatus::readError : ResultStatus::ok;
	}


	// Called first from the BSP's NMI_Handler. Returns true when the NMI was a double ECC error of the flash: the failing address
	// is recorded and the flag cleared, and the interrupted read returns readError. Returns false for any other NMI. Without this
	// hook a double ECC error stays fatal. The log store on this family needs the hook: a power cut in a double-word program can
	// leave one.
	static bool HandleNmi() {
		uint32 ecc = FLASH->ECCR;
		if ((ecc & EccDoubleErrorMask) == 0) {
			return false;
		}

		eccAddress = ecc & EccAddressMask;
		eccFailed = true;
		FLASH->ECCR = ecc & (EccDoubleErrorMask | EccCorrectionMask);
		return true;
	}


	// 'address' and 'size' must be multiples of 8. The bootloader's writeAlignment has to be 8 on this family (the
	// default of 4 is refused here, because a 4-byte step would program the same double word twice).
	virtual ResultStatus WriteData(uint32 *address, const void *data, size_t size) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (size == 0) {
			return ResultStatus::ok;
		}

		if (data == nullptr) {
			return ResultStatus::invalidParameter;
		}

		if (reinterpret_cast<uintptr_t>(address) % WriteGranule != 0) {
			return ResultStatus::invalidParameter;
		}

		// A partial double word would be padded and programmed whole, which writes past 'size' and programs the same
		// double word again on the next append. Refusing it keeps every write inside the given range.
		if (size % WriteGranule != 0) {
			return ResultStatus::invalidParameter;
		}

		if (!IsFlashArea(reinterpret_cast<uintptr_t>(address), size)) {
			return ResultStatus::invalidParameter;
		}

		if (IsLocked()) {
			return ResultStatus::accessError;
		}

		if (!WaitNotBusy(ProgramTimeoutMs)) {
			return ResultStatus::timeout;
		}

		uint32 cachesEnabled = SuspendCaches();
		ResultStatus status = ProgramBuffer(address, static_cast<const uint8 *>(data), size);
		ResetAndRestoreCaches(cachesEnabled);

		return status;
	}


	// The hardware programs double words only; a 16-bit write would need the other half of a programmed double word.
	virtual ResultStatus Write(uint16 * /*address*/, uint16 /*data*/) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}


	// Any byte of a page selects that page, because the hardware erases whole pages only.
	virtual ResultStatus PageErase(uint8 *address) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return SectorErase(GetSectorNumber(static_cast<uint32>(reinterpret_cast<uintptr_t>(address))));
	}


	// Erases one page and waits for it, bounded by PageEraseTimeoutMs.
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


	// 'sectorNumber' is the page index counted from FLASH_BASE. The page must lie inside the configured region.
	// Returns once the erase is started. Caches stay off until WaitOperation() ends the erase.
	virtual ResultStatus StartSectorErase(uint32 sectorNumber) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		uint64 pageStart = static_cast<uint64>(FLASH_BASE) + static_cast<uint64>(sectorNumber) * PageSize;
		if (!IsFlashArea(pageStart, PageSize)) {
			return ResultStatus::invalidParameter;
		}

		if (IsLocked()) {
			return ResultStatus::accessError;
		}

		return StartErasePage(sectorNumber);
	}


	// Waits up to timeoutMs for the started erase. ok when no erase is running. A timeout leaves the erase running, so the
	// caller may wait again; the caches are restored only when the erase has ended.
	virtual ResultStatus WaitOperation(uint32 timeoutMs) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!eraseInFlight) {
			return ResultStatus::ok;
		}

		if (!WaitNotBusy(timeoutMs)) {
			return ResultStatus::timeout;
		}

		flashHandle->CR &= ~FLASH_CR_PER;
		eraseInFlight = false;
		ResetAndRestoreCaches(cachesBeforeErase);

		return GetStatus();
	}


	virtual bool IsOperationBusy() override {
		return (flashHandle->SR & BusyMask) != 0;
	}


	// The page of an address, counted from FLASH_BASE. NoSector outside the flash.
	virtual uint32 GetSectorNumber(uint32 address) const override {
		if (address < static_cast<uint32>(FLASH_BASE)) {
			return NoSector;
		}

		uint32 page = (address - static_cast<uint32>(FLASH_BASE)) / PageSize;
		return page < GetPageCount() ? page : NoSector;
	}


	virtual uint32 GetSectorStart(uint32 sectorNumber) const override {
		return sectorNumber < GetPageCount() ? static_cast<uint32>(FLASH_BASE) + sectorNumber * PageSize : 0;
	}


	virtual uint32 GetSectorSize(uint32 sectorNumber) const override {
		return sectorNumber < GetPageCount() ? PageSize : 0;
	}


	virtual uint32 GetEraseTimeoutMs(uint32 sectorNumber) const override {
		return sectorNumber < GetPageCount() ? PageEraseTimeoutMs : 0;
	}


	// Erases every bank of the device, including the bootloader itself. Only use it when the whole flash is expendable.
	virtual ResultStatus MassErase() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (IsLocked()) {
			return ResultStatus::accessError;
		}

		if (!WaitNotBusy(MassEraseTimeoutMs)) {
			return ResultStatus::timeout;
		}

		uint32 cachesEnabled = SuspendCaches();
		ResultStatus status = EraseBank(FLASH_CR_MER1);

#if defined(FLASH_CR_MER2)
		if (status == ResultStatus::ok && IsDualBank()) {
			status = EraseBank(FLASH_CR_MER2);
		}
#endif

		ResetAndRestoreCaches(cachesEnabled);

		return status;
	}


	// Reports the result of the last operation. Error flags stay set until the next ClearStatusFlags(), which every
	// erase and program runs first, so the result can be read after the operation returns.
	virtual ResultStatus GetStatus() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		uint32 sr = flashHandle->SR;

		if ((sr & BusyMask) != 0) {
			return ResultStatus::busy;
		}

		if ((sr & ErrorMask) != 0) {
			return ResultStatus::error;
		}

		return ResultStatus::ok;
	}


	virtual ResultStatus ClearStatusFlags() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// SR flags are write-1-to-clear: a plain store clears exactly the bits of ClearMask and leaves the rest alone.
		flashHandle->SR = ClearMask;
		return ResultStatus::ok;
	}


	virtual Result<uint32> ReadOptionBytes() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return Ok<uint32>(static_cast<uint32>(flashHandle->OPTR));
	}


	// Writes the whole OPTR value. Read-modify-write is the caller's job; this adapter only sets RDP itself.
	virtual ResultStatus WriteOptionBytes(uint32 optionBytes) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// FLASH_CR is write-protected while LOCK is set, so the OPTSTRT write would be dropped and the call would still
		// report success. Refusing before the option lock is released also leaves the option lock as it was.
		if (IsLocked()) {
			return ResultStatus::accessError;
		}

		ResultStatus status = UnlockOptionBytes();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!WaitNotBusy(OptionTimeoutMs)) {
			LockOptionBytes();
			return ResultStatus::timeout;
		}

		ClearStatusFlags();
		flashHandle->OPTR = optionBytes;
		flashHandle->CR |= FLASH_CR_OPTSTRT;

		bool done = WaitNotBusy(OptionTimeoutMs);
		LockOptionBytes();

		if (!done) {
			return ResultStatus::timeout;
		}

		return GetStatus();
	}


	virtual bool IsReadProtected() const override {
		return GetReadProtectionLevel() != RdpLevel0;
	}


	virtual uint8 GetReadProtectionLevel() const override {
		return static_cast<uint8>((flashHandle->OPTR & FLASH_OPTR_RDP) >> FLASH_OPTR_RDP_Pos);
	}


	virtual FlashProtectionLevel GetProtectionLevel() const override {
		uint8 rdp = GetReadProtectionLevel();

		if (rdp == RdpLevel0) {
			return FlashProtectionLevel::Level0;
		}

		if (rdp == RdpLevel2) {
			return FlashProtectionLevel::Level2;
		}

		// Every other RDP value is level 1 on this family
		return FlashProtectionLevel::Level1;
	}


	// Level 2 is permanent. Writing RDP takes effect at the next option reload (see LaunchOptionBytes()).
	// Writing RDP 1 -> 0 makes the hardware mass-erase the flash.
	virtual ResultStatus SetReadProtectionLevel(FlashProtectionLevel level) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		uint8 rdp = 0;

		switch (level) {
			case FlashProtectionLevel::Level0:
				rdp = RdpLevel0;
				break;

			case FlashProtectionLevel::Level1:
				rdp = RdpLevel1;
				break;

			case FlashProtectionLevel::Level2:
				rdp = RdpLevel2;
				break;

			case FlashProtectionLevel::Unknown:
				return ResultStatus::invalidParameter;
		}

		// The hardware refuses a downgrade from level 2. Checking first gives the caller an explicit error.
		if (GetProtectionLevel() == FlashProtectionLevel::Level2 && level != FlashProtectionLevel::Level2) {
			return ResultStatus::accessError;
		}

		uint32 optionBytes = (flashHandle->OPTR & ~FLASH_OPTR_RDP) | rdp;
		return WriteOptionBytes(optionBytes);
	}


	virtual ResultStatus DisableReadProtection() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return SetReadProtectionLevel(FlashProtectionLevel::Level0);
	}


	virtual ResultStatus UnlockOptionBytes() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsOptionBytesLocked()) {
			return ResultStatus::ok;
		}

		flashHandle->OPTKEYR = OptionKey1;
		flashHandle->OPTKEYR = OptionKey2;

		return IsOptionBytesLocked() ? ResultStatus::accessError : ResultStatus::ok;
	}


	virtual ResultStatus LockOptionBytes() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		flashHandle->CR |= FLASH_CR_OPTLOCK;
		return ResultStatus::ok;
	}


	virtual bool IsOptionBytesLocked() const override {
		return (flashHandle->CR & FLASH_CR_OPTLOCK) != 0;
	}


	// Forces the option reload, which resets the MCU. Not part of FLASHAdapter: the application calls it when a new
	// read-protection level must take effect now. Refused while FLASH_CR is locked, because the write would be dropped.
	ResultStatus LaunchOptionBytes() {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (IsLocked()) {
			return ResultStatus::accessError;
		}

		flashHandle->CR |= FLASH_CR_OBL_LAUNCH;
		return ResultStatus::ok;
	}


	// Stops the flash adapter. The flash has no peripheral clock or reset to turn off, and the device has no LL_FLASH_DeInit,
	// so the port ends its own work and locks the control register: an erase started by StartSectorErase() is waited for
	// (its caches come back with it), then FLASH_CR.LOCK is set so that no erase or program can start until the next
	// SetParameters(). The wait states (FLASH_ACR.LATENCY) and the instruction cache are left as they are, because the BSP
	// configures the wait states for its clock and the code that runs from flash depends on the cache. The adapter enables no
	// flash interrupt, so there is none to disable. A timeout while the erase runs changes nothing.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (eraseInFlight && WaitOperation(MassEraseTimeoutMs) == ResultStatus::timeout) {
			return ResultStatus::timeout;
		}

		flashHandle->CR |= FLASH_CR_LOCK;
		eraseInFlight = false;
		cachesBeforeErase = 0;
		peripheryState = PeripheryState::deinitialized;

		return AfterDeinitialization();
	}


protected:
	virtual ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		// The flash has no clock gate, so the only thing to check is the region the bootloader gave us
		if (parameters.endAddress <= parameters.startAddress || parameters.startAddress < FLASH_BASE) {
			return ResultStatus::invalidParameter;
		}

		return AfterInitialization();
	}


private:
	// The region is compared in 64 bits so that address + size cannot wrap.
	bool IsFlashArea(uint64 address, uint64 size) const {
		return address >= parameters.startAddress && address + size <= parameters.endAddress;
	}


	bool IsLocked() const {
		return (flashHandle->CR & FLASH_CR_LOCK) != 0;
	}


	bool IsDualBank() const {
#if defined(FLASH_CR_BKER)
		return (flashHandle->OPTR & FLASH_OPTR_DUAL_BANK) != 0;
#else
		return false;
#endif
	}


	// Pages per bank on a dual-bank part. The banks split the device flash evenly, so the count is the total page count
	// halved, and the total comes from the factory flash-size register (in KB, 2 KB pages: KB / 2 pages, KB / 4 per bank).
	// The size is read rather than assumed because the flash size differs between G0 variants.
	// The page count of the whole flash, from the factory flash-size register (in KB).
	uint32 GetPageCount() const {
		uint32 flashKb = static_cast<uint32>(*reinterpret_cast<volatile uint32 *>(FLASHSIZE_BASE)) & 0x0000FFFFUL;

		return flashKb * 1024UL / PageSize;
	}


	void ClearEccRecord() {
		eccFailed = false;
	}


	bool EccRecordSet() const {
		return eccFailed;
	}


	uint32 BankPageCount() const {
		uint32 flashKb = static_cast<uint32>(*reinterpret_cast<volatile uint32 *>(FLASHSIZE_BASE)) & 0x0000FFFFUL;

		return flashKb / 4;
	}


	bool WaitNotBusy(uint32 timeoutMs) const {
		// The start and the time are read as their low 32 bits. The timeout is a 32-bit count of milliseconds, and the
		// difference of two low words is right across the wrap for any timeout below 2^32 ms, so the 32-bit compare is exact.
		uint32 startMs = static_cast<uint32>(System::GetMs());

		while ((flashHandle->SR & BusyMask) != 0) {
			if (Ticks::Exceeded(static_cast<uint32>(System::GetMs()), startMs, timeoutMs)) {
				return false;
			}
		}

		return true;
	}


	// The instruction cache must be off while the flash changes. Returns the enable bits that were set, to be restored.
	uint32 SuspendCaches() {
		uint32 acr = flashHandle->ACR;
		flashHandle->ACR = acr & ~CacheEnableMask;

		return acr & CacheEnableMask;
	}


	// Resets the cache so no stale line of the old contents survives, then restores the previous enable state.
	void ResetAndRestoreCaches(uint32 cachesEnabled) {
		flashHandle->ACR |= CacheResetMask;
		flashHandle->ACR &= ~CacheResetMask;
		flashHandle->ACR |= cachesEnabled;
	}


	// WriteData() guarantees that size is a multiple of the granule, so every double word is full and programmed once.
	ResultStatus ProgramBuffer(uint32 *address, const uint8 *source, size_t size) {
		uint32 *target = address;

		for (size_t offset = 0; offset < size; offset += WriteGranule) {
			uint32 low = 0;
			uint32 high = 0;
			std::memcpy(&low, source + offset, sizeof(uint32));
			std::memcpy(&high, source + offset + sizeof(uint32), sizeof(uint32));

			ResultStatus status = ProgramDoubleWord(target, low, high);
			if (status != ResultStatus::ok) {
				return status;
			}

			target += WriteGranule / sizeof(uint32);
		}

		return ResultStatus::ok;
	}


	ResultStatus ProgramDoubleWord(uint32 *address, uint32 low, uint32 high) {
		ClearStatusFlags();
		flashHandle->CR |= FLASH_CR_PG;

		// The hardware takes the two words in order, low first. The second store starts the operation.
		volatile uint32 *target = address;
		target[0] = low;
		target[1] = high;

		bool done = WaitNotBusy(ProgramTimeoutMs);
		flashHandle->CR &= ~FLASH_CR_PG;

		if (!done) {
			return ResultStatus::timeout;
		}

		return GetStatus();
	}


	// Sets the page erase going and returns. The caches are suspended here and restored by WaitOperation(), once the
	// erase has ended, because the flash must not be read while it runs.
	ResultStatus StartErasePage(uint32 pageIndex) {
		uint32 bankBits = 0;
		uint32 pageInBank = pageIndex;

#if defined(FLASH_CR_BKER)
		if (IsDualBank()) {
			uint32 bankPages = BankPageCount();

			if (pageIndex >= bankPages) {
				bankBits = BankSelectMask;
				pageInBank = pageIndex - bankPages;
			}
		}
#endif

		// A previous operation that has not ended is waited for. The longest one is the mass erase.
		if (!WaitNotBusy(MassEraseTimeoutMs)) {
			return ResultStatus::timeout;
		}

		ClearStatusFlags();
		cachesBeforeErase = SuspendCaches();

		uint32 cr = flashHandle->CR;
		cr &= ~(PageNumberMask | BankSelectMask);
		cr |= (pageInBank << FLASH_CR_PNB_Pos) | bankBits | FLASH_CR_PER;
		flashHandle->CR = cr;
		flashHandle->CR |= FLASH_CR_STRT;

		eraseInFlight = true;
		return ResultStatus::ok;
	}


	ResultStatus EraseBank(uint32 massEraseBit) {
		ClearStatusFlags();
		flashHandle->CR |= massEraseBit;

		ResultStatus status = StartAndWait(MassEraseTimeoutMs);
		flashHandle->CR &= ~massEraseBit;

		return status;
	}


	ResultStatus StartAndWait(uint32 timeoutMs) {
		flashHandle->CR |= FLASH_CR_STRT;

		if (!WaitNotBusy(timeoutMs)) {
			return ResultStatus::timeout;
		}

		return GetStatus();
	}
};
