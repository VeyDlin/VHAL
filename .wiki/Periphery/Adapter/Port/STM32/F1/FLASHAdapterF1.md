# FLASHAdapterF1

The [FLASH adapter](../../../FLASHAdapter.md) on the STM32F1 embedded flash (RM0008 section 3.3.3).

Header: `#include <Adapter/Port/STM32/F1/FLASHAdapterF1.h>`, enabled by `VHAL_STM32_F1_FLASH`.

Class: `FLASHAdapterF1`. Alias: `AFLASH`. The constructor takes the FLASH block (the default is `FLASH`).

The class is a standalone adapter: it has its own copy of the register code, and the other families keep theirs (the families are kept apart on purpose).

## Layout

The page is the sector of the adapter. It is numbered from `FLASH_BASE` across the banks.

| Device macro | Density | Page | Pages in 128 KB |
|--------------|---------|------|-----------------|
| `STM32F101x6`, `STM32F102x6`, `STM32F103x6` | low (16 to 32 KB) | 1 KB | 128 |
| `STM32F101xB`, `STM32F102xB`, `STM32F103xB` | medium (64 to 128 KB) | 1 KB | 128 |
| `STM32F101xE`, `STM32F103xE` | high (256 to 512 KB) | 2 KB | 64 |
| `STM32F105xC`, `STM32F107xC` | connectivity line | 2 KB | 64 |
| `STM32F101xG`, `STM32F103xG` | XL (768 KB to 1 MB, two banks) | 2 KB | 64 |

The page comes from the device macro, not from the flash size, by the vendor's own table (`FLASH_PAGE_SIZE` in `stm32f1xx_hal_flash_ex.h`): 1 KB on the F100xB and the low and medium densities, 2 KB on the F100xE, the high and XL densities and the connectivity line. The flash size is read from the factory register at `FLASHSIZE_BASE`, as 16 bits in KB. A device macro outside that table is a compile error (`#error`).

Bank 1 is the whole flash on every part but XL. The XL density has a second bank with its own registers (KEYR2, SR2, CR2 and AR2, as in the CMSIS `stm32f103xg.h`), from `FLASH_BANK1_END` up. The adapter drives both banks: a page in bank 2 is erased through CR2 and AR2, and an unlock or a mass erase covers both banks.

## What the BSP must do

- Clock: the HSI must be on for a write or an erase (RM0008 section 3.3.3). The adapter does not configure the clock tree.
- Wait states and prefetch: `FLASH->ACR` (LATENCY, PRFTBE, HLFCYA) belongs to the BSP's clock setup. The adapter never writes ACR.
- Sleep: with two wait states and the prefetch on, the FLITF clock must not stop in Sleep. Keep the FLITFEN bit of the AHB clock set (ES096 section 2.2.1, "Flash memory read after WFI/WFE instruction"; the same title in ES0340 and ES022).
- Interrupts: none. Erase and program are polled, so the FLASH vector is not used and the adapter has no `IrqHandler()`.
- Code location: keep the code that programs or erases in RAM, as on the other families. The programming manual PM0075 is not in the repository, so this rule is not checked against it.
- Option bytes: a written read-protection level takes effect at the next reset. `HAL_FLASH_OB_Launch()` resets the MCU for it.
- Time base: `System::GetMs()` must run, it bounds every busy wait.

## What works

| Method | Notes |
|--------|-------|
| `Unlock()` | Writes the `FLASH_KEY1` and `FLASH_KEY2` macros of the device header to KEYR, and to KEYR2 on XL. `Unlock(key1, key2)` takes other keys. |
| `Lock()` | Sets LOCK on each bank. |
| `Read()` | Copies the bytes. The F1 flash has no ECC, so a read does not fail once the range is checked. |
| `WriteData()` | Programs half-words. The address and the size must be multiples of 2. The status is checked after each half-word. |
| `Write()` | Programs one half-word at an aligned address. |
| `StartSectorErase()`, `WaitOperation()`, `SectorErase()`, `PageErase()` | Sets PER, the page address in AR (AR2 in bank 2) and STRT. Waits up to the bound (40 ms). |
| `MassErase()` | Erases bank 1, and bank 2 on XL, one after the other. |
| `GetStatus()`, `ClearStatusFlags()` | PGERR and WRPRTERR are the errors. SR is write-one-to-clear. |
| `ReadOptionBytes()` | Returns OBR (the option status the reset loaded). |
| `SetReadProtectionLevel()`, `DisableReadProtection()` | Level 0 writes 0xA5 and level 1 writes 0x00 to the read-protection halfword, in the HAL's order: unlock the option bytes, erase them, program the halfword with OPTPG set, lock. |
| `IsReadProtected()`, `GetProtectionLevel()`, `GetReadProtectionLevel()` | From OBR.RDPRT, as the HAL reads it. |
| `UnlockOptionBytes()`, `LockOptionBytes()`, `IsOptionBytesLocked()` | OPTKEYR with the device header's option keys sets OPTWRE. |

The refusals are `invalidParameter` for a region, page or alignment that is wrong, and `accessError` for a locked part. A call made while a locked part is written changes no register.

## Not supported

- `WriteOptionBytes()` returns `notSupported`. The F1 option bytes are 16-bit halfwords, each with its complement, and an erase comes before each program. The adapter writes the read-protection halfword only, through `SetReadProtectionLevel()`.
- Read-protection level 2 does not exist on the F1, so `SetReadProtectionLevel(Level2)` returns `notSupported`.
- The option bytes erase clears the other option halfwords too (USER, DATA, WRP), as the HAL's sequence does. The adapter does not keep them, so the caller restores them if it uses them.
- ECC: none on this family, so there is no `HandleNmi()`.
- A half-word is reported as programmed once (`ProgramOnce` is true, `GetProgramUnitBytes()` is 2). The programming manual PM0075, which states the rewrite rule, is not in the repository, so the stricter rule is reported until it is checked.

## Erase and program bounds

| Operation | Bound | Source |
|-----------|-------|--------|
| 16-bit program | 1 ms | DS5319 Table 28, tprog 70 us maximum, rounded up |
| Page erase | 40 ms | DS5319 Table 28, tERASE 40 ms maximum |
| Mass erase | 40 ms | DS5319 Table 28, tME 40 ms maximum |
| Option bytes erase | 40 ms | No row of its own in Table 28; the mass erase bound is used |

DS5319 is the STM32F103x8/xB datasheet. The low, high, XL and connectivity sheets are not in the repository, so their erase bounds are not checked. The same 40 ms is used on every density, and it should be checked before a high-density board relies on it.

## Deinitialization

`Deinitialization()` locks the control register of every bank (LOCK), so no program or erase can start until `Unlock()` is called. An erase that this adapter started and that has ended, but was not waited for, has its PER bit cleared first. The adapter writes only those two bits of the control register.

While an operation runs, the call returns `busy` with nothing changed. Wait for the operation with `WaitOperation()`, then call the method again. The wait states (ACR) and the prefetch and cache bits are not written. The port has no interrupt (it polls, and has no `IrqHandler()`), so there is no interrupt enable to clear, and the flash has no clock gate of its own to switch off.

`Unlock()`, `Lock()`, `Read()`, `WriteData()`, `Write()`, `PageErase()`, `SectorErase()`, `StartSectorErase()`, `WaitOperation()`, `MassErase()`, `GetStatus()`, `ClearStatusFlags()`, `ReadOptionBytes()`, `WriteOptionBytes()`, `SetReadProtectionLevel()`, `DisableReadProtection()`, `UnlockOptionBytes()` and `LockOptionBytes()` return `noInit` until `SetParameters()` brings the adapter back. The destructor calls `Deinitialization()` only for an initialized adapter.

## Errata

The numbers are those of the ES096 Rev 15 table of contents (medium density, the reference set). ES0340 (high density, Rev 17) and ES022 (connectivity line, Rev 11, saved as `es0119.txt`) are cited by their titles, because their table-of-contents numbers do not line up with the body text in the saved copies.

| Erratum | Where | Handling |
|---------|-------|----------|
| Flash memory read after WFI/WFE instruction | ES096 2.2.1; ES0340 and ES022 by title | Limit. The FLITF clock must stay running in Sleep with two wait states and the prefetch on. This is a clock setting of the BSP, listed above. |
| RDP protection | ES096 2.2.7; ES0340 and ES022 by title | Limit, with no workaround. The debugger can still read the program counter and the NVIC, and a remapped vector table can recover code. The adapter cannot prevent it. |
| Flash memory BSY bit delay versus STRT bit setting | ES096 2.2.11; ES0340 and ES022 by title | Handled. BSY goes high one cycle after STRT, so the adapter reads SR once after setting STRT, and the wait that follows sees the erase. The host test `TestBusyFollowsStartAfterErratum` checks it, and removing the read fails 17 checks. |

## Tests

The host tests are in `Periphery/Adapter/Port/STM32/F1/.test` (label `F1`): `TestFlashAdapterF1` (medium density, the erase sequence, the busy workaround, the stuck-erase timeout, refusals and the option bytes), `TestFlashAdapterF1Density` (2 KB pages), `TestFlashAdapterF1Connectivity` (2 KB pages on STM32F107xC), `TestFlashAdapterF1Xl` (the second bank) and `TestInternalFlashF1` (the raw flash contract through `InternalFlash`). They run on the register model in `.test/shim/Stm32F1FlashSim.h`.

A program stores into the device address, and the host has no memory there, so the tests check the half-word refusals and not the store. The store is checked on a board.

The size row is `SizeFlashF1`, the medium-density part: text 2408, data 4, bss 96 bytes.
