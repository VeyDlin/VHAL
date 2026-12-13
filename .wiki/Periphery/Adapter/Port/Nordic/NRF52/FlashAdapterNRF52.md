# FlashAdapterNRF52

The [flash adapter](../../../FlashAdapter.md) on the nRF52840 NVMC: the code flash, erased by the page and written by the 32-bit word. It runs under [`InternalFlash`](../../../../../Common/Drivers/Memory/RawFlash/InternalFlash.md), so a [`KeyValueStore`](../../../../../Common/Utilities/Database/KeyValueStore/KeyValueStore.md) can use the flash.

Header: `#include <Adapter/Port/Nordic/NRF52/FlashAdapterNRF52.h>`

Class: `FlashAdapterNRF52`. Alias: `AFlash`. The constructor takes no arguments; the NVMC is `NRF_NVMC`.

```cpp
FlashAdapterNRF52 flash;
FlashAdapterNRF52::Parameters parameters;
parameters.startAddress = 0xEA000U;
parameters.endAddress = 0xEC000U;   // exclusive
flash.SetParameters(parameters);
```

## The region rule

The region is the one the BSP gives, in `Parameters::startAddress` and `endAddress` (the end is exclusive). Every erase, write and read is checked against it before the NVMC is touched:

- `NvmcRegion::IsInRegion()` (`Helper/NvmcRegion.h`) refuses an address below the start, a range that crosses the end, a range after the end, and a zero length. The end is computed in 64 bits, so an address at the top of the 32-bit space does not wrap.
- `SetParameters()` refuses a region that is empty, does not start and end on a page boundary, or ends beyond the code flash (`NvmcRegion::IsValidRegion()`).
- A refused operation returns `invalidParameter` and does not touch the NVMC.

The UICR (0x10001000) is never written. It is not code flash, so no region of this adapter contains it, and the region check refuses it. The port never sets the NVMC to erase or write the UICR, and it never uses `ERASEALL` or `ERASEUICR`. `MassErase()` returns `notSupported` for that reason: `ERASEALL` would erase the bootloader and the UICR as well.

The host test `TestNvmcRegion.cpp` (`Periphery/Adapter/Port/Nordic/NRF52/.test/`) checks the rule: inside, below, across the start, across the end, after, the bootloader area at 0xF4000, the UICR at 0x10001000, zero length, the 32-bit wrap, the region bounds, and the page map.

## Pages and words

The page is the erase unit: 4 KB on the nRF52840, read from FICR `CODEPAGESIZE`. The code flash holds FICR `CODESIZE` pages from address 0. The sector number is the page number, and `GetSectorNumber()` returns `NoSector` (`0xFFFFFFFF`) for an address outside the code flash. The map reads FICR on each call, so `InternalFlash` can check its region before `SetParameters()`.

The write unit is the 32-bit word. `WriteData()` needs a word-aligned address and a size that is a whole number of words, and it writes each word after the NVMC accepts the previous one (`nrfx_nvmc.c` 186 to 197). The NVMC is in write mode for the whole call and returns to read-only after it.

A word can be written again without an erase, over bits that are 0: the NVMC clears bits, and only an erase sets them. `ProgramOnce` is `false`, so `InternalFlash` treats the flash as clear-bits rewritable. The self-test checks this: 0x0F0F0F0F written, then 0xFFFFFFFF written over it, reads back 0x0F0F0F0F.

## Waits and the erase guard

A word write waits up to `wordTimeoutMs` (10 ms) for the NVMC to accept the word. Errata 233 decides which flag it waits for: READYNEXT, or READY when the chip has the errata (`nrfx_nvmc.c` line 188; predicate `nrf52_erratas.h` line 12047).

An erase waits for READY up to `GetEraseTimeoutMs()`, which is `pageEraseGuardMs` (1000 ms) for a page in the flash.

**The erase guard is not a datasheet figure.** The local sources give no page-erase time: `nrfx_nvmc.c` line 284 refers to `NVMC_PAGE_ERASE_DURATION_MS`, and no header of the local nrfx defines it. The 1000 ms value is a guard that stops a stuck NVMC, and it is not a timing. Replace it with the Product Specification value of the nRF52840 electrical section before the port relies on the erase timing.

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()` | Checks the region against FICR, then starts the port. Refuses a page size other than 4 KB. |
| `SectorErase()`, `PageErase()`, `StartSectorErase()`, `WaitOperation()` | Erase one page in the region, bounded by the guard. `StartSectorErase()` returns after the erase starts. |
| `WriteData()` | Word writes in the region, word aligned. |
| `Read()` | Reads the memory-mapped flash in the region. |
| `Write(uint16*, uint16)` | `notSupported`: the NVMC has no halfword write. |
| `GetSectorNumber()`, `GetSectorStart()`, `GetSectorSize()` | The page map. |
| `GetProgramUnitBytes()` | 4. |
| `IsOperationBusy()`, `GetStatus()`, `ClearStatusFlags()` | READY. The NVMC has no error flags, so `ClearStatusFlags()` only returns ok. |
| `Lock()`, `Unlock()` | Write enable and read-only of the NVMC `CONFIG`. The unlock keys are not used. |
| `MassErase()` | `notSupported` (`ERASEALL` is not used). |
| `ReadOptionBytes()`, `WriteOptionBytes()`, read protection | `notSupported`. The protection is APPROTECT in the UICR, which the port does not read or write. `IsReadProtected()` reports false. |
| `Deinitialization()` | Sets the NVMC to read-only. |

## Using InternalFlash

`InternalFlash<FlashAdapterNRF52>` runs on the adapter. It calls `SetParameters()` through `Init()`, and it refuses a region that starts below `protectedEnd`. The self-test puts the store at 0xEA000 with `protectedEnd` at 0xEA000, two 4 KB pages, and `KeyValueStore` writes, re-mounts and reads back over it.

## SoftDevice

With a SoftDevice enabled, the SoftDevice owns the NVMC for its own writes. Writes and erases of the application's code flash go through the SoftDevice's API, not this adapter:

- `sd_flash_write()` writes words, and `sd_flash_page_erase()` erases a page. Both are asynchronous: they return at once and report completion with `NRF_EVT_FLASH_OPERATION_SUCCESS` or `NRF_EVT_FLASH_OPERATION_ERROR` through the SoftDevice event.
- The SoftDevice's own flash use (bonding, its stored data) takes the NVMC too, so a direct NVMC write during a SoftDevice operation can conflict with it.

This port does not implement the `sd_*` paths and does not check whether a SoftDevice runs. The API names and the event names are from the SoftDevice API reference, which is not in the local sources: check them against the SoftDevice version used.

## Errata

| Erratum | Effect | Citation |
|---------|--------|----------|
| 233 | Decides READY or READYNEXT for a word write | `nrfx_nvmc.c` 186 to 197; `nrf52_erratas.h` 12047 |
