# TIMAdapter

Abstract adapter for hardware timer peripherals. Supports output compare (PWM), input capture, encoder, and break/dead-time modes with up to 8 channels. Provides flexible clock division, prescaler, and period configuration.

Header: `#include <Adapter/TIMAdapter.h>`

## Template Parameter

```cpp
template<typename HandleType>
class TIMAdapter : public IAdapter;
```

`HandleType` — platform-specific timer register structure.

## Option Types

Platform-specific options defined via the `IOption`/`IOptionDouble` pattern:

| Type | Base | Description |
|------|------|-------------|
| `ClockDivisionOption` | `IOption<uint32>` | Clock division factor |
| `CounterOption` | `IOption<uint32>` | Counter mode (up, down, center-aligned) |
| `OutputCompareOption` | `IOption<uint32>` | Output compare mode (PWM1, PWM2, toggle, etc.) |
| `OutputTriggerOption` | `IOption<uint32>` | Master mode trigger output |
| `OutputTriggerOption2` | `IOption<uint32>` | Second trigger output |
| `ChannelOption` | `IOptionDouble<uint32>` | Channel identifier (primary + complementary) |
| `InterruptOption` | `IOption<uint8>` | Interrupt source selector |
| `DMARequestOption` | `IOption<uint8>` | Timer DMA request selector (platform-specific) |
| `InputPrescalerOption` | `IOption<uint32>` | Input capture prescaler |
| `InputFilterOption` | `IOption<uint32>` | Input capture digital filter |
| `InputRemappingOption` | `IOption<uint32>` | Input capture remapping |

## Parameters

```cpp
struct Parameters {
    ClockDivisionOption division;
    uint16 prescaler = 0;
    uint32 period = 1;
    CounterOption mode;
    uint16 repetitionCounter = 0;
    OutputTriggerOption outputTrigger;
    OutputTriggerOption2 outputTrigger2;
};
```

## Output Compare Parameters

```cpp
struct OutputCompareParameters {
    ChannelOption channel;
    OutputCompareOption mode;
    uint32 compare = 0;
    ChannelSelect channelSelect = ChannelSelect::Positive;
    struct { Polarity polarity; State state; IdleState idleState; } positive;
    struct { Polarity polarity; State state; IdleState idleState; } negative;
};
```

## Input Capture Parameters

```cpp
struct InputCaptureParameters {
    ChannelOption channel;
    InputPrescalerOption prescaler;
    InputRemappingOption remapping;
    InputFilterOption filter;
    InputPolarity polarity = InputPolarity::Rising;
    InputSelection selection = InputSelection::Direct;
};
```

## Enums

| Enum | Values | Description |
|------|--------|-------------|
| `State` | `Enable`, `Disable` | Channel output state |
| `Polarity` | `Low`, `High` | Output polarity |
| `IdleState` | `Low`, `High` | Output idle level |
| `Bitness` | `B16`, `B32` | Counter width |
| `InputPolarity` | `Rising`, `Falling`, `RisingFalling` | Input capture edge |
| `InputSelection` | `Direct`, `Indirect`, `TRC` | Input capture source |
| `ChannelSelect` | `Positive`, `Negative`, `PositiveNegative`, `NoOutput` | Channel output selection |
| `ChannelEnableSelect` | `EnablePositive`, `EnableNegative`, `EnableAll`, `DisablePositive`, `DisableNegative`, `DisableAll` | Enable/disable channels |

## Configuration API

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(Parameters val)` | `ResultStatus` | Apply base timer configuration |
| `ConfigOutputCompareParameters(initializer_list)` | `ResultStatus` | Configure output compare channels |
| `ConfigInputCaptureParameters(initializer_list)` | `ResultStatus` | Configure input capture channels |
| `ConfigBreakAndDeadTimeParameters(const BreakAndDeadTimeParameters&)` | `ResultStatus` | Configure the timer's break and dead time |
| `EnableInterrupt(initializer_list<InterruptOption>)` | `ResultStatus` | Enable interrupts |
| `DisableInterrupt(initializer_list<InterruptOption>)` | `ResultStatus` | Disable interrupts |
| `EnableDMARequest(initializer_list<DMARequestOption>)` | `ResultStatus` | Enable timer DMA requests |
| `DisableDMARequest(initializer_list<DMARequestOption>)` | `ResultStatus` | Disable timer DMA requests |

The output compare and input capture entries are stored by their channel, not by their position in the list, so `GetOutputCompareParameters(channel)` and `GetInputCaptureParameters(channel)` return the entry of that channel whatever the list order. Break and dead time belong to the timer, so they take one struct and have no channel; see [Break and dead time](#break-and-dead-time).

Timer DMA request support is port-specific. The base implementation returns `ResultStatus::notSupported`; STM32 G4 provides request options for capture/compare channels 1–4, update, trigger, and commutation.

## Runtime API

| Method | Return | Description |
|--------|--------|-------------|
| `EnableCounter(bool)` | `void` | Start/stop the timer counter |
| `SetChannelsState(initializer_list<EnableChannelParameters>)` | `void` | Enable/disable channel outputs |
| `SetDivision(ClockDivisionOption)` | `void` | Change clock division |
| `SetPrescaler(uint32)` | `ResultStatus` | Change prescaler. Returns `notSupported` for a value the timer cannot apply, and the prescaler is then unchanged |
| `SetPeriod(uint32)` | `void` | Change auto-reload period |
| `SetCompare(ChannelOption, uint32)` | `void` | Change compare value (duty cycle) |
| `SetCompareMode(ChannelOption, OutputCompareOption)` | `void` | Change output compare mode |
| `GetCapture(ChannelOption)` | `uint32` | Read input capture value |
| `GenerateUpdateEvent()` | `void` | Force update event |
| `GetClockDivision()` | `uint16` | Get current clock division |
| `GetBusClockHz()` | `uint32` | Get input bus clock frequency |
| `GetBitness()` | `Bitness` | Get counter width (16/32 bit) |
| `GetChannelIndex(ChannelOption)` | `uint8` | Get array index for channel |
| `IrqHandler()` | `void` | Call from timer IRQ |
| `Deinitialization()` | `ResultStatus` | Turn the timer off (STM32 G0, see below) |

## Deinitialization

The STM32 G0 port's `Deinitialization()` stops the counter and disables the timer's interrupts, then resets the timer through its own RCC reset bit (`LL_TIM_DeInit`). The reset returns the timer's registers to their reset values, which also clears the DMA request enables. No other timer is touched. The clock, the pins and the NVIC line are left to the BSP's `afterPeripheryDeinitialization`. On a timer with a break (TIM1, TIM15, TIM16 and TIM17), it clears MOE before the reset, so the outputs leave their on state, and it clears the stored break and dead-time set. A break lock is not ended by this reset; see [Break and dead time](#break-and-dead-time).

Each STM32 port with a break timer (G4, G0, F4 and F1) clears MOE on that timer before the reset when MOE is set, so the outputs leave their on state. When MOE is already clear, the port leaves BDTR unwritten, because a BDTR write freezes LOCK. The LOCK bits of the break are written only once after an MCU reset (RM0440 section 29.6.20), so a break lock lasts until an MCU reset, and `Deinitialization()` does not end it; see [Break and dead time](#break-and-dead-time).

The STM32 F4 port clears MOE on a timer with break before the reset, so the outputs leave their on state even when the reset is refused. The break lock is not cleared by `Deinitialization()`; it lasts until an MCU reset (see [Break and dead time](#break-and-dead-time)).

The output compare and input capture copies and the parameters are kept, so `SetParameters()` restores the base configuration only. Configure the channels again after it. Operations that return a status return `noInit` until the next successful `SetParameters()`. Operations that return `void` or a number do not check the state. The destructor calls `Deinitialization()` only for an initialized timer.

## Deinitialization on ENS 001

The ENS 001 port's `Deinitialization()` clears the counter enable (`CTRL` bit 0) and the update interrupt enable (`CTRL` bit 3). The device header names no reset bit for the timer, so no reset is written. The other `CTRL` bits are not set by the adapter and keep their values. The clock gate (`APB_CLKEN` bits 8 and 9) stays on, because the BSP owns the clock. The reload value and the stored parameters are kept, and the next `SetParameters()` writes the reload value again. A pending update interrupt is cleared by that `SetParameters()` too. Operations that return a status return `noInit` until the next successful `SetParameters()`. The destructor turns an initialized timer off.

## Break and dead time

Break and dead time belong to the timer, because the break and dead-time register (`TIMx_BDTR` in the reference manuals) is one per timer. There is one set per timer, so `ConfigBreakAndDeadTimeParameters()` takes one `BreakAndDeadTimeParameters` and `GetBreakAndDeadTimeParameters()` takes no channel. The list form is gone.

```cpp
struct BreakAndDeadTimeParameters {
    uint32 deadTimeNs = 0;
    bool breakEnable = false;
    BreakPolarity breakPolarity = BreakPolarity::Low;
    uint8 breakFilter = 0;          // 0 to 15
    bool break2Enable = false;
    BreakPolarity break2Polarity = BreakPolarity::Low;
    uint8 break2Filter = 0;         // 0 to 15
    LockLevel lockLevel = LockLevel::Off;
    bool automaticOutput = false;   // AOE
    bool offStateIdle = false;      // OSSI
    bool offStateRun = false;       // OSSR
    bool mainOutput = false;        // MOE, set at the end of the call when true
};
```

`ConfigBreakAndDeadTimeParameters()` returns:

- `noInit` after `Deinitialization()`, until the next `SetParameters()`.
- `invalidParameter` for a filter above 15, a lock level outside `LockLevel`, or a break 2 on a timer with break 2 unless `offStateIdle` and `offStateRun` are both true. Nothing is stored or written.
- `notSupported` for a timer without break (`TIM2` on STM32 G4), for a break 2 on a timer without break 2, and for a break 2 filter on the same timer. The port decides which timers have which, with the device header's macros.
- `outOfRange` when the dead time is above the largest value the generator can express. The value is never clamped.
- `error` when the call would change a field that a lock keeps. BDTR is then unchanged. It is also `error` when BDTR reads back different from what was written, which is how a lock asked for after an earlier BDTR write is reported.
- `ok` otherwise.

**Dead time rounds up.** The dead-time generator counts steps of the dead-time clock tDTS, which is the timer kernel clock divided by CKD (STM32 G4: RM0440 section 29.6.1). The request is rounded up to the next value the generator can express, because a dead time is a safety minimum. At a kernel clock of 8 MHz, where tDTS is 125 ns, a request of 16001 ns is written as 16250 ns. `GetDeadTimeNs()` returns the dead time the timer keeps, decoded from the register and rounded up to whole nanoseconds, so the caller sees the rounding. The largest value is 1008 tDTS, and one step above it returns `outOfRange`. A nonzero `deadTimeNs` on an adapter built with a zero bus clock returns `invalidParameter`, because the dead time cannot be converted and a zero DTG would remove it.

**Lock.** The LOCK bits can be written only once after an MCU reset, and they are frozen from that write until the next MCU reset (STM32 G4: RM0440 section 29.6.20; STM32 G0: RM0444 section 21.4.20). So a lock lasts until an MCU reset, and `Deinitialization()` does not end it. Level 1 keeps the dead time, the break enables, polarities, filters, AOE, and the break 2 enable and polarity. Level 2 also keeps OSSI and OSSR. Level 3 adds no BDTR bit. A second call that would change a kept field returns `error`. To set a lock, call `ConfigBreakAndDeadTimeParameters()` before `ConfigOutputCompareParameters()`, because the output compare call writes MOE to BDTR, and that write freezes LOCK at 0. A lock asked for after that write returns `error`, and no lock is set.

**MOE.** `mainOutput` sets MOE after the BDTR write. A call with `mainOutput` false keeps MOE as it is, so it does not switch off outputs that are on. The output compare call on an advanced timer also sets MOE, as described in its own section. `Deinitialization()` clears MOE on a timer with break before the reset, and the outputs then leave their on state.

```cpp
void ConfigureBreak(TIMAdapterG4 &timer) {
    TIMAdapterG4::BreakAndDeadTimeParameters breakParameters;
    breakParameters.deadTimeNs = 500;
    breakParameters.breakEnable = true;
    breakParameters.breakFilter = 4;
    breakParameters.automaticOutput = true;
    breakParameters.offStateIdle = true;
    breakParameters.offStateRun = true;
    breakParameters.lockLevel = TIMAdapterG4::LockLevel::Level1;
    breakParameters.mainOutput = true;

    if(timer.ConfigBreakAndDeadTimeParameters(breakParameters) == ResultStatus::ok) {
        uint32 keptDeadTimeNs = timer.GetDeadTimeNs();
        (void)keptDeadTimeNs;
    }
}
```

**G4 notes.** The break and dead-time register of TIM1, TIM8 and TIM20 is RM0440 section 29.6.20. Break 2 (`BK2E`, `BK2P`, `BK2F`) is on TIM1 and TIM8, and on TIM20 where the device has it. TIM15, TIM16 and TIM17 have a break with its filter (section 31.7.16 and 31.8.14) and no break 2. The manual says that BRKIN2 must only be used with OSSR and OSSI both set to 1 (RM0440 sections 29.3.18 and 29.6.20), so the adapter returns `invalidParameter` for a break 2 without both. The adapter writes the break input polarity and filter only. It does not select the break input sources.

**F4 notes.** The break register of the STM32 F4 port is `TIMx_BDTR` of RM0090 section 17.4.18, on TIM1 and TIM8 (F405 and F407). RM0383 section 12.4.18 gives the same register for F411, with the same fields, LOCK levels and DTG ranges. It has MOE, AOE, BKP, BKE, OSSR, OSSI, LOCK[1:0] and DTG[7:0]. It has no break filter and no break 2, so a nonzero `breakFilter`, `break2Enable` or `break2Filter` returns `notSupported`, and nothing is written. The break timers are the ones the device header marks with `IS_TIM_BREAK_INSTANCE`: TIM1 and TIM8 on F405 and F407, and TIM1 alone on F401 and F411. The dead-time clock is the timer kernel clock divided by CKD (section 17.4.1), and the encoding is the one of section 17.4.18, with the same rounding up and the same `outOfRange` as the G4 port.

The lock works as in the G4 port, with one F4 detail. The LOCK bits can be written only once after an MCU reset, and the first BDTR write freezes them (section 17.4.18, and section 17.3.12). So to use a lock, call `ConfigBreakAndDeadTimeParameters()` before `ConfigOutputCompareParameters()`. The output compare call on TIM1 and TIM8 sets MOE in BDTR, and that write freezes LOCK at 0, so a lock asked for afterwards returns `error`. The lock lasts until an MCU reset, and `Deinitialization()` does not clear it.

**G0 notes.** The break and dead-time register of TIM1 is RM0444 section 21.4.20, with break 2 (`BK2E`, `BK2P`, `BK2F`) and the break function of section 21.3.16. TIM15, TIM16 and TIM17 have a break with its filter and no break 2: sections 25.5.16 and 25.6.14 keep bits 25 to 20 reserved. TIM2 to TIM4 and TIM14 have no BDTR, so they return `notSupported`. The port asks the device header whether a timer has a break (`IS_TIM_BREAK_INSTANCE`) and whether it has break 2 (`IS_TIM_BKIN2_INSTANCE`, TIM1 only), so a part without TIM15 is not affected. The dead time uses the DTG encoding of section 21.4.20, and CKD (section 21.4.1) sets tDTS. The bidirectional and disarm bits (`BKBID`, `BK2BID`, `BKDSRM`, `BK2DSRM`) are not in the struct, so the port keeps their value on each write. The read-back skips MOE and the bits whose manual note says that a write takes one APB clock cycle to become effective: BKE, BKP, BK2E, BK2P, and the bidirectional and disarm bits. A break 2 needs OSSR and OSSI both set, as the note of bit BK2E says, so the port returns `invalidParameter` for a break 2 without both.

**F1 notes.** Only the timers that the device header lists with `IS_TIM_BREAK_INSTANCE` have `TIMx_BDTR`. On the high-density part that is TIM1 and TIM8, and on the medium-density part it is TIM1 alone; the other timers return `notSupported`. The register is the one of RM0008 section 14.4.18, and it ends at bit 15: the part has no break filter and no break 2 (`BK2E`, `BK2P`, `BK2F`, `BKF` are absent from the manual). So a nonzero `breakFilter` or `break2Filter`, or `break2Enable`, returns `notSupported`, and nothing is written or stored. The dead-time encoding is the one of section 14.3.11 and the DTG field of section 14.4.18, with tDTS from CKD in section 14.4.1.

The LOCK bits can be written only once after an MCU reset, and once BDTR has been written their content is frozen until the next reset (section 14.4.18, bits 9:8). So the first BDTR write may set a lock, and a later one cannot. The lock lasts until an MCU reset, and `Deinitialization()` does not end it. A lock asked for after an earlier BDTR write, for example after a PWM configuration that has set MOE, returns `error`. To use a lock, call `ConfigBreakAndDeadTimeParameters()` before `ConfigOutputCompareParameters()`.

After the write the adapter reads BDTR back and compares every field it wrote, except MOE, which a break clears, and except BKE and BKP. Section 14.4.18 (bits 13 and 12) says a write to BKP or BKE takes one APB clock to become effective, and section 14.3.12 says to wait one APB clock before reading them back, so their readback is not compared. `Deinitialization()` clears MOE before the reset only when MOE is set, so a timer whose MOE is already clear is not written.

## Callbacks

| Callback | Type | Description |
|----------|------|-------------|
| `onInputCaptureEvent` | `std::function<void(uint8 channel)>` | Input capture triggered |
| `onOutputCompareEvent` | `std::function<void(uint8 channel)>` | Output compare match |
| `onUpdateEvent` | `std::function<void()>` | Timer overflow/underflow |
| `onBreakInputEvent` | `std::function<void()>` | Break input detected |
| `onBreak2InputEvent` | `std::function<void()>` | Break 2 input detected |
| `onTriggerDetectionEvent` | `std::function<void()>` | Trigger signal detected |
| `onCommutationEvent` | `std::function<void()>` | Commutation event |

Replace a callback while its interrupt may run with its setter: `SetOnInputCaptureEvent(handler)`, `SetOnOutputCompareEvent(handler)`, `SetOnUpdateEvent(handler)`, `SetOnBreakInputEvent(handler)`, `SetOnBreak2InputEvent(handler)`, `SetOnTriggerDetectionEvent(handler)` and `SetOnCommutationEvent(handler)`. See [Changing a callback while its interrupt may run](IAdapter.md#changing-a-callback-while-its-interrupt-may-run).

## BSP Configuration Example

```cpp
// BSP.h
class BSP {
public:
    static ATIM timer1;
};

// BSP.cpp
ATIM BSP::timer1 = { TIM1, SystemCoreClock, ATIM::Bitness::B16 };

void BSP::InitAdapterPeripheryEvents() {
    timer1.beforePeripheryInitialization = []() {
        LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_TIM1);

        // PWM output pin
        AGPIO::AlternateInit({ GPIOA, 8, 2, AGPIO::Pull::None, AGPIO::Speed::VeryHigh });

        NVIC_SetPriority(TIM1_CC_IRQn, 2);
        NVIC_EnableIRQ(TIM1_CC_IRQn);

        return ResultStatus::ok;
    };
}

// DeviceIrq.cpp
void TIM1_CC_IRQHandler() {
    BSP::timer1.IrqHandler();
}
```

## Usage Example (PWM)

```cpp
BSP::timer1.SetParameters({
    .prescaler = 0,
    .period = 1000,
    .mode = ATIM::Counter::Up
});

BSP::timer1.ConfigOutputCompareParameters({
    {
        .channel = ATIM::Channel::Ch1,
        .mode = ATIM::OutputCompare::PWM1,
        .compare = 500, // 50% duty cycle
        .channelSelect = ATIM::ChannelSelect::Positive,
        .positive = { .polarity = ATIM::Polarity::High, .state = ATIM::State::Enable }
    }
});

BSP::timer1.SetChannelsState({
    { ATIM::Channel::Ch1, ATIM::ChannelEnableSelect::EnablePositive }
});

BSP::timer1.EnableCounter(true);

// Change duty at runtime
BSP::timer1.SetCompare(ATIM::Channel::Ch1, 750); // 75%
```
