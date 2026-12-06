# COMPAdapterG4

The [COMP adapter](../../../COMPAdapter.md) on the STM32G4 comparators. COMP1 to COMP3 exist on the STM32G411. COMP1 to COMP4 exist on the STM32G414, G473, G474, G483 and G484. COMP5 to COMP7 exist on the same five chips.

Header: `#include <Adapter/Port/STM32/G4/COMPAdapterG4.h>`

Class: `COMPAdapterG4`. Alias: `ACOMP`. The constructor takes the comparator: `ACOMP comp1 = { COMP1 };`.

Enabled by `#define VHAL_STM32_G4_COMP`, which `Periphery/Adapter/Port/STM32/Adapter.h` checks before it includes the port.

## SYSCFG Clock

The comparator registers sit in the SYSCFG block, and writes are dropped while its clock is off. The BSP enables the SYSCFG clock (`LL_APB2_GRP1_PERIPH_SYSCFG`) before the first `Initialization()`. While the clock is off, `Initialization()` and `Enable()` return `notReady`. The clock is checked before the `beforePeripheryInitialization` hook runs.

## Interrupts

The BSP routes the comparator vectors to `IrqHandler()` of every comparator adapter that shares a vector:

| Chips | Vectors |
|-------|---------|
| G431, G441, G471, G491, G4A1 | `COMP1_2_3_IRQn` and `COMP4_IRQn` |
| G411 | `COMP1_2_3_IRQn` |
| G473, G474, G483, G484, G414 | `COMP1_2_3_IRQn`, `COMP4_5_6_IRQn` and `COMP7_IRQn` |

Each adapter serves only its own EXTI line and clears only that flag, so a shared vector is safe. The adapter does not touch the NVIC.

## Refused

| Call | Result |
|------|--------|
| `Initialization()` or `Enable()` with the SYSCFG clock off | `notReady` |

## Deinitialization

`Deinitialization()` resets this comparator with `LL_COMP_DeInit()`, which clears its control register (`CSR`). The vendor function refuses while the comparator is locked, so a locked comparator returns `error`: the state stays initialized, the after-hook does not run, and the register is unchanged. The lock is cleared only by a device hardware reset (the vendor's `stm32g4xx_ll_comp.h`, at `LL_COMP_Lock`), so the BSP must not expect a locked comparator to be turned off in software.

The reset disables the comparator. After it, the adapter masks the interrupt and the event of this comparator's EXTI line (lines 21, 22, 29 to 33, depending on the instance). Each comparator has a line of its own, so the other lines are untouched. The NVIC vector is shared between comparators and stays enabled, as the file's notes on the vectors say.

- `beforePeripheryDeinitialization` runs first. A non-`ok` status is returned with nothing changed.
- `afterPeripheryDeinitialization` runs last, after the state is `deinitialized`.
- After a successful call, `Enable()`, `Disable()`, `SetInputPlus()`, `SetInputMinus()`, `SetInputHysteresis()`, `SetOutputPolarity()`, `SetOutputBlankingSource()` and `SetTriggerMode()` return `noInit` until the next `SetParameters()`. `GetOutputLevel()` and `IrqHandler()` do not check the state.
- The next `SetParameters()` applies the trigger mode of its parameters again, before the state is initialized.
- The destructor calls `Deinitialization()` when the adapter is initialized.
- The SYSCFG clock, the pins and the NVIC stay with the BSP's `afterPeripheryDeinitialization`.
