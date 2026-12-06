# OPAMPAdapterG4

The on-chip operational amplifier on the STM32G4 (OPAMP1 to OPAMP6, depending on the chip). The shared contract is the `OPAMPAdapter` template in `Periphery/Adapter/OPAMPAdapter.h`.

Header: `#include <Adapter/Port/STM32/G4/OPAMPAdapterG4.h>`

Class: `OPAMPAdapterG4`. The constructor takes the amplifier: `OPAMPAdapterG4 opamp1 = { OPAMP1 };`.

## Deinitialization

`Deinitialization()` resets this amplifier with `LL_OPAMP_DeInit()`, which clears its own control register (`CSR`) and timer-controlled mux register (`TCMR`). The vendor function refuses while the amplifier is locked (`OPAMP_CSR_LOCK`), so a locked amplifier returns `error`: the state stays initialized, the after-hook does not run, and the registers are unchanged. The lock is cleared only by a device reset.

The registers sit behind the SYSCFG clock, so `Deinitialization()` returns `notReady` while `LL_APB2_GRP1_PERIPH_SYSCFG` is off, and makes no reset call. The amplifier has no interrupt line, so there is nothing to mask.

- `beforePeripheryDeinitialization` runs first. A non-`ok` status is returned with nothing changed.
- `afterPeripheryDeinitialization` runs last, after the state is `deinitialized`.
- After a successful call, `Enable()`, `Disable()`, `SetGain()` and `Calibrate()` return `noInit` until the next `SetParameters()`.
- The next `SetParameters()` works again and initializes the amplifier with its parameters.
- The destructor calls `Deinitialization()` when the adapter is initialized.
- The SYSCFG clock and the pins stay with the BSP's `afterPeripheryDeinitialization`.

## Refused

| Call | Result |
|------|--------|
| `Deinitialization()` with the SYSCFG clock off | `notReady` |
| `Deinitialization()` on a locked amplifier | `error` |
| `Enable()`, `Disable()`, `SetGain()`, `Calibrate()` after `Deinitialization()` | `noInit` |
