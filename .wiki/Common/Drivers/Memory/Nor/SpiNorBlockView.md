# SPI NOR Block View

A view of a `SpiNor` part whose erase unit is a 32 KB or a 64 KB block, in `Common/Drivers/Memory/Nor/SpiNorBlockView.h`, `SpiNorBlockView<Nor, blockBytes>`. The part keeps its 4 KB sector. The view reports `blockBytes` as the `eraseSize` of its geometry, so a user of `IRawFlash` (the ring store, for one) lays its erase units on the blocks, and each unit is one block erase of the part (52h for 32 KB, D8h or DCh for 64 KB).

Header:

- `#include <Drivers/Memory/Nor/SpiNorBlockView.h>`: the view. It needs no other header of the driver, and a build that does not include it pays nothing.

`blockBytes` is 32768 or 65536, and any other value is a compile error.

```cpp
#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/Nor/IC/W25Q128JV.h>
#include <Drivers/Memory/Nor/SpiNor.h>
#include <Drivers/Memory/Nor/SpiNorBlockView.h>

// Adapter is the port's SPI adapter, or any class with Continuous, WriteArray and ReadArray.
template<typename Adapter>
ResultStatus EraseFirstBlock(Adapter& spi) {
	SpiFlashBus<Adapter> bus(spi);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);

	ResultStatus status = flash.Init();
	if (status != ResultStatus::ok) {
		return status;
	}

	SpiNorBlockView<SpiNor<Address3>, 65536U> view(flash);
	return view.Erase(RawFlashAddress{ 0, 0 });
}
```

The view holds a reference to the part, so the part must outlive it. Init is the part's: until the part is initialised, the view's geometry has capacity 0 and its calls return `noInit`.

## Operations

| Method | Does | Ends with |
|--------|------|-----------|
| `GetGeometry()` | The part's geometry, with `eraseSize` set to `blockBytes` | Returns at once |
| `Erase(address)` | `invalidParameter` when `address.unit` is not a multiple of `blockBytes`, with no command sent. Otherwise `EraseBlock32` (32 KB) or `EraseBlock64` (64 KB) of the part, and the part's answer is returned as it is. A nonzero `address.offset` is `invalidParameter` from the part | `WaitReady` |
| `Read(address, data)`, `Read(uint32, data)` | Forwarded to the part | As the part |
| `Program(address, data)` | Forwarded to the part | `WaitReady` |
| `EraseAll()`, `IsBusy()`, `WaitReady(timeoutMs)`, `Identify(identity)` | Forwarded to the part | As the part |

The part's answers pass through, so `accessError` (a block in the protected region of the block protect bits) and `notSupported` (a 32 KB erase on a 4-byte part, see below) reach the caller unchanged. `ResultStatus` has no `refused` value, so a protected block is `accessError`.

## Limits

- **Only whole blocks.** The view erases one block at a time. The ring store's `Region` counts erase units of the view, that is blocks of the part, so a store over the view starts on a block boundary.
- **Block erase time.** The W25Q128JV's 64 KB erase takes up to 2000 ms, and its 32 KB erase up to 1600 ms (9.6, the `tBE` maxima). `WaitReady` needs a bound of that size, or the caller polls with `IsBusy()`.
- **No 32 KB erase on a 4-byte part.** `SpiNor<Address4>` has no 32 KB opcode, so `Erase` on a 32 KB view returns `notSupported` there. The 64 KB view uses DCh on that part.
- **The part's limits remain.** A stacked part with a protection bit set, or a part with CMP set, refuses the erase in the part's own way (see [SPI NOR Flash](Readme.md)).

## Tests

- `Common/Drivers/Memory/Nor/.test/TestSpiNorBlockView.cpp` (label `NOR`): the geometry before and after `Init`, a 64 KB and a 32 KB erase that blank exactly their block with the 4 KB sectors on both sides untouched, a misaligned address refused with no command sent, the forwarded program, read, `EraseAll` and `IsBusy`, and the part's `noInit` and `accessError` passed through.
- `Common/Utilities/Database/RingStore/.test/TestRingStoreBlockView.cpp` (label `RingStore`): Format, Append across two 64 KB sectors, Mount again, and Find, over the 64 KB view.
