# PowerAdapter

Abstract adapter for chip power management: the low-power modes, the wakeup pins, the reset and wakeup causes, and the supply voltage monitor. The modes differ in detail between chips, so each port names its modes as options. The modes go from the shallowest to the deepest. Sleep stops the core and keeps everything else running. Stop keeps RAM and registers, and execution goes on after the wakeup. Standby and shutdown lose RAM, and the wakeup is a reset.

Header: `#include <Adapter/PowerAdapter.h>`

## Template Parameter

```cpp
template<typename HandleType>
class PowerAdapter : public IAdapter;
```

`HandleType` is the power register structure, `PWR_TypeDef` on every STM32 port. The constructor takes the register structure: `PowerAdapter(HandleType *power)`.

## Option Types

| Type | Base | Description |
|------|------|-------------|
| `ModeOption` | `IOption<uint8>` | A low-power mode of the port, from the port's named constants |
| `WakeupPinOption` | `IOption<uint8>` | A wakeup pin of the port. It is the chip's dedicated wakeup input, not a GPIO number |
| `ThresholdOption` | `IOption<uint8>` | A voltage monitor threshold of the port |

## Enums

| Enum | Values | Description |
|------|--------|-------------|
| `ResetCause` | `PowerOn` | Power-on reset |
| `ResetCause` | `BrownOut` | Brown-out reset. The F1, G0 and G4 ports never return it, see [Reset causes](#reset-causes) |
| `ResetCause` | `Pin` | Reset pin |
| `ResetCause` | `Software` | Software reset |
| `ResetCause` | `IndependentWatchdog` | Independent watchdog reset |
| `ResetCause` | `WindowWatchdog` | Window watchdog reset |
| `ResetCause` | `LowPowerWakeup` | Woke from a mode that loses RAM (standby or shutdown) |
| `ResetCause` | `LowPowerFault` | A reset caused by entering a low-power mode while the option bytes forbid it |
| `ResetCause` | `OptionLoad` | Option bytes loaded. Returned by the G0 and G4 ports only |
| `ResetCause` | `Unknown` | None of the flags is set |
| `Edge` | `Rising`, `Falling` | Edge of a wakeup pin. Not every port accepts both edges |

## Parameters

The contract has no parameters. `SetParameters()` takes an empty `Parameters` structure, and it only runs the port's initialization.

## API

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(Parameters val)` | `ResultStatus` | Runs the port's initialization. The adapter is initialized after `ok` |
| `EnterLowPower(ModeOption mode)` | `ResultStatus` | Enters the mode. Returns after the wakeup for the modes that keep RAM. The modes that lose RAM do not return, because the chip resets on wakeup. Thread context |
| `EnableWakeupPin(WakeupPinOption pin, Edge edge)` | `ResultStatus` | Lets the pin wake the chip on the given edge |
| `DisableWakeupPin(WakeupPinOption pin)` | `ResultStatus` | Stops the pin from waking the chip |
| `GetResetCause()` | `ResetCause` | Why the chip last reset. Read it once, before `ClearResetCause()`. The port reports the most specific cause when the hardware sets several flags |
| `ClearResetCause()` | `void` | Clears the reset flags, so the next reset reports only its own cause |
| `GetWakeupPin()` | `Result<WakeupPinOption>` | The wakeup pin that woke the chip from a mode that loses RAM |
| `EnableVoltageMonitor(ThresholdOption threshold)` | `ResultStatus` | Starts the supply voltage monitor. `onVoltageChange` fires on each crossing of the threshold |
| `DisableVoltageMonitor()` | `ResultStatus` | Stops the voltage monitor |
| `IsVoltageLow()` | `bool` | `true` while the supply is below the threshold. `false` when the monitor is off |
| `IrqHandler()` | `void` | Call from the vector of the voltage monitor (PVD on STM32) |
| `SetOnVoltageChange(handler)` | `void` | Replaces `onVoltageChange`, see [Callbacks](#callbacks) |

## Statuses

| Operation | Status | Meaning |
|-----------|--------|---------|
| `SetParameters()` | `ok` | The port's initialization succeeded |
| | `notReady` | The PWR clock is off (F4, G0 and G4) |
| | other | The status of the `beforePeripheryInitialization` hook is returned as it is |
| `EnterLowPower()` | `ok` | Returned from a mode that keeps RAM. On G0 and G4 every return from the wait in Stop counts as a wakeup, even an early one |
| | `noInit` | The adapter is deinitialized |
| | `invalidParameter` | The mode is not one of the port's modes |
| | `notReady` | A mode other than sleep, while the PWR clock is off (F4, G0 and G4). Sleep needs no PWR clock on these ports |
| | `busy` | A mode that loses RAM returned. The chip did not enter the mode, because a pending interrupt ended the wait first. F1 also returns `busy` before it enters Stop, while an EXTI line or an RTC alarm flag is pending (see the [F1 port page](Port/STM32/F1/PowerAdapterF1.md)) |
| `EnableWakeupPin()` | `ok` | The pin is armed |
| | `noInit` | The adapter is deinitialized |
| | `invalidParameter` | The pin is not a wakeup input of the chip |
| | `notSupported` | `Falling` on F4 and F1, which have only the rising edge for a wakeup pin |
| | `notReady` | The PWR clock is off (F4, G0 and G4) |
| `DisableWakeupPin()` | `ok` | The pin is disarmed |
| | `noInit` | The adapter is deinitialized |
| | `invalidParameter` | The pin is not a wakeup input of the chip |
| | `notReady` | The PWR clock is off (F4, G0 and G4) |
| `GetWakeupPin()` | `ok` | The pin that woke the chip from standby |
| | `noInit` | The adapter is deinitialized |
| | `notAvailable` | The last start was not a wakeup from a mode that loses RAM, or the wakeup came from another source. On F4 it is also returned when an RTC wake flag is set, and when more than one pin is armed, because the shared flag cannot name the pin |
| `EnableVoltageMonitor()` | `ok` | The monitor runs, and the PVD output is routed to its interrupt |
| | `noInit` | The adapter is deinitialized |
| | `invalidParameter` | F4: the threshold has bits outside the level field. G0: the threshold index is beyond its table |
| | `notReady` | The PWR clock is off (F4, G0 and G4) |
| | `notSupported` | G0 chips without a PVD |
| `DisableVoltageMonitor()` | `ok` | The monitor is stopped |
| | `noInit` | The adapter is deinitialized |
| | `notSupported` | G0 chips without a PVD |

`GetResetCause()`, `ClearResetCause()` and `IsVoltageLow()` have no status and are not refused after `Deinitialization()`. `ClearResetCause()` clears the reset flags in RCC without the PWR clock. It clears the standby and the wakeup flags in PWR only when the PWR clock is on. `IsVoltageLow()` returns `false` while the monitor is off. On G0 it also returns `false` without the PWR clock, because the register read sees no flag.

On the F4, G0 and G4 ports, `DisableVoltageMonitor()` does not check the PWR clock. Its register writes are dropped while the clock is off, and the call still returns `ok`.

After a successful `Deinitialization()`, `EnterLowPower()`, `EnableWakeupPin()`, `DisableWakeupPin()`, `GetWakeupPin()`, `EnableVoltageMonitor()` and `DisableVoltageMonitor()` return `noInit` until the next successful `SetParameters()`.

## Callbacks

| Callback | Type | Description |
|----------|------|-------------|
| `onVoltageChange` | `Callback::Function<void(bool low)>` | Runs in interrupt context on each crossing of the threshold. `low` is `true` when the supply fell below the threshold, and `false` when it rose above it again |

The callback is a `Callback::Function`. A stored lambda holds at most two pointers' worth of trivially copyable state. See [IAdapter](IAdapter.md#callbacks).

Replace the callback while its interrupt may run with `SetOnVoltageChange(handler)`. See [Changing a callback while its interrupt may run](IAdapter.md#changing-a-callback-while-its-interrupt-may-run).

On the F4, G0 and G4 ports `IrqHandler()` returns if the EXTI line 16 flag is not pending. Otherwise it clears the flag first and then calls the callback with `IsVoltageLow()`. The flag is cleared before the level is read, so a crossing after the clear raises a new interrupt instead of being lost.

## Modes, Pins and Thresholds per Port

| Port | Modes | Wakeup pins | Thresholds |
|------|-------|-------------|-----------|
| F4 | `Sleep`, `StopMainRegulator`, `StopLowPowerRegulator`, `Standby` | `WKUP1` (PA0). `WKUP2` and `WKUP3` on the chips that define the second and third EWUP bit. Rising edge only | `V2_2` to `V2_9`, the level of the PLS field |
| G4 | `Sleep`, `Stop0`, `Stop1`, `Standby`, `Shutdown` | `WKUP1` to `WKUP5`, as the chip defines them. Both edges, by the polarity bit | `Level2V0`, `Level2V2`, `Level2V4`, `Level2V5`, `Level2V6`, `Level2V8`, `Level2V9` and `ExternalInput`. `ExternalInput` compares the PVD_IN pin |
| G0 | `Sleep`, `Stop0`, `Stop1`, `Standby`, and `Shutdown` on the chips with LPMS_2 | `WKUP1` to `WKUP6`, as the chip defines them. Both edges, by the polarity bit | `V2_05`, `V2_20`, `V2_36`, `V2_52`, `V2_64`, `V2_81` and `V2_91`. Each name is the falling level. The rising level is 0.1 V above it |
| F1 | Sleep, Stop with either regulator, and Standby | `WKUP1` (PA0) only. Rising edge only | `V2_2` to `V2_9` |

On G0 and G4, `Sleep` is a value outside the LPMS codes, so it cannot be mistaken for a stop mode.

## Reset Causes

Each port reads the flags in its own order, and it returns the first flag that is set:

- F4: low-power fault, window watchdog, independent watchdog, software, standby wakeup (the standby flag of PWR, which reads as no wakeup while the PWR clock is off), brown-out, power-on, pin.
- G4: low-power fault, window watchdog, independent watchdog, software, option load, standby wakeup, pin, and the power-on flag. The brown-out flag shares the power-on flag in RCC, so the port returns `PowerOn` for it. `BrownOut` is never returned on G4. A brown-out is visible through the voltage monitor only.
- G0: low-power fault, window watchdog, independent watchdog, software, option load, standby wakeup, pin, and the power-on flag. As on G4, `BrownOut` is never returned.
- F1: low-power fault, window watchdog, independent watchdog, software, standby wakeup, power-on, pin. A brown-out reset sets the power-on flag, so it reads as `PowerOn`.

`ClearResetCause()` clears the reset flags in RCC. It clears the standby and wakeup flags in PWR when the PWR clock is on. Read `GetResetCause()` and `GetWakeupPin()` before this call, because the standby flag stays set after a reset.

## BSP Duties

The adapter never configures the RCC clock tree, and it never configures the NVIC or the wakeup pin GPIO. The BSP does these:

- Enable the PWR peripheral clock before the adapter is used. Without it, the calls that touch PWR return `notReady`, except sleep.
- Read `GetResetCause()` and `GetWakeupPin()` after each start, and then call `ClearResetCause()`.
- Configure each wakeup pin as an input before it is armed.
- Enable the PVD interrupt in the NVIC and call `IrqHandler()` from its handler. The vector name depends on the chip. On G4 it is `PVD_PVM_IRQn`, which is shared with PVM1 to PVM4, and this adapter does not handle those four. On G0 it is `PVD_VDDIO2_IRQn` on G0B1 and G0C1, and `PVD_IRQn` on the other G0 parts.
- On G0B1 and G0C1, the VDDIO2 monitor shares the same vector through EXTI line 34. This adapter does not handle that line. Do not enable the VDDIO2 monitor unless the handler clears the line 34 flags on each call.
- On G4, configure the PVD_IN pin as an analog input before `EnableVoltageMonitor()` with `ExternalInput`.
- On G4, call `LL_PWR_DisableUCPDDeadBattery()` early in boot when the application uses USB Type-C or Power Delivery.
- On F4, the BSP arms the EXTI line and the NVIC line of each pin that wakes a Stop, because Stop wakes on EXTI lines only. The adapter arms the pin for standby only. After a Stop the F4 core runs on HSI, and the BSP restarts the clocks it needs.
- On G0 and G4, after `EnterLowPower()` returns from Stop0 or Stop1, the core runs on HSI16, and the BSP restores the system clock.

## Deinitialization

`Deinitialization()` stops what the adapter started, and it leaves the rest of the PWR block alone. The before-hook runs first, and a non-`ok` status is returned with nothing changed. The port then checks the PWR clock. Without the clock, the call returns `notReady` and changes nothing. `LL_PWR_DeInit()` is not called on any port, because it resets the whole PWR block through RCC. That would drop the voltage scaling and the backup-domain access, and the clock tree depends on them. The low-power mode and the voltage scaling stay as they are.

The clock and the NVIC lines stay with the BSP, in `afterPeripheryDeinitialization`. The destructor calls `Deinitialization()` only for an initialized adapter.

### F4

`Deinitialization()` stops the voltage monitor with its EXTI line 16. It calls `DisableVoltageMonitor()`, which runs whether or not this adapter started the PVD. The header comment says that the adapter turns off only what it switched on, but the code stops the PVD in every case. The adapter then clears the wakeup pins it armed, as tracked in its own mask. A pin that the BSP armed stays on.

### G4

`Deinitialization()` stops the voltage monitor with its EXTI line 16, with its interrupt, its rising and falling triggers and its flag. As on F4, it does this whether or not this adapter started the PVD. It then disables the wakeup pins that this adapter enabled, and a pin that the BSP enabled stays on.

### G0

`Deinitialization()` calls `DisableVoltageMonitor()` on chips with a PVD. That stops the PVD and its EXTI line 16, whether or not this adapter started them. It then disables the wakeup pins that this adapter enabled.

### F1

`Deinitialization()` stops the PVD and its EXTI line 16 only when `EnableVoltageMonitor()` started them. It clears the wakeup pin `WKUP1` only when `EnableWakeupPin()` armed it. A PVD or a pin the BSP enabled stays on. The voltage level, the backup-domain bit and the clock tree are not written. See [PowerAdapterF1](Port/STM32/F1/PowerAdapterF1.md).

## Ports

| Family | Port page |
|--------|-----------|
| STM32 F1 | [PowerAdapterF1](Port/STM32/F1/PowerAdapterF1.md) |
| STM32 F4 | No port page yet |
| STM32 G0 | No port page yet |
| STM32 G4 | No port page yet |
| ESP32, ENS | None in this tree |

The header comment names the ESP32 sleep modes and the nRF power block as targets of this contract. No ESP32 or nRF port of it exists in this tree.
