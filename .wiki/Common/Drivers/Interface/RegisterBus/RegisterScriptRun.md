# RegisterScriptRun

Header: `#include <Drivers/Interface/RegisterBus/RegisterScriptRun.h>`

The interpreter of a [RegisterScript](../../../Utilities/Data/RegisterMap/RegisterScript). The bus and the image are type-erased, so
one body serves every bus and every image. The body is a template on the set of ops the script uses and on whether it reads the
image: a program links only the ops its scripts use.

```cpp
#include <Drivers/Interface/RegisterBus/RegisterScriptRun.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>

constexpr RegisterScript<7> Script = RawScript<0x68, 8, 8>()
	.Write(0x10, 0x5A)
	.Build();

Bus bus;
RegisterFailure failure = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), RegisterImageView{});
```

`RefOf(bus)` makes the `RegisterBusRef` the interpreter uses: two function pointers taken from the bus's `ReadRegs` and `WriteRegs`.
Every bus that meets the [`RegisterBus`](../../../Utilities/Data/RegisterMap/RegisterBus) concept works without a change. The cost is
one indirect call per bus access; a bus transaction takes far longer, so the cost is flash, not time.

## The image

A script that reads an image slot or writes an image run passes the image's view. A view also carries the caller's span for a
`BurstRead` that targets a span instead of an image run:

```cpp
Image image{};
std::array<uint8, 8> scratch{};
RegisterFailure failure = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), image.View(scratch));
```

A view with no image and no buffer is enough for a script that only writes and delays: `RegisterImageView{}`.

## Failure

A pass returns `{ index = row count, pair = 0, status = ok }`. A failure returns the row's index, the index of the failing pair
inside a write list, and the status. A malformed stream is `invalidParameter` before any row, or `invalidData` at the row that runs
past the end.

## Size

An instance is one body per `(OpMask, UsesImage)`. On a Cortex-M0+ at `-Os`, with the bus and System calls subtracted:

| Instance | Text |
|---|---:|
| `Write`, one row | 124 |
| `Write` and `Delay` | 306 |
| `WriteList` and `Delay` (a vendor table) | 413 |
| all ten ops | 1573 |
| `Write` from an image slot | 204 |
| `BurstRead` into an image run | 390 |

The row data is part of each row. A later user of an op set that the program already links pays only the call site; a program that
uses all ten ops pays the full instance, and a vendor table pays only `WriteList` and `Delay`.
