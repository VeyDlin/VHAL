# PgaAdapter

Abstract adapter for the ENS-family Programmable Gain Amplifier (PGA). Provides configurable input selection, gain control, and output routing for analog signal conditioning in sensor applications.

Header: `#include <Adapter/Port/ENS/Adapter/PgaAdapter.h>`

## Template Parameter

```cpp
template<typename HandleType>
class PgaAdapter : public IAdapter;
```

`HandleType` — analog control register block (e.g., `CMSDK_ANAC_TypeDef`).

## Option Types

| Type | Base | Description |
|------|------|-------------|
| `NegativeInputOption` | `IOption<uint8>` | Inverting input source |
| `PositiveInputOption` | `IOption<uint8>` | Non-inverting input source |
| `GainOption` | `IOption<uint8>` | Amplifier gain setting |
| `OutputOption` | `IOption<uint8>` | Output routing |

## Parameters

```cpp
struct Parameters {
    NegativeInputOption negativeInput = {};
    PositiveInputOption positiveInput = {};
    GainOption gain = {};
    OutputOption output = {};
};
```

## API

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(Parameters val)` | `void` | Apply PGA configuration |
| `Enable()` | `void` | Enable the amplifier |
| `Disable()` | `void` | Disable the amplifier |

## BSP Configuration Example

```cpp
// Bsp.h
class Bsp {
public:
    static APga pga;
};

// Bsp.cpp
APga Bsp::pga = { CMSDK_ANAC };
```

## Deinitialization on ENS 001

`Deinitialization()` clears the two enable bits of `PGA_CTRL`, as `Disable()` does. The gain and the input selections stay in the register, because they are the stored parameters. The other analog blocks in ANAC are not touched, and the clock gate stays on, because the BSP owns the clock. A failing before-hook changes nothing. `SetParameters()` returns no status; it sets the state to initialized once the configuration is written, so a failing before-hook leaves the state `notInitialized`, and a call after `Deinitialization()` configures the amplifier again. The destructor turns an initialized amplifier off.

## Usage Example

```cpp
Bsp::pga.SetParameters({
    .negativeInput = APga::NegativeInput::Feedback,
    .positiveInput = APga::PositiveInput::SensorInput,
    .gain = APga::Gain::X10,
    .output = APga::Output::ToAdc
});

Bsp::pga.Enable();
```
