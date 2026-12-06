#pragma once
#include <cstring>
#include <Adapter/FLASHAdapter.h>
#include <Utilities/Time/Ticks.h>


// STM32F1 FLASH adapter, register level (RM0008 section 3.3.3, Embedded Flash memory). The register names and bit values are the CMSIS
// names of the part's header. The program and erase sequences follow stm32f1xx_hal_flash.c and stm32f1xx_hal_flash_ex.c of the HAL in
// this port, and the errata workarounds follow the errata sheets named in the wiki page.
//
// Layout: a page is 1 KB on the low and medium densities and 2 KB on the high density, the XL density and the connectivity line (RM0008
// tables 4 to 8). The density is taken from the device macro of the part, not from the flash size. Bank 1 is the whole flash on every
// part but XL. The XL density has a second bank with its own registers (KEYR2, SR2, CR2 and AR2, RM0008 table 8), from FLASH_BANK1_END up,
// and the adapter drives both banks. The "sector" of the FLASHAdapter interface is a page, numbered from FLASH_BASE across the banks.
//
// Programming is a half-word (16 bits) at a time (RM0008 section 3.3.3). WriteData() needs an address and a size that are multiples of
// 2, and Write() programs one half-word.
//
// BSP must:
//  - Clock: the HSI must be on for a write or an erase (RM0008 section 3.3.3). The adapter does not configure the clock tree.
//  - Wait states and prefetch: FLASH->ACR (LATENCY, PRFTBE, HLFCYA) belongs to the BSP's clock setup. The adapter never writes ACR.
//  - Sleep: with two wait states and the prefetch on, the FLITF clock must not stop in Sleep (ES096 section 2.2.1, "Flash memory read
//    after WFI/WFE instruction"; the same title in ES0340 and ES022).
//  - Interrupts: none. Erase and program are polled, so the FLASH vector is not used and the adapter has no IrqHandler().
//  - Code location: keep the code that programs or erases in RAM, as on the other families. PM0075 is not in the repository, so this is
//    not checked against the programming manual.
//  - Option bytes: a written read-protection level takes effect at the next reset. HAL_FLASH_OB_Launch() resets the MCU for it.
//  - Time base: System::GetMs() must run, it bounds every busy wait.
//  - Read protection: ES096 section 2.2.7, "RDP protection" (the same title in ES0340 and ES022). The debugger can still read the program
//    counter and the NVIC, and a remapped vector table can recover code. There is no workaround, and the adapter cannot prevent it.


using AFLASH = class FLASHAdapterF1;


class FLASHAdapterF1: public FLASHAdapter<FLASH_TypeDef> {
public:
	// The write unit of a program is a half-word, and a unit is programmed once after its erase. The port reports this stricter rule,
	// because the programming manual PM0075 is not in the repository and a second program of a half-word is not claimed as allowed.
	static constexpr uint32 ProgramUnitBytes = 2;
	static constexpr bool ProgramOnce = true;

	// The write unit of a program, as InternalFlash reads it. Fixed on this part.
	uint32 GetProgramUnitBytes() const {
		return ProgramUnitBytes;
	}


private:
	static constexpr uint32 FlashKey1 = FLASH_KEY1;
	static constexpr uint32 FlashKey2 = FLASH_KEY2;
	static constexpr uint32 OptionKey1 = FLASH_OPTKEY1;
	static constexpr uint32 OptionKey2 = FLASH_OPTKEY2;

	// Read-protection byte values (stm32f1xx_hal_flash_ex.h, OB_RDP_LEVEL_0 and OB_RDP_LEVEL_1). Level 0 is the RDP key of the CMSIS header.
	static constexpr uint8 RdpLevel0 = static_cast<uint8>(RDP_KEY);
	static constexpr uint8 RdpLevel1 = 0x00;

// The page size per device macro is the vendor's own table: FLASH_PAGE_SIZE in stm32f1xx_hal_flash_ex.h.
#if defined(STM32F101x6) || defined(STM32F102x6) || defined(STM32F103x6) || defined(STM32F100xB) || defined(STM32F101xB) || defined(STM32F102xB) || defined(STM32F103xB)
	// Low and medium density, the value line included: 1 KB pages.
	static constexpr uint32 PageSize = 1024;
#elif defined(STM32F100xE) || defined(STM32F101xE) || defined(STM32F101xG) || defined(STM32F103xE) || defined(STM32F103xG) || defined(STM32F105xC) || defined(STM32F107xC)
	// High density (the value line included), XL density and connectivity line: 2 KB pages.
	static constexpr uint32 PageSize = 2048;
#else
#error "FLASHAdapterF1 needs the device macro of an STM32F1 part (STM32F100xB to STM32F107xC) to know its page size"
#endif

#if defined(FLASH_SR2_BSY)
	// XL density: two banks. Bank 1 is 512 KB (RM0008 section 3.3.3), so its pages are the first BankOnePageCount pages of the device.
	static constexpr uint32 BankCount = 2;
	static constexpr uint32 BankOnePageCount = static_cast<uint32>((FLASH_BANK1_END - FLASH_BASE + 1) / PageSize);
#else
	static constexpr uint32 BankCount = 1;
	static constexpr uint32 BankOnePageCount = 0;
#endif

	// The datasheet maximum of one 16-bit program (DS5319 Table 28, tprog: 70 us), rounded up to a whole millisecond.
	static constexpr uint32 ProgramTimeoutMs = 1;
	// The datasheet maximum of a page erase (DS5319 Table 28, tERASE: 40 ms). The sheets of the other densities are not in the repository.
	static constexpr uint32 PageEraseTimeoutMs = 40;
	// The datasheet maximum of a mass erase (DS5319 Table 28, tME: 40 ms). The option bytes erase has no row of its own, so it takes this bound.
	static constexpr uint32 MassEraseTimeoutMs = 40;
	static constexpr uint32 OptionTimeoutMs = 40;

	// The status flags. SR2 has the same bit layout as SR on the XL density (checked below).
	static constexpr uint32 BusyMask = FLASH_SR_BSY;
	static constexpr uint32 ErrorMask = FLASH_SR_PGERR | FLASH_SR_WRPRTERR;
	static constexpr uint32 ClearMask = ErrorMask | FLASH_SR_EOP;

	static constexpr uint32 ControlPageErase = FLASH_CR_PER;
	static constexpr uint32 ControlMassErase = FLASH_CR_MER;
	static constexpr uint32 ControlProgram = FLASH_CR_PG;
	static constexpr uint32 ControlStart = FLASH_CR_STRT;
	static constexpr uint32 ControlLock = FLASH_CR_LOCK;
	static constexpr uint32 ControlOptionErase = FLASH_CR_OPTER;
	static constexpr uint32 ControlOptionProgram = FLASH_CR_OPTPG;
	static constexpr uint32 ControlOptionWriteEnable = FLASH_CR_OPTWRE;

	// The erase started by StartSectorErase() and the bank it runs in.
	bool eraseInFlight = false;
	uint32 eraseBank = 0;


public:
	FLASHAdapterF1() : FLASHAdapter(FLASH) { }
	FLASHAdapterF1(FLASH_TypeDef *flash) : FLASHAdapter(flash) { }


	virtual ~FLASHAdapterF1() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// Turns the adapter off. The flash has no interrupt on this part, so there is none to disable. An erase this adapter started
	// is ended by clearing its PER bit once the flash is idle, and the control register is then locked, so no program or erase
	// can start until Unlock(). The wait states (ACR) and the caches are not written. A running operation is not stopped: the
	// call returns busy, and the caller waits for the operation and calls this again.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (IsOperationBusy()) {
			return ResultStatus::busy;
		}

		if (eraseInFlight) {
			ClearControlBits(eraseBank, ControlPageErase);
			eraseInFlight = false;
		}

		LockBanks();

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	// The defaults are the FLASH_KEY1 and FLASH_KEY2 macros of the device header. The bootloader calls Unlock() without arguments through the AFLASH alias.
	virtual ResultStatus Unlock(uint32 key1 = FlashKey1, uint32 key2 = FlashKey2) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsLocked()) {
			return ResultStatus::ok;
		}

		for (uint32 bank = 0; bank < BankCount; bank++) {
			WriteKey(bank, key1);
			WriteKey(bank, key2);
		}

		return IsLocked() ? ResultStatus::accessError : ResultStatus::ok;
	}


	virtual ResultStatus Lock() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		LockBanks();

		return ResultStatus::ok;
	}


	// Reads data.size() bytes. The flash has no ECC on this family, so a read does not fail once the range is checked.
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


	// 'address' and 'size' must be multiples of 2. Every half-word is programmed once, and nothing outside 'size' is written.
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

		uintptr_t start = reinterpret_cast<uintptr_t>(address);
		if (start % ProgramUnitBytes != 0 || size % ProgramUnitBytes != 0) {
			return ResultStatus::invalidParameter;
		}

		if (!IsFlashArea(start, size)) {
			return ResultStatus::invalidParameter;
		}

		if (IsLocked()) {
			return ResultStatus::accessError;
		}

		if (!WaitNotBusy(ProgramTimeoutMs)) {
			return ResultStatus::timeout;
		}

		const uint8 *source = static_cast<const uint8 *>(data);
		for (size_t offset = 0; offset < size; offset += ProgramUnitBytes) {
			uint16 halfWord = 0;
			std::memcpy(&halfWord, source + offset, ProgramUnitBytes);

			ResultStatus status = ProgramHalfWord(start + offset, halfWord);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}


	// Programs one half-word at 'address', which must be inside the region and aligned to 2.
	virtual ResultStatus Write(uint16 *address, uint16 data) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		uintptr_t start = reinterpret_cast<uintptr_t>(address);
		if (start % ProgramUnitBytes != 0 || !IsFlashArea(start, ProgramUnitBytes)) {
			return ResultStatus::invalidParameter;
		}

		if (IsLocked()) {
			return ResultStatus::accessError;
		}

		if (!WaitNotBusy(ProgramTimeoutMs)) {
			return ResultStatus::timeout;
		}

		return ProgramHalfWord(start, data);
	}


	// Any byte of a page selects that page, because the hardware erases whole pages only.
	virtual ResultStatus PageErase(uint8 *address) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return SectorErase(GetSectorNumber(static_cast<uint32>(reinterpret_cast<uintptr_t>(address))));
	}


	// Erases one page and waits for it, bounded by GetEraseTimeoutMs().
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
	// Returns once the erase is started. WaitOperation() ends it.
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


	// Waits up to timeoutMs for the started erase. ok when no erase is running. A timeout leaves the erase running, so the caller may
	// wait again. The control bit of the erase is cleared only when the erase has ended.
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

		ClearControlBits(eraseBank, ControlPageErase);
		eraseInFlight = false;

		return GetStatus();
	}


	virtual bool IsOperationBusy() override {
		for (uint32 bank = 0; bank < BankCount; bank++) {
			if ((ReadStatus(bank) & BusyMask) != 0) {
				return true;
			}
		}

		return false;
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

		ResultStatus status = ResultStatus::ok;
		for (uint32 bank = 0; bank < BankCount && status == ResultStatus::ok; bank++) {
			status = EraseBank(bank);
		}

		return status;
	}


	// Reports the result of the last operation. Error flags stay set until the next ClearStatusFlags(), which every erase and program runs
	// first, so the result can be read after the operation returns.
	virtual ResultStatus GetStatus() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (IsOperationBusy()) {
			return ResultStatus::busy;
		}

		for (uint32 bank = 0; bank < BankCount; bank++) {
			if ((ReadStatus(bank) & ErrorMask) != 0) {
				return ResultStatus::error;
			}
		}

		return ResultStatus::ok;
	}


	virtual ResultStatus ClearStatusFlags() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// SR flags are write-1-to-clear: a plain store clears exactly the bits of ClearMask and leaves the rest alone.
		for (uint32 bank = 0; bank < BankCount; bank++) {
			WriteStatus(bank, ClearMask);
		}

		return ResultStatus::ok;
	}


	// The OBR register: the option byte status as the reset loaded it (OPTERR, RDPRT, the USER bits and the two DATA bytes).
	virtual Result<uint32> ReadOptionBytes() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return Ok<uint32>(static_cast<uint32>(flashHandle->OBR));
	}


	// The F1 option bytes are 16-bit halfwords with an erase in front of each program, so this adapter has no single register that holds the
	// whole set to write. It writes the read-protection halfword only, through SetReadProtectionLevel().
	virtual ResultStatus WriteOptionBytes(uint32 optionBytes) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		static_cast<void>(optionBytes);
		return ResultStatus::notSupported;
	}


	// RDPRT is set when the reset loaded a read-protection level other than level 0 (stm32f1xx_hal_flash.c, FLASH_OB_GetRDP()).
	virtual bool IsReadProtected() const override {
		return (flashHandle->OBR & FLASH_OBR_RDPRT) != 0;
	}


	virtual uint8 GetReadProtectionLevel() const override {
		return IsReadProtected() ? RdpLevel1 : RdpLevel0;
	}


	// The F1 has two read-protection levels. Level 2 is not on this part, so it is notSupported.
	virtual FlashProtectionLevel GetProtectionLevel() const override {
		return IsReadProtected() ? FlashProtectionLevel::Level1 : FlashProtectionLevel::Level0;
	}


	// Erases the option bytes and programs the read-protection halfword, in the order of HAL_FLASHEx_OBProgram(). The erase clears the
	// other option halfwords too, as the HAL's own sequence does, and this adapter does not keep them. The new level takes effect at the
	// next reset.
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
				return ResultStatus::notSupported;

			case FlashProtectionLevel::Unknown:
				return ResultStatus::invalidParameter;
		}

		// The control register is write-protected while LOCK is set, so the option sequence would be dropped and still report success.
		if (IsLocked()) {
			return ResultStatus::accessError;
		}

		ResultStatus status = UnlockOptionBytes();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = EraseOptionBytes();
		if (status == ResultStatus::ok) {
			status = ProgramReadProtection(rdp);
		}

		LockOptionBytes();

		return status;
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

		ClearControlBits(0, ControlOptionWriteEnable);
		return ResultStatus::ok;
	}


	virtual bool IsOptionBytesLocked() const override {
		return (flashHandle->CR & ControlOptionWriteEnable) == 0;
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
		for (uint32 bank = 0; bank < BankCount; bank++) {
			if ((ReadControl(bank) & ControlLock) != 0) {
				return true;
			}
		}

		return false;
	}


	// Bank 2 holds the pages above BankOnePageCount on the XL density, and every page is in bank 1 on the other parts.
	static uint32 BankOfPage(uint32 page) {
#if defined(FLASH_SR2_BSY)
		return page >= BankOnePageCount ? 1 : 0;
#else
		static_cast<void>(page);
		return 0;
#endif
	}


	static uint32 BankOfAddress(uintptr_t address) {
#if defined(FLASH_SR2_BSY)
		return address > FLASH_BANK1_END ? 1 : 0;
#else
		static_cast<void>(address);
		return 0;
#endif
	}


	// The number of pages in the device, from the flash-size register, which is in KB and 16 bits wide.
	uint32 GetPageCount() const {
		uint32 flashKb = static_cast<uint32>(*reinterpret_cast<volatile uint16 *>(FLASHSIZE_BASE));
		return flashKb * 1024U / PageSize;
	}


	// Register access by bank. Bank 2 has its own SR, CR, KEYR and AR on the XL density (RM0008 table 8), and bank 1 is the FLASH block.
	uint32 ReadStatus(uint32 bank) const {
#if defined(FLASH_SR2_BSY)
		if (bank != 0) {
			return flashHandle->SR2;
		}
#else
		static_cast<void>(bank);
#endif
		return flashHandle->SR;
	}


	void WriteStatus(uint32 bank, uint32 value) {
#if defined(FLASH_SR2_BSY)
		if (bank != 0) {
			flashHandle->SR2 = value;
			return;
		}
#else
		static_cast<void>(bank);
#endif
		flashHandle->SR = value;
	}


	uint32 ReadControl(uint32 bank) const {
#if defined(FLASH_SR2_BSY)
		if (bank != 0) {
			return flashHandle->CR2;
		}
#else
		static_cast<void>(bank);
#endif
		return flashHandle->CR;
	}


	void WriteControl(uint32 bank, uint32 value) {
#if defined(FLASH_SR2_BSY)
		if (bank != 0) {
			flashHandle->CR2 = value;
			return;
		}
#else
		static_cast<void>(bank);
#endif
		flashHandle->CR = value;
	}


	// Sets LOCK in the control register of every bank. Lock() and Deinitialization() both use it.
	void LockBanks() {
		for (uint32 bank = 0; bank < BankCount; bank++) {
			SetControlBits(bank, ControlLock);
		}
	}


	void SetControlBits(uint32 bank, uint32 bits) {
		WriteControl(bank, ReadControl(bank) | bits);
	}


	void ClearControlBits(uint32 bank, uint32 bits) {
		WriteControl(bank, ReadControl(bank) & ~bits);
	}


	void WriteKey(uint32 bank, uint32 key) {
#if defined(FLASH_SR2_BSY)
		if (bank != 0) {
			flashHandle->KEYR2 = key;
			return;
		}
#else
		static_cast<void>(bank);
#endif
		flashHandle->KEYR = key;
	}


	void WriteAddress(uint32 bank, uint32 address) {
#if defined(FLASH_SR2_BSY)
		if (bank != 0) {
			flashHandle->AR2 = address;
			return;
		}
#else
		static_cast<void>(bank);
#endif
		flashHandle->AR = address;
	}


	// Waits while any bank is busy, up to timeoutMs. False when the wait times out.
	bool WaitNotBusy(uint32 timeoutMs) {
		// The start and the time are read as their low 32 bits. The timeout is a 32-bit count of milliseconds, and the
		// difference of two low words is right across the wrap for any timeout below 2^32 ms, so the 32-bit compare is exact.
		uint32 startMs = static_cast<uint32>(System::GetMs());

		while (IsOperationBusy()) {
			if (Ticks::Exceeded(static_cast<uint32>(System::GetMs()), startMs, timeoutMs)) {
				return false;
			}
		}

		return true;
	}


	// Starts the operation that the control register selects, in one bank. ES096 section 2.2.11 (the same title in ES0340 and ES022):
	// the BSY flag goes high one cycle after STRT is set, so a read of SR right after the start can show the bank idle. The read here
	// is that one cycle; the waits that follow then see the operation.
	void StartOperation(uint32 bank) {
		SetControlBits(bank, ControlStart);
		static_cast<void>(ReadStatus(bank));
	}


	// Sets a page erase going and returns. The erase ends in WaitOperation().
	ResultStatus StartErasePage(uint32 pageIndex) {
		uint32 bank = BankOfPage(pageIndex);

		// A previous operation that has not ended is waited for. The longest one is the mass erase.
		if (!WaitNotBusy(MassEraseTimeoutMs)) {
			return ResultStatus::timeout;
		}

		ClearStatusFlags();
		SetControlBits(bank, ControlPageErase);
		WriteAddress(bank, static_cast<uint32>(FLASH_BASE) + pageIndex * PageSize);
		StartOperation(bank);

		eraseInFlight = true;
		eraseBank = bank;
		return ResultStatus::ok;
	}


	// Erases one bank in full, and waits for it.
	ResultStatus EraseBank(uint32 bank) {
		ClearStatusFlags();
		SetControlBits(bank, ControlMassErase);
		StartOperation(bank);

		ResultStatus status = ResultStatus::ok;
		if (!WaitNotBusy(MassEraseTimeoutMs)) {
			status = ResultStatus::timeout;
		}

		ClearControlBits(bank, ControlMassErase);

		return status == ResultStatus::ok ? GetStatus() : status;
	}


	// Programs one half-word: the program bit is set for the store and cleared after the wait, as in FLASH_Program_HalfWord().
	ResultStatus ProgramHalfWord(uintptr_t address, uint16 value) {
		ClearStatusFlags();

		uint32 bank = BankOfAddress(address);
		SetControlBits(bank, ControlProgram);

		volatile uint16 *target = reinterpret_cast<volatile uint16 *>(address);
		*target = value;

		bool done = WaitNotBusy(ProgramTimeoutMs);
		ClearControlBits(bank, ControlProgram);

		if (!done) {
			return ResultStatus::timeout;
		}

		return GetStatus();
	}


	// Erases the option bytes, as FLASH_OB_RDP_LevelConfig() does before it programs the read-protection halfword.
	ResultStatus EraseOptionBytes() {
		ClearStatusFlags();
		SetControlBits(0, ControlOptionErase);
		StartOperation(0);

		bool done = WaitNotBusy(OptionTimeoutMs);
		ClearControlBits(0, ControlOptionErase);

		return done ? GetStatus() : ResultStatus::timeout;
	}


	// Programs the read-protection halfword of the option bytes. The write is taken only while the option program bit is set.
	ResultStatus ProgramReadProtection(uint8 rdp) {
		ClearStatusFlags();
		SetControlBits(0, ControlOptionProgram);
		OB->RDP = static_cast<uint16>(rdp);

		bool done = WaitNotBusy(OptionTimeoutMs);
		ClearControlBits(0, ControlOptionProgram);

		return done ? GetStatus() : ResultStatus::timeout;
	}
};


#if defined(FLASH_SR2_BSY)
// The bank 2 flags have the bit layout of bank 1, so one mask serves both banks.
static_assert(FLASH_SR2_BSY == FLASH_SR_BSY, "FLASHAdapterF1: SR2 busy bit differs from SR");
static_assert(FLASH_SR2_PGERR == FLASH_SR_PGERR, "FLASHAdapterF1: SR2 program error bit differs from SR");
static_assert(FLASH_SR2_WRPRTERR == FLASH_SR_WRPRTERR, "FLASHAdapterF1: SR2 write protection bit differs from SR");
static_assert(FLASH_SR2_EOP == FLASH_SR_EOP, "FLASHAdapterF1: SR2 end of operation bit differs from SR");
#endif
