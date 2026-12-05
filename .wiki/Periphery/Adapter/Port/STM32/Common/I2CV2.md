# I2CV2

The register driver shared by the [I2C adapter](../../../I2CAdapter.md) of the STM32G0 and STM32G4, the I2C v2 peripheral (RM0444 and RM0440, the I2C section). The code is in `Periphery/Adapter/Port/STM32/Common/I2CV2.h`, with the timing in `Common/I2CV2Timing.h`. The adapters are `I2CAdapterG0` and `I2CAdapterG4`, both `I2CV2<Family>`. A family file supplies the analog filter delay tAF of its part.

## BSP Duties

The adapter does not enable the peripheral clock, select the kernel clock or set the pins. The BSP does these before `SetParameters()`:

- Kernel clock: select the I2C kernel clock in RCC and pass its frequency as the adapter's `busClockHz`. The timing is computed for that frequency. HSI16 (16 MHz) is the default on both parts.
- Peripheral clock: enable the I2C clock in RCC.
- Pins: SCL and SDA in alternate-function open-drain mode, with external pull-ups.
- Interrupts: enable the `I2C_EV` and `I2C_ER` vectors. One vector that calls `IrqHandler()` also works: it dispatches to `IrqErrorHandler()` on BERR, ARLO or OVR, and to `IrqEventHandler()` otherwise.

## Timing Rule

`TIMINGR` is computed, not tabled. `I2CV2Timing::Compute` takes the kernel clock, the speed, the analog filter flag and the digital filter (DNF, 0 to 15), and returns the smallest prescaler whose value meets every condition.

- Bus limits: UM10204 Rev 7.0, Table 10 for tLOW, tHIGH, tSU;DAT and tVD;DAT (Standard: 4.7 us, 4.0 us, 250 ns, 3.45 us; Fast: 1.3 us, 0.6 us, 100 ns, 0.9 us). tr and tf are 1000 ns and 300 ns for Standard, and 300 ns and 300 ns for Fast. tHD;DAT has a minimum of 0.
- Formulas: RM0444 section 32.4.9 for SCLL and SCLH, and section 32.4.5 for SDADEL and SCLDEL.
- Filter delays: the analog filter delay tAF applies when the analog filter is on. The family values are the part datasheets: G4 50 ns to 90 ns, G0 50 ns to 260 ns. The digital filter delay, DNF times tI2CCLK, always applies.
- Synchronisation: each SCL edge takes two I2CCLK, plus tAF (rounded down) and DNF I2CCLK. The period is at least 1 / speed.
- `SetParameters()` returns `ResultStatus::notSupported` when no prescaler meets every condition. At 16 MHz Fast mode with DNF 15 this happens: the digital filter (about 1.19 us) leaves no SDADEL value inside tVD;DAT.
- The host tests check the rule for every whole-MHz clock from 4 to 170 MHz, Standard and Fast, with the analog filter on and off, and DNF 0, 3 and 15.

## Not Supported

- `CheckDeviceAsync` and `ScanAsync` return `ResultStatus::notSupported`. The blocking `CheckDevice` and `Scan` are supported.
- 10-bit addressing.
- FastPlus (1 MHz). The timing rule does not cover that speed.
- SMBus features (timeouts, alert line, packet error checking).
