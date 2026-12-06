# InternalFlash

`InternalFlash<AdapterType>` is the MCU's own flash as an `IRawFlash`, over one region of a port FLASH adapter (`FLASHAdapterF1`, `FLASHAdapterF4`, `FLASHAdapterG0`, `FLASHAdapterG4`). A device with a file system or the DFU target reads and writes its program flash through the same contract as a NOR chip, without knowing the part.

## Region

`Init(adapter, region, protectedEnd, key1, key2)` takes a `FlashRegion { start, size }` in device addresses. Init refuses, before it touches the adapter, a region that:

| Check | Refused as |
|-------|-----------|
| `size` is zero, or the region runs past the 32-bit address space | `invalidParameter` |
| `start` is below `protectedEnd` (the code) | `invalidParameter` |
| `start` is not a sector or page boundary, or `size` is not a whole number of units | `invalidParameter` |
| the units are not all of one size | `invalidParameter` |
| a unit is not a multiple of the write unit | `invalidParameter` |

`key1` and `key2` unlock the flash for each program and each erase, and are locked again after it.

## Geometry

| Field | Value |
|-------|-------|
| `capacity` | the region size |
| `programSize`, `eraseSize` | the erase unit of the region (sector, or page on G0 and G4) |
| `writeUnit` | `GetProgramUnitBytes()` of the adapter: on F4 it follows the supply (4 bytes at 2.7 to 3.6 V, 2 at 2.1 to 2.7 V, 1 at 1.7 to 2.1 V, RM0383 section 3.5.2 Table 6); 2 on F1 (one half-word); 8 on G0 and G4 (one double word) |
| `rewrite` | `clearBits` on F4 (a program ANDs into the old data); `once` on F1, G0 and G4 (a unit that is not erased refuses a program, unless it is all zero) |

On F4 the supply is given in the adapter's parameters (`supplyMv`) before `Init`. `Init` keeps those parameters and changes only the region, so a missing or out-of-range supply makes `Init` return `invalidParameter`.

Before `Init` the geometry is all defaults, and every operation returns `noInit`.

## Operations

- **Read**: `CheckRange`, then the adapter's `Read`. On G0 and G4 a double ECC error on the read returns `readError`.
- **Program**: the address and the size must be whole write units, and the program must stay inside one erase unit. A unit that is written in pieces is refused, because a part that refuses a second program would be left with a partly written unit. Program waits for the write before it returns, so `WaitReady` has nothing to end. On F4 the unit-by-unit write is host-untested: the host's pointers can sit above the 32-bit region, so the board check alone covers it.
- **Erase**: the address must start an erase unit. `Erase` starts the erase, records the start time, and returns. `WaitReady(timeoutMs)` ends it. The erase has its datasheet maximum of that sector from its start in all: each wait is cut to what is left of that, and once it is spent `WaitReady` returns `timeout` at once. Caches stay off on G0 and G4 until the erase has ended.
- **EraseAll** is `notSupported`: the device's full flash is not the region's to erase. **Identify** is `notSupported`: the MCU has no identity to read through this path.

## NMI

`InternalFlash<A>::HandleNmi()` forwards to the adapter's `HandleNmi()`. Call it first from the BSP's `NMI_Handler`: it returns true when the NMI was a double ECC error of the flash, and clears the flag. A NMI that is not the flash's stays fatal. Families without ECC do not have the hook and the call does not compile.

## Adapter

An adapter type must provide `SetParameters`, `Unlock`, `Lock`, `Read(const uint8*, std::span<uint8>)`, `WriteData`, `StartSectorErase`, `WaitOperation`, `IsOperationBusy`, `GetSectorNumber`, `GetSectorStart`, `GetSectorSize`, `GetEraseTimeoutMs`, `GetProgramUnitBytes()`, `GetParameters()`, `NoSector` and `ProgramOnce`. See [FLASHAdapter](../../../../Periphery/Adapter/FLASHAdapter.md).

## Example

A port adapter with 1 KiB sectors and 4-byte write units, reduced to the members `InternalFlash` calls. The real ports are `FLASHAdapterF4`, `FLASHAdapterG0` and `FLASHAdapterG4`.

```cpp
#include <Drivers/Memory/RawFlash/InternalFlash.h>
#include <span>

struct DemoPortFlash {
	struct Parameters {
		uint32 startAddress;
		uint32 endAddress;
	};

	static constexpr uint32 NoSector = 0xFFFFFFFFU;
	static constexpr uint32 ProgramUnitBytes = 4;
	static constexpr bool ProgramOnce = false;

	Parameters parameters{};

	const Parameters& GetParameters() const {
		return parameters;
	}

	uint32 GetProgramUnitBytes() const {
		return ProgramUnitBytes;
	}

	ResultStatus SetParameters(const Parameters&) {
		return ResultStatus::ok;
	}

	ResultStatus Unlock(uint32, uint32) {
		return ResultStatus::ok;
	}

	ResultStatus Lock() {
		return ResultStatus::ok;
	}

	ResultStatus Read(const uint8*, std::span<uint8>) {
		return ResultStatus::ok;
	}

	ResultStatus WriteData(uint32*, const void*, size_t) {
		return ResultStatus::ok;
	}

	ResultStatus StartSectorErase(uint32) {
		return ResultStatus::ok;
	}

	ResultStatus WaitOperation(uint32) {
		return ResultStatus::ok;
	}

	bool IsOperationBusy() {
		return false;
	}

	uint32 GetSectorNumber(uint32 address) {
		if (address < 0x08000000U || address >= 0x08010000U) {
			return NoSector;
		}

		return (address - 0x08000000U) / 1024;
	}

	uint32 GetSectorStart(uint32 sectorNumber) {
		return 0x08000000U + sectorNumber * 1024;
	}

	uint32 GetSectorSize(uint32) {
		return 1024;
	}

	uint32 GetEraseTimeoutMs(uint32) {
		return 10;
	}
};

DemoPortFlash demoPort;
InternalFlash<DemoPortFlash> demoFlash;

// The region starts at 0x08008000, above the code that ends at 0x08008000, and covers 8 sectors of 1 KiB.
ResultStatus OpenRegion() {
	return demoFlash.Init(demoPort, { 0x08008000U, 0x2000U }, 0x08008000U, 0x45670123U, 0xCDEF89ABU);
}
```
