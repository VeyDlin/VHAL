# OpampAdapter

Abstract adapter for on-chip operational amplifiers. It runs the amplifier as a voltage follower, as a standalone amplifier, or as a programmable gain amplifier. The inputs, the gains and the output routes differ from chip to chip, so each port names them as its own option constants. The contract has no interrupt and no callbacks.

Header: `#include <Adapter/OpampAdapter.h>`

## Template Parameter

```cpp
template<typename HandleType>
class OpampAdapter : public IAdapter;
```

`HandleType` is the amplifier register structure, `OPAMP_TypeDef` on the STM32 G4 port. The constructor takes the amplifier: `OpampAdapter(HandleType *opamp)`.

## Option Types

| Type | Base | Description |
|------|------|-------------|
| `InputPlusOption` | `IOption<uint32>` | Non-inverting input source |
| `InputMinusOption` | `IOption<uint32>` | Inverting input source |
| `GainOption` | `IOption<uint32>` | Gain of the programmable gain amplifier. On the G4 port the inverting gains carry an extra flag bit that is never written to the register |

The port defines the values of these options as named constants.

## Enums

| Enum | Values | Description |
|------|--------|-------------|
| `Mode` | `Standalone` | Both inputs and the feedback network are external pins |
| `Mode` | `Follower` | Unity-gain buffer. The output is fed back to the inverting input inside the chip |
| `Mode` | `ProgrammableGain` | The gain is set by the internal resistor network (`GainOption`). The inverting input is internal or a filter pin |

## Parameters

```cpp
struct Parameters {
    Mode mode = Mode::Follower;
    InputPlusOption inputPlus = {};
    InputMinusOption inputMinus = {};
    GainOption gain = {};
    bool internalOutput = false;
    bool highSpeed = false;
};
```

| Field | Default | Description |
|-------|---------|-------------|
| `mode` | `Follower` | Operating mode, see Enums |
| `inputPlus` | no default | Non-inverting input |
| `inputMinus` | no default | Inverting input. Used in `Standalone`, and in `ProgrammableGain` with an external filter pin. Ignored in `Follower` |
| `gain` | no default | Gain. Used in `ProgrammableGain` only |
| `internalOutput` | `false` | Routes the output to the ADC inside the chip. The G4 port sets the internal output route from this flag |
| `highSpeed` | `false` | Higher bandwidth and slew rate at a higher supply current. Used where the port has the power mode |

## API

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(Parameters val)` | `ResultStatus` | Applies the parameters with the amplifier disabled. Call `Enable()` afterwards |
| `GetParameters()` | `const Parameters&` | The stored parameters |
| `Enable()` | `ResultStatus` | Enables the amplifier and waits for its startup time |
| `Disable()` | `ResultStatus` | Disables the amplifier |
| `SetGain(GainOption gain)` | `ResultStatus` | Changes the gain while the amplifier runs. Works in `ProgrammableGain` only |
| `Calibrate()` | `ResultStatus` | Trims the input offset of both input pairs. Takes a few milliseconds. Thread context only |
| `Deinitialization()` | `ResultStatus` | Resets the amplifier. See [Deinitialization](#deinitialization) |

## Statuses

| Operation | Status | Meaning |
|-----------|--------|---------|
| `SetParameters()` | `ok` | The parameters are applied. The amplifier is left disabled |
| | `notReady` | The SYSCFG clock is off. The registers are behind that clock |
| | `accessError` | The amplifier is locked, so its registers do not accept writes |
| | `invalidParameter` | `Standalone` has no inverting input (`inputMinus` is `NotConnected`), or `ProgrammableGain` has an inverting gain and no inverting input |
| | other | The status of the `beforePeripheryInitialization` hook is returned as it is |
| `Enable()` | `ok` | The amplifier is enabled. When it was already enabled, nothing changes. Otherwise the call waits for the startup time of the amplifier |
| | `noInit` | The adapter is deinitialized |
| | `notReady` | The SYSCFG clock is off |
| | `accessError` | The amplifier is locked |
| `Disable()` | `ok` | The amplifier is disabled |
| | `noInit` | The adapter is deinitialized |
| | `notReady` | The SYSCFG clock is off |
| | `accessError` | The amplifier is locked |
| `SetGain()` | `ok` | The gain changed, and the new gain is stored |
| | `noInit` | The adapter is deinitialized |
| | `notReady` | The mode is not `ProgrammableGain`. This is checked before the clock. Then the SYSCFG clock is checked, and it can return `notReady` too |
| | `accessError` | The amplifier is locked |
| | `invalidParameter` | The new gain changes the sign of the gain (inverting or not), or the filter mode. Those changes need `SetParameters()` |
| `Calibrate()` | `ok` | The calibration ran. The port does not check the result of the trim search, so a failed search is not reported |
| | `noInit` | The adapter is deinitialized |
| | `notReady` | The SYSCFG clock is off |
| | `accessError` | The amplifier is locked |

`notSupported` is not returned on the G4 port, because the port trims the offset. The contract allows it for ports without trimming.

`Calibrate()` runs with the amplifier disabled, and it leaves the amplifier disabled. The trim values stay in the register until the next reset. Each step of the search waits 2 ms (`OffsetTrimDelayMs`).

After a successful `Deinitialization()`, `Enable()`, `Disable()`, `SetGain()` and `Calibrate()` return `noInit` until the next successful `SetParameters()`.

## Callbacks

The contract has no callbacks and no setters. The amplifier has no interrupt line, so the contract has no `IrqHandler()`.

## Deinitialization

`Deinitialization()` runs the before-hook first. A non-`ok` status is returned with nothing changed. The port then checks the SYSCFG clock. When the clock is off, the call returns `notReady` before any register write. Otherwise it calls `LL_OPAMP_DeInit()`, which resets the registers of this amplifier. The port comment names the control register and the timer-controlled mux register.

The vendor call refuses while the amplifier is locked. The port then returns `error`, the state stays initialized, the registers are unchanged and the after-hook does not run.

The port does not mask an interrupt, because the amplifier has no interrupt line. The SYSCFG clock and the pins stay with the BSP, in `afterPeripheryDeinitialization`. The destructor calls `Deinitialization()` only for an initialized adapter.

## Ports

| Family | Class | Port page |
|--------|-------|-----------|
| STM32 G4 | `OpampAdapterG4` | [OpampAdapterG4](Port/STM32/G4/OpampAdapterG4.md) |

The G4 port needs these from the BSP:

- The SYSCFG clock (`LL_APB2_GRP1_PERIPH_SYSCFG`). Every register write returns `notReady` without it.
- The pins of `VINP`, `VINM` and the output, in analog mode.
- A running system delay. `Enable()` and `Calibrate()` use `System::DelayUs` and `System::DelayMs`.
- The instance. The G431 has OPAMP1 to OPAMP3, and the G474 has OPAMP1 to OPAMP6. The CMSIS device header defines which ones exist.

The G4 port defines these option constants. The names are the ones the port header uses:

- `InputPlus`: `Io0`, `Io1`, `Io2`, `Io3` and `Dac`. `Dac` and `Io3` share one register code. The port header says to pick one by the instance: `Dac` (the internal DAC) on OPAMP1 and OPAMP3 to OPAMP6, and `Io3` on OPAMP2. The port header lists the pin behind each code per instance.
- `InputMinus`: `Io0`, `Io1` and `NotConnected`. `NotConnected` is valid for the follower and the non-inverting gains only.
- `Gain`: `Gain2` to `Gain64` for non-inverting gains, `InvertingGain1` to `InvertingGain63` for inverting gains, and the filter modes `FilterIO0`, `FilterIO0Bias` and `FilterIO0Io1Bias`.

The ENS programmable gain amplifier is named in the contract header comment. No ENS port of this contract exists in this tree.
