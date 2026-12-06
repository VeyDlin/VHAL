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
| `OutputCompareInitialization()` | Preload on, fast mode off. The main output is enabled on TIM1 and TIM8 only (MOE). Refused on TIM6 and TIM7. |
| `SetInterrupt()` | See the table of interrupts below. |
| `IrqHandler()` | Capture/compare events on channels 1 to 4, update, break (advanced only), trigger, commutation (advanced only). |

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
- RM0008 section 16.4.7 (TIM9 to TIM14, CCER) has a noninverted/both-edges setting. Those timers exist on the XL density parts only, and this adapter does not cover them.
- The F1 LL header defines only `LL_TIM_IC_POLARITY_RISING` and `LL_TIM_IC_POLARITY_FALLING`. The HAL's `TIM_ICPOLARITY_BOTHEDGE` is a generic value that RM0008 does not back on these timers, so the adapter does not use it.

A refused entry leaves every channel of the list unwritten.

### Remapping

The F1 timer remapping is in AFIO_MAPR (RM0008 section 9.4.2), not in the timer. The adapter has no field to write it, so a non-zero `remapping` returns `notSupported`, and nothing is written. The BSP selects the remapping with the `LL_GPIO_AF_*_TIMx` functions before the first `ConfigInputCaptureParameters()`.

## Errata

ES096 was not available as a PDF in the worktree when this page was written (the downloaded file is an HTML page), so no timer erratum is claimed here. Check ES096 section by section before relying on a timer limitation.

## Not Supported

- Break and dead-time configuration (`BreakAndDeadTimeInitialization()` returns `notSupported`).
- Timer DMA requests (`SetDMARequest()` returns `notSupported`).
- Both edges on any channel of any timer (see above).
- Timer remapping through the adapter (see above).
- Output compare, input capture, and channel state on TIM6 and TIM7 (the basic timers have no channels).
- The encoder and the hall sensor modes. The contract has no parameters for them yet.
