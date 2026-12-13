# GPIOAdapterNRF52

The [GPIO adapter](../../../GPIOAdapter.md) on the nRF52840 GPIO peripheral (P0 and P1).

Header: `#include <Adapter/Port/Nordic/NRF52/GPIOAdapterNRF52.h>`

Class: `GPIOAdapterNRF52`. Alias: `AGPIO`. The adapter has no port type: a pin is its number, `port * 32 + pin` (P0.02 is `2`, P1.15 is `47`). The constructor takes the pin number and an inversion flag:

```cpp
GPIOAdapterNRF52 railEnable(13);
```

The SPI adapter takes its chip select as a `GPIOAdapter<>*`, so a `GPIOAdapterNRF52` can be given to it directly.

## What works

| Method | Notes |
|--------|-------|
| `Initialization()` (Input, Output, OpenDrain, Analog) | Input enables the input buffer with the pull set by `Parameters`. Output sets the pin as an output with the input buffer off. OpenDrain sets S0D1. Analog disconnects the input buffer. Other modes return `notSupported`. |
| `Deinitialization()` | Sets the pin back to an input with no pull and the input buffer disconnected. The OUT bit is left as it is. The other pins are not touched. |
| `GetPinState()` | Reads OUT for an output and IN for an input. |
| `SetPinState()`, `TogglePinState()` | Write OUTSET or OUTCLR, and toggle OUT. |
| `SetDrive(Drive::standard)`, `SetDrive(Drive::high)` | Standard is S0S1, high is H0H1. The drive is written by `Initialization()`, so call `Initialization()` again after a change to a configured pin. OpenDrain ignores it and uses S0D1. |

The speed in `Parameters` is not used: the nRF52 has one drive setting per pin, set by `SetDrive()`.

## Not supported

Pin interrupts (GPIOTE), events, and any mode the table above does not list. These return `notSupported`, and `onInterrupt` is never called.
