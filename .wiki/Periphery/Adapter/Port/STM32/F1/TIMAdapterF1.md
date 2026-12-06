# TIMAdapterF1

The [TIM adapter](../../../TIMAdapter.md) on the STM32F1 timers: the advanced timers TIM1 and TIM8, the general purpose timers TIM2 to TIM5, and the basic timers TIM6 and TIM7.

Header: `#include <Adapter/Port/STM32/F1/TIMAdapterF1.h>`, enabled by `VHAL_STM32_F1_TIM`.

Class: `TIMAdapterF1`. Alias: `ATIM`. The constructor takes the timer handle, the bus clock in hertz, and the bit width (`Bitness::B16` by default).

Reference: RM0008 section 14 (TIM1 and TIM8, 14.4.9 CCER), section 15 (TIM2 to TIM5, 15.4.9 CCER), section 17 (TIM6 and TIM7), section 9.4.2 (AFIO_MAPR, the timer remapping), and Table 63 (vector table of the F103 xB and xE parts; Table 61 for the F107 connectivity line).

## Parts

| Timer | Present on | Channels | Break and commutation | Both-edge capture |
|-------|------------|----------|-----------------------|-------------------|
| TIM1 | every F1 part | 1 to 4 | yes | no |
| TIM2, TIM3, TIM4 | every F1 part | 1 to 4 | no | no |
| TIM8 | high density (STM32F103xE) only | 1 to 4 | yes | no |
| TIM5 | high density and connectivity | 1 to 4 | no | no |
| TIM6, TIM7 | high density and connectivity | none | no | no |

The adapter asks the device header which capabilities a timer has (`IS_TIM_CC1_INSTANCE` for channels, `IS_TIM_BREAK_INSTANCE` for the advanced timers, `IS_TIM_CLOCK_DIVISION_INSTANCE` for CKD), so a timer the part lacks is not written. A timer that the part does not define, such as TIM8 on the Blue Pill part, does not compile when its name is used, so the BSP must not name it there.

## What the BSP Must Do

Before the first `Initialization()`:

- Enable the bus clock of each timer it uses. Without the clock, register writes are dropped:
  - APB2: `LL_APB2_GRP1_PERIPH_TIM1`, and `LL_APB2_GRP1_PERIPH_TIM8` on the high density parts.
  - APB1: `LL_APB1_GRP1_PERIPH_TIM2` to `LL_APB1_GRP1_PERIPH_TIM7`, as the part has them.
- Route each timer vector to `IrqHandler()` of the adapter that owns the timer. On the F1 every timer has its own vector, so there is no shared vector to forward:

| Vector | IRQn | Timer |
|--------|------|-------|
| `TIM1_BRK_IRQn` | 24 | TIM1 break |
| `TIM1_UP_IRQn` | 25 | TIM1 update |
| `TIM1_TRG_COM_IRQn` | 26 | TIM1 trigger and commutation |
| `TIM1_CC_IRQn` | 27 | TIM1 capture/compare |
| `TIM2_IRQn`, `TIM3_IRQn`, `TIM4_IRQn` | 28, 29, 30 | TIM2, TIM3, TIM4 |
| `TIM8_BRK_IRQn` | 43 | TIM8 break (high density) |
| `TIM8_UP_IRQn` | 44 | TIM8 update (high density) |
| `TIM8_TRG_COM_IRQn` | 45 | TIM8 trigger and commutation (high density) |
| `TIM8_CC_IRQn` | 46 | TIM8 capture/compare (high density) |
| `TIM5_IRQn` | 50 | TIM5 (high density and connectivity) |
| `TIM6_IRQn`, `TIM7_IRQn` | 54, 55 | TIM6, TIM7 (high density and connectivity) |

- Select the timer pin remapping in AFIO, with `LL_GPIO_AF_EnableRemap_TIMx()` or `LL_GPIO_AF_DisableRemap_TIMx()`. The adapter does not write AFIO_MAPR, so a non-zero remapping is refused (see below).
- Configure the pin as an alternate function, and as an input for a capture.

The adapter does not touch NVIC. It does not set priorities and does not enable or disable vectors.

## What Works

| Method | Notes |
|--------|-------|
| `SetPrescaler()`, `SetPeriod()`, `SetDivision()` | Division is `D1`, `D2` or `D4`. The clock division is written on the timers that have CKD (TIM1, TIM2 to TIM5, TIM8). On TIM6 and TIM7 it is not written, and `GetClockDivision()` returns 1. |
| `SetParameters()` | Writes PSC, ARR, RCR (on the advanced timers) and CKD, and turns the ARR preload off. |
| `EnableCounter()`, `GenerateUpdateEvent()` | |
| `SetChannelsState()` | Enables and disables the channels. Nothing is written on TIM6 and TIM7. |
| `SetCompare()`, `SetCompareMode()`, `GetCapture()` | Output compare and capture on channels 1 to 4. Nothing is written on TIM6 and TIM7. |
| `OutputCompareInitialization()` | Preload on, fast mode off. The main output is enabled on TIM1 and TIM8 only (MOE). Refused on TIM6 and TIM7. Toggle mode is accepted on every timer, with the ES096 2.6.3 limit below. |
| `SetInterrupt()` | See the table of interrupts below. |
| `IrqHandler()` | Capture/compare events on channels 1 to 4, update, break (advanced only), trigger, commutation (advanced only). |
| `Deinitialization()` | See the section below. `SetPrescaler()` returns `noInit` until `SetParameters()` brings the timer back. |

### Interrupts

| Option | TIM1, TIM8 | TIM2 to TIM5 | TIM6, TIM7 |
|--------|------------|--------------|------------|
| `Update` | yes | yes | yes |
| `CaptureCompare1` to `CaptureCompare4` | yes | yes | `notSupported` |
| `Trigger` | yes | yes | `notSupported` |
| `Break` | yes | `notSupported` | `notSupported` |
| `Commutation` | yes | `notSupported` | `notSupported` |

A value outside the interrupt table returns `notSupported`. The adapter checks the request before it writes DIER, so a refused request leaves DIER as it was.

## Input Capture

`ConfigInputCaptureParameters()` sets each channel of the list as an input:

| Field | Written to | Values |
|-------|------------|--------|
| `selection` | CCMR1 (channels 1 and 2) or CCMR2 (channels 3 and 4) | `Direct`, `Indirect` or `TRC` |
| `prescaler` | the same register, the prescaler bits of the channel | `InputPrescaler::Div1`, `Div2`, `Div4` or `Div8` |
| `filter` | the same register, the filter bits of the channel | a raw LL filter value, such as `LL_TIM_IC_FILTER_FDIV1` |
| `polarity` | CCER, CCxP | `Rising` or `Falling`. `RisingFalling` (both edges) is refused, see below |
| `remapping` | not written | must be zero; see below |

```cpp
ATIM::InputCaptureParameters capture;
capture.channel = ATIM::Channel::C2;
capture.prescaler = ATIM::InputPrescaler::Div1;
capture.filter = ATIM::InputFilterOption(LL_TIM_IC_FILTER_FDIV1);
capture.remapping = ATIM::InputRemappingOption(0);
capture.polarity = ATIM::InputPolarity::Falling;
capture.selection = ATIM::InputSelection::Direct;

tim.ConfigInputCaptureParameters({ capture });
tim.SetChannelsState({ { ATIM::Channel::C2, ATIM::ChannelEnableSelect::EnablePositive } });
tim.EnableInterrupt({ ATIM::Interrupt::CaptureCompare2 });
```

The capture value is read with `GetCapture()`. A capture flag of a channel whose select is not zero calls `onInputCaptureEvent(channel)`. A channel whose select is zero (an output) calls `onOutputCompareEvent(channel)`.

### Both Edges

Both edges are refused with `notSupported` on every channel of every F1 timer. The adapter never writes CCxNP for an input:

- RM0008 section 14.4.9 (TIM1 and TIM8, CCER) gives CCxNP the complementary output polarity meaning only. CCxP alone selects the rising or the falling edge of an input.
- RM0008 section 15.4.9 (TIM2 to TIM5, CCER) reserves bits 3:2, 7:6, 11:10 and 15:14, where the CCxNP bits would sit, so TIM2 to TIM5 have no both-edge input.
- RM0008 section 16.4.7 (TIM9 to TIM14, CCER) has only the CCxP and CCxE bits for each channel, with no CCxNP bits, so these timers have no both-edge input either. Those timers exist on the XL density parts only, and this adapter does not cover them.
- The F1 LL header defines only `LL_TIM_IC_POLARITY_RISING` and `LL_TIM_IC_POLARITY_FALLING`. The HAL's `TIM_ICPOLARITY_BOTHEDGE` is a generic value that RM0008 does not back on these timers, so the adapter does not use it.

A refused entry leaves every channel of the list unwritten.

### Remapping

The F1 timer remapping is in AFIO_MAPR (RM0008 section 9.4.2), not in the timer. The adapter has no field to write it, so a non-zero `remapping` returns `notSupported`, and nothing is written. The BSP selects the remapping with the `LL_GPIO_AF_*_TIMx` functions before the first `ConfigInputCaptureParameters()`.

## Deinitialization

`Deinitialization()` stops the counter and disables the timer's interrupts, then calls `LL_TIM_DeInit` (`stm32f1xx_ll_tim.c`). That function pulses the RCC reset bit of this timer alone, so the registers of the timer go to their reset values. The other timers and the clock tree are not touched. The output compare and input capture copies are kept, so `SetParameters()` and the configuration calls restore them. The destructor calls `Deinitialization()` only for an initialized timer. A failed reset returns `error` and leaves the state as it was.

The clock of the timer, its pins and its NVIC line stay with the BSP, in `afterPeripheryDeinitialization`.

## Errata

The numbers are those of the summary table and the contents of ES096 Rev 15 (STM32F101x8/B, F102x8/B and F103x8/B, "Errata sheet"). The body text of the sheet repeats the headings one number off in places, so the contents numbers are used here. The high-density sheet (ES0340 Rev 17) and the connectivity sheet (ES022 Rev 11, saved as `es0119.txt`) list the same timer items, one or two numbers apart: AOE is ES0340 2.7.1 and ES022 2.6.1; TRGO is ES0340 2.7.2 and ES022 2.6.2; consecutive compare is ES0340 2.7.3 and ES022 2.6.3; output compare clear is ES0340 2.7.4 and ES022 2.6.4; missing capture flag is ES0340 2.7.5 and ES022 2.6.5; overcapture is ES0340 2.7.6 and ES022 2.6.6; 100% PWM is ES0340 2.7.7 and ES022 2.6.7. The items below cite the ES096 number, and these numbers are the same erratum.

Limits, with no adapter workaround:

- ES096 2.6.1 (PWM re-enabled in automatic output enable mode despite a system break): the adapter never sets AOE, because break and dead-time configuration returns `notSupported`. The output stays disabled after a system break.
- ES096 2.6.3 (consecutive compare event missed), toggle mode: the second of two compare events is lost when they fall in two consecutive counter cycles because the CCR value jumped between them. That is the change from ARR to 0 in edge-aligned mode, or from ARR-1 to ARR (or from 1 to 0) at the crest or valley of a center-aligned count with TIMx_RCR at zero. The output then toggles once per counter period instead of making a single-cycle pulse. The adapter cannot see the counter timing, so toggle mode is accepted. The application must not make a CCR change of that kind in toggle mode. The erratum says the other modes work as expected.
- ES096 2.6.3, center-aligned counter modes: the adapter does not refuse them. A compare value changed to the next counter value at the crest or the valley (with TIMx_RCR at zero) can miss the compare interrupt. The application must not make that change.
- ES096 2.6.4 (output compare clear not working with an external counter reset): the adapter configures no OCREF_CLR and no reset slave mode, so the erratum is not reached through it. A BSP that sets a reset slave mode with LL calls must follow the erratum's masking workaround.
- ES096 2.6.5 (missing capture flag): a capture during the read of CCRx can clear CCxIF without CCxOF. The workaround is the BSP's: enable the EXTI line of the capture pin just before reading the capture register and disable it just after. The adapter writes no EXTI register, and `GetCapture()` reads CCRx as it is.
- ES096 2.6.6 (overcapture detected too early): CCxOF can be set though no data are lost. There is no workaround, and the adapter does not clear or read CCxOF.
- ES096 2.6.7 (general-purpose timer regulation for 100% PWM): the adapter has no OCREF_CLR, so the erratum is not reached.
- ES096 2.3.8 (I2C1 and TIM3_CH2 remapped): with I2C1 clocked and TIM3_CH2 remapped to PB5, TIM3 channel 2 can be used in input mode only. The adapter cannot see the AFIO remap, and it allows output compare on TIM3 channel 2 on every pin. The BSP must not use the remapped pin as an output.
- ES096 2.3.10 (USART1_TX and TIM1_CH2 PWM): with USART1 TX on PA9 and TIM1 channel 2 in PWM without output, PA9 sends wrong characters. The BSP must remap TIM1_CH2 with the TIM1 remap bits of AFIO_MAPR. The adapter cannot see PA9.
- ES0340 2.7.2 and ES022 2.6.2 (TRGO and TRGO2 trigger output failure, a documentation erratum): a trigger pulse sent to a slave peripheral whose clock is off can be lost, and a clock change on the fly can do the same. The BSP enables the clock of the slave timer or peripheral before the master timer's trigger starts, and does not change its prescaler while triggers arrive.
- High-density pins (ES0340 2.3.6 to 2.3.11, STM32F103xE): TIM8_CH4 conflicts with SDIO_D1; TIM3_CH4 remapped to PC6 to PC9 conflicts with SDIO_D1; TIM4_CH2 conflicts with the FSMC NADV signal; TIM1_CH2, TIM1_CH3N, TIM1_CH3 and TIM1_CH4 remapped to PE11 to PE14 conflict with FSMC_D8 to FSMC_D11. The adapter does not see SDIO or FSMC, so the BSP does not use the conflicting outputs while those peripherals run.

## Not Supported

- Break and dead-time configuration (`BreakAndDeadTimeInitialization()` returns `notSupported`).
- Timer DMA requests (`SetDMARequest()` returns `notSupported`).
- Both edges on any channel of any timer (see above).
- Timer remapping through the adapter (see above).
- Output compare, input capture, and channel state on TIM6 and TIM7 (the basic timers have no channels).
- The encoder and the hall sensor modes. The contract has no parameters for them yet.
