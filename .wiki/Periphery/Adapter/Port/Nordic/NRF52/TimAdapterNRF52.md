# TimAdapterNRF52

The [TIM adapter](../../../TimAdapter.md) on the nRF52840 TIMER peripheral: a 32-bit timer with four or six compare channels, periodic and one-shot counting, and update and compare interrupts.

Header: `#include <Adapter/Port/Nordic/NRF52/TimAdapterNRF52.h>`

Class: `TimAdapterNRF52`. Alias: `ATim`. The constructor takes the instance, which is a parameter and has no default:

```cpp
TimAdapterNRF52 timer(NRF_TIMER1);
```

Any of `NRF_TIMER0` to `NRF_TIMER4` works. TIMER0, TIMER1 and TIMER2 have 4 compare channels, and TIMER3 and TIMER4 have 6 (`TIMER0_MAX_SIZE` to `TIMER4_MAX_SIZE` in `nrf52840_peripherals.h`).

## Ownership

The SoftDevice of the BLE stack uses TIMER0 and RTC0, and some PPI channels, so a BLE image must not use them for this adapter. TIMER1 is the usual choice for a non-BLE image. The adapter does not pick an instance for you.

## Clock and prescaler

The timer runs on the 16 MHz clock of the peripheral. `Parameters::prescaler` is the value written to PRESCALER, and the peripheral divides the clock by `2^prescaler`. It is not the divider itself: 0 is 16 MHz, 4 is 1 MHz and 9 is 31.25 kHz, the lowest the register allows. Values above 9 return `invalidParameter`.

The clock division of the common interface is accepted only as 0 or 1 (`ClockDivision::D1`). The TIMER has no clock divider, so any other value returns `notSupported`.

## Counter

The timer is 32 bits wide (BITMODE 32-bit). `Counter::Periodic` clears the counter on compare 0 (SHORTS COMPARE0_CLEAR), so the period is the compare 0 value. `Counter::OneShot` clears and stops the counter on compare 0 (SHORTS COMPARE0_CLEAR and COMPARE0_STOP), so the next `EnableCounter(true)` runs one more period from 0.

Channel 0 holds the period. The update event is the compare 0 event, and the other channels raise output compare events.

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()`, `Initialization()` | Stops the timer, sets the mode, the bit width, the prescaler, the period and the shortcut for the counter mode, then clears the counter. Returns `notSupported` for a clock division above 1, for a repetition counter, and for an output trigger; `invalidParameter` for no channels or a prescaler above 9. |
| `EnableCounter(bool)` | TASKS_START and TASKS_STOP. |
| `SetPeriod(period)` | Writes CC[0]. |
| `SetCompare(channel, value)` | Writes CC[n]. The channel is one of the compare channels of the instance. |
| `SetPrescaler(prescaler)` | Stops and clears the counter, then writes PRESCALER. Call `EnableCounter(true)` afterwards. |
| `GenerateUpdateEvent()` | TASKS_CLEAR. |
| `EnableInterrupt`, `DisableInterrupt`, `SetInterrupt` | INTENSET and INTENCLR for the compare channels: COMPARE[n] is bit 16 + n. |
| `IrqHandler()` | Clears the event, then calls the update callback for compare 0, and the output compare callback for the other channels. |
| `GetCapture(channel)` | TASKS_CAPTURE, then reads CC[n]. |
| `Deinitialization()` | Stops the timer, clears the interrupts, the shortcuts and the events. |
| `OutputCompareInitialization()` | Writes the compare values. Returns `notSupported` for an entry that enables an output pin. |
| `InputCaptureInitialization()` | `notSupported`. |
| `SetChannelsState`, `SetCompareMode` | No effect. The channels have no output pin. |
| `SetDivision()` | Accepts 0 and 1, and `notSupported` for the rest. |
| `BreakAndDeadTimeInitialization()`, `SetDmaRequest()` | `notSupported`. |

## Not implemented: PWM

The PWM output is not implemented here. The adapter's channel model is a compare on the timer with one period. The nRF52840 PWM is a separate peripheral (PWM0 to PWM3), with its own registers, a pin output for each channel, and duty values in a sequence in RAM. The channel model cannot express that, so a PWM user must use the PWM peripheral directly, or add a PWM adapter. The mismatch is recorded here and not patched into this adapter.

## Interrupts

The adapter does not enable the NVIC line. The application enables `TIMER1_IRQn` (or the instance's line) and calls `IrqHandler()` from its `TIMERn_IRQHandler`.

## Errata

The MDK's `nrf52_erratas.h` lists the errata numbers and whether each applies to the nRF52840, but it gives no text for a TIMER anomaly. None of the TIMER errata is handled here. The timer rate and the interval of each prescaler are measured by the board self-test (`.demo/NRF52840`, target `NRF52840TimingTest`).
