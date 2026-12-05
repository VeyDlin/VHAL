# RegisterScript

Header: `#include <Utilities/Data/RegisterMap/RegisterScript.h>`

A register sequence as a `constexpr` byte stream in flash. [RegisterScriptRun](../../../Drivers/Interface/RegisterBus/RegisterScriptRun)
runs it; this page builds it. The stream starts with four head bytes: the device (7-bit I2C address), the table, and the length of
the rest little-endian. Each row starts with a kind byte: the op in bits 7-4, the image bit at 3, the poll interval at 2, the value
width at 1 (0 for 8 bits, 1 for 16) and the address width at 0.

```cpp
#include <Utilities/Data/RegisterMap/RegisterScript.h>

constexpr RegisterScript<41> Camera = RawScript<0x3C, 16, 8>()
	.Pairs({
		{ 0x0103, 0x01 },
		{ 0x0100, 0x00 },
		{ 0x3008, 0x82 },
		{ 0x3103, 0x11 },
		{ 0x3017, 0xFF }
	})
	.Delay(10)
	.Pairs({
		{ 0x3018, 0xFF },
		{ 0x3034, 0x1A },
		{ 0x3035, 0x21 },
		{ 0x3036, 0x69 },
		{ 0x3037, 0x13 }
	})
	.Build();
```

The raw builder takes the widths once, so a vendor export's `{ address, value }` pairs are pasted as they are. The declared
`RegisterScript<N>` is the stream's length; the builder checks it against the rows, so a changed row fails to compile until `N` is
updated. The values are big-endian.

## The typed builder

`ScriptBuilder` takes each row's descriptor as a template argument, so the row's device, table, widths and access are checked when
the script is built. The value is written in the descriptor's byte order.

```cpp
constexpr auto Config = RegisterDescriptor<uint8>(0x68, 0x1A).ReadWrite();

constexpr RegisterScript<7> Init = ScriptBuilder<0x68, RegisterTable::Holding>()
	.Write<Config>(0x03)
	.Build();
```

The builder's rows are `Write`, `WriteFromSlot`, `WriteVerified`, `WriteVerifiedFromSlot`, `Expect`, `Modify`, `Delay`, `Poll`,
`PollEvery`, `BurstRead`, `BurstReadToRun`, `BurstWrite`, `Bank` and `Pairs`. A row that reads a read-to-clear register is refused:
the read would change the value the sequence tests.

## Rows

A row's size comes from its kind. The widths are 8 or 16 bits; a slot or run index is one byte; a mask has the value's width.

| Row | Bytes |
|---|---|
| `Write`, constant (kind, address, value) | 3, 4 or 5 |
| `Write`, from a slot (kind, address, slot) | 3 or 4 |
| `WriteVerified` (kind, address, value or slot, mask) | 4 to 7 |
| `Expect`, `Modify` (kind, address, value and mask) | 4, 5 or 7 |
| `Delay` (kind, 16-bit ms) | 3 |
| `Poll` (kind, address, value, mask, 16-bit timeout) | 6, 7 or 9; +2 with an interval |
| `BurstRead` into a span (kind, address, count) | 3 or 4 |
| `BurstRead` into an image run (kind, address, count, run) | 4 or 5 |
| `BurstWrite` (kind, address, count, data) | 3 + count or 4 + count |
| `Bank` (kind, bank register, value) | 3, 4 or 5 |
| `WriteList` (kind, count, pairs) | 2 + 2n, 2 + 3n or 2 + 4n |

```cpp
constexpr uint16 VendorOps = (1u << 9) | (1u << 4);
static_assert(OpsOf(Camera) == VendorOps);
```

`OpsOf(script)` is the set of ops the script uses, one bit each; it is the template argument of `RunScript`, so an op the script does
not use is not compiled into the instance. `UsesImageOf(script)` is true when a row reads an image slot or writes an image run.

## Compile-time rules

| Rule | Message |
|---|---|
| The declared size is not the row count | `RegisterScript: the declared size does not match the rows` |
| The script is larger than the builder's capacity | `RegisterScript: the script is larger than its builder capacity` |
| Device address above 7 bits | `RegisterScript: device address must be 7 bits` |
| Address or value width not 8 or 16 | `RegisterScript: the address width is 8 or 16 bits`, `RegisterScript: the value width is 8 or 16 bits` |
| A raw pair does not fit its widths | `RegisterScript: the address does not fit the address width`, `RegisterScript: the value does not fit the value width` |
| A typed row's device or table differs from the script's | `RegisterScript: the row device does not match the script`, `RegisterScript: the row table does not match the script` |
| A typed row's value is wider than 16 bits | `RegisterScript: a value is 8 or 16 bits` |
| A typed row's address does not fit its address width | `RegisterScript: the row address does not fit the address width` |
| A write to a read-only register | `RegisterScript: a read-only register cannot be written` |
| A read of a write-only register | `RegisterScript: a write-only register cannot be read by this step` |
| A read-compare step on a read-to-clear register | `RegisterScript: a read-to-clear register cannot be read by this step` |
| More than 255 pairs in a write list | `RegisterScript: a write list is at most 255 pairs` |
| More than 255 bytes in a burst | `RegisterScript: a burst is at most 255 bytes` |

The builder's capacity is a template parameter, 1024 bytes by default; the resulting `RegisterScript<N>` holds only the used bytes.
