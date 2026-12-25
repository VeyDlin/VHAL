# FlashAdapter

Abstract adapter for internal flash memory. Provides read, write, erase operations and read protection management for the MCU's embedded flash.

Header: `#include <Adapter/FlashAdapter.h>`

## Template Parameter

```cpp
template<typename HandleType>
class FlashAdapter : public IAdapter;
```

## Parameters

```cpp
struct Parameters {
    uint32 startAddress = 0;
    uint32 endAddress = 0;
};
```

## Enums

| Enum | Values | Description |
|------|--------|-------------|
| `FlashProtectionLevel` | `Level0` (no protection), `Level1` (partial), `Level2` (permanent), `Unknown` | Read protection levels |

## API

### Access Control

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(const Parameters&)` | `ResultStatus` | Set flash address range |
| `Unlock(uint32 key1, uint32 key2)` | `ResultStatus` | Unlock flash for write/erase |
| `Lock()` | `ResultStatus` | Lock flash (prevent write/erase) |

### Read / Write / Erase

| Method | Return | Description |
|--------|--------|-------------|
| `Read(const uint8* address, std::span<uint8> data)` | `ResultStatus` | Copy `data.size()` bytes from `address`; `readError` on an ECC double error (G0, G4) |
| `Write(uint16* address, uint16 data)` | `ResultStatus` | Write halfword |
| `WriteData(uint32* address, const void* data, size_t size)` | `ResultStatus` | Write arbitrary data block |
| `PageErase(uint8* address)` | `ResultStatus` | Erase a flash page: `StartSectorErase` then `WaitOperation` |
| `SectorErase(uint32 sectorNumber)` | `ResultStatus` | Erase a flash sector: `StartSectorErase` then `WaitOperation` |
| `MassErase()` | `ResultStatus` | Erase entire flash |
| `StartSectorErase(uint32 sectorNumber)` | `ResultStatus` | Start an erase and return; the part is busy until `WaitOperation` ends it |
| `WaitOperation(uint32 timeoutMs)` | `ResultStatus` | Wait up to `timeoutMs` for the started erase; `timeout` if it has not ended |
| `IsOperationBusy()` | `bool` | True while an erase or program runs |
| `GetSectorNumber(uint32 address)` | `uint32` | Sector or page index of an address; `NoSector` when the address is not in the map |
| `GetSectorStart(uint32 sectorNumber)` / `GetSectorSize(uint32 sectorNumber)` | `uint32` | Device address and size of a sector or page |
| `GetEraseTimeoutMs(uint32 sectorNumber)` | `uint32` | Datasheet maximum of the erase, in milliseconds |
| `HandleNmi()` (G0, G4, static) | `bool` | Called from the NMI handler; true when the NMI was a double ECC error, which it clears |
| `GetParameters()` | `const Parameters&` | The parameters the port holds, so a caller changes one field and sets them again |
| `GetProgramUnitBytes()` | `uint32` | The write unit at the current program parallelism: F4 4, 2 or 1 by supply, G0 and G4 8; 0 when an F4 has no supply |

`Parameters` has `supplyMv`, the VDD supply in millivolts. F4 reads it: 2700 to 3600 mV is x32 (4-byte unit), 2100 to 2699 mV x16, 1700 to 2099 mV x8 (RM0383 section 3.5.2, Table 6). A missing or out-of-range supply refuses `SetParameters` with `invalidParameter` and changes nothing, and an F4 erase, program or mass erase refuses until the supply is given. The erase bound of an F4 sector follows the PSIZE (DS10314 Table 45, tERASE): at x32 500, 1100 and 2000 ms for 16, 64 and 128 KB; at x16 600, 1400 and 2600 ms; at x8 2400, 4000 and 16000 ms.

Erase bounds of the other families: F1 page erase 40 ms on the medium density (DS5319 Table 28; the other densities are not checked, see the F1 page), F1 program 1 ms (tprog 70 us). G0 page erase 40 ms (DS12232 Table 44, tERASE 40.0 ms), G4 page erase 25 ms (DS12288 Table 47, tERASE 24.47 ms). The program bound is 2 ms on F4, G0 and G4, the datasheet maximum of one unit rounded up (F4 100 us at x16 and x32, 800 us at x8; G0 125 us; G4 83.35 us).

### Status

| Method | Return | Description |
|--------|--------|-------------|
| `GetStatus()` | `ResultStatus` | Get flash operation status |
| `ClearStatusFlags()` | `ResultStatus` | Clear error/status flags |

### Option Bytes

| Method | Return | Description |
|--------|--------|-------------|
| `ReadOptionBytes()` | `Result<uint32>` | Read option byte register |
| `WriteOptionBytes(uint32)` | `ResultStatus` | Write option bytes |
| `UnlockOptionBytes()` | `ResultStatus` | Unlock option bytes for modification |
| `LockOptionBytes()` | `ResultStatus` | Lock option bytes |
| `IsOptionBytesLocked()` | `bool` | Check if option bytes are locked |

### Read Protection

| Method | Return | Description |
|--------|--------|-------------|
| `IsReadProtected()` | `bool` | Check if flash is read-protected |
| `GetReadProtectionLevel()` | `uint8` | Get raw protection level value |
| `GetProtectionLevel()` | `FlashProtectionLevel` | Get protection as enum |
| `SetReadProtectionLevel(FlashProtectionLevel)` | `ResultStatus` | Set protection level |
| `DisableReadProtection()` | `ResultStatus` | Remove read protection (Level0) |

## Deinitialization on F4

`Deinitialization()` waits up to the longest erase for a running erase or program to end, then clears the interrupt enables (EOPIE, ERRIE) of the control register and locks it. The wait states and the caches in `ACR` stay as they are, because the code that runs from the flash depends on them. The parallelism is forgotten, as in a fresh adapter, and the next `SetParameters()` sets it again. The clock and the BSP's flash setup stay with the BSP's `afterPeripheryDeinitialization`. A failing before-hook changes nothing. After a successful call, the operations that return a status return `noInit` until the next `SetParameters()`. The destructor turns an initialized port off.

## Deinitialization on G0

`Deinitialization()` waits for a running page erase to end (up to the mass-erase bound, 1000 ms), which restores the caches the erase held off, and then locks the control register `FLASH_CR`. There is no `LL_FLASH_DeInit` on this family, and the adapter enables no flash interrupt, so nothing else is turned off. The wait states (`FLASH_ACR.LATENCY`) and the instruction cache enable stay as they were, because the BSP sets the wait states for its clock and the code that runs from flash depends on the cache. A timeout while the erase runs changes nothing. A failing before-hook changes nothing. After a successful call, the operations that return a status return `noInit` until the next `SetParameters()`. The destructor turns an initialized port off.

## Deinitialization on G4

`Deinitialization()` waits for a running erase to end, within the page erase bound (25 ms). A wait that times out, or an erase that reports an error, is returned and leaves the state as it was. The interrupt enables EOPIE and ERRIE of `FLASH_CR` are cleared (`stm32g431xx.h`), and the register is locked. The wait states (`ACR.LATENCY`) and the caches (`ACR.ICEN` and `ACR.DCEN`) are left as they are: the BSP sets the wait states for its clock, and the caches belong to the core. Nothing is reset through RCC, because the flash interface has no clock or reset of its own. The stored parameters are kept. A failing before-hook changes nothing. After a successful call, the operations that return a status, `Read()` and `WriteData()` among them, return `noInit` until the next `SetParameters()`. The destructor turns an initialized adapter off.

## Deinitialization on ENS 001

`Deinitialization()` clears the interrupt enables of the controller (`MTP_IER`) and locks the control register (`MTP_CR`) with the clock setting that `Initialization()` wrote, the same value `Lock()` writes. The device header names no reset of the controller, and its erases complete before the call returns, so nothing else is stopped. The sector lock register (`MTP_ACLR`) and the stored parameters stay as they were. A failing before-hook changes nothing. After a successful call, the operations that return a status return `noInit` until the next `SetParameters()`. The destructor turns an initialized port off.

## Code Location and Timing

- On the STM32G4 adapter, erase and program are polled. The FLASH interrupt is not used, and each call returns when the operation is done or its timeout has passed.
- While a bank is erased or programmed, a read of that bank waits until the operation ends. On a single-bank part (STM32G431) every read of the flash waits, so the CPU stalls for up to one operation, and the interrupts wait with it. Nothing is corrupted. Code that calls `PageErase()`, `MassErase()` or `WriteData()` can therefore run from flash.
- Run that code from RAM only when the interrupt latency during the operation matters. On dual-bank parts, read-while-write runs the code from the other bank instead.
- The STM32G4 adapter bounds a double-word program at 10 ms and a page erase at 100 ms, and it fails the call past the bound. The bounds are not measured times. The times on a given board are to be measured.

## BSP Configuration Example

```cpp
// Bsp.h
class Bsp {
public:
    static AFlash flash;
};

// Bsp.cpp
AFlash Bsp::flash = { FLASH };
```

## Usage Example

```cpp
// Store calibration data in last flash page
Bsp::flash.Unlock(FLASH_KEY1, FLASH_KEY2);
Bsp::flash.PageErase(reinterpret_cast<uint8*>(0x0800F800));
Bsp::flash.WriteData(
    reinterpret_cast<uint32*>(0x0800F800),
    &calibrationData,
    sizeof(calibrationData)
);
Bsp::flash.Lock();
```

> **Warning:** `FlashProtectionLevel::Level2` is **permanent** and cannot be downgraded. Use with extreme caution.
