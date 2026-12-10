# TIMOutputCompareHelper

Extends `ITIMHelper` with output compare features: set frequency and duty cycle independently, tune prescaler for a specific frequency, and read back current frequency/duty info. Primary use case — PWM generation with runtime control.

Header: `#include <Adapter/Helper/TIM/TIMOutputCompareHelper.h>`

## Template Parameter

```cpp
template <RealType Type = float>
class TIMOutputCompareHelper : public ITIMHelper<Type>;
```

## Constructors

```cpp
TIMOutputCompareHelper();
TIMOutputCompareHelper(ATIM& adapter, ATIM::ChannelOption channel);
TIMOutputCompareHelper(TimerChannel& timerChannel);
```

## FrequencyInfo

```cpp
struct FrequencyInfo {
    Type frequencyHz;
    Type duty; // in %
};
```

## API

| Method | Return | Description |
|--------|--------|-------------|
| `SetFrequencyInfo(FrequencyInfo)` | `ResultStatus` | Set both frequency and duty cycle at once |
| `SetFrequency(Type)` | `ResultStatus` | Change frequency, keeping current duty |
| `SetDuty(Type)` | `ResultStatus` | Change duty cycle (%), keeping current frequency |
| `GetFrequencyInfo()` | `FrequencyInfo` | Read back current frequency and duty from registers |
| `TunePrescaler(Type)` | `ResultStatus` | Adjust prescaler for target frequency without changing period |
| `SetHalfCompare()` | `TIMOutputCompareHelper&` | Set compare to half of current period (50% duty) |
| `TuneHalfCompare(uint32)` | `ResultStatus` | Shortcut: `TunePrescaler(2 * freq)` + `SetHalfCompare()`. For an `IQ` `Type` the `2 * freq` target is not saturated to the type's range first |
| `EnableCounter(bool)` | `TIMOutputCompareHelper&` | Enable/disable the timer counter |

The prescaler divisor is rounded to nearest, `round(ticks / frequency)` and at least 1, not truncated.

`SetHalfCompare` and `EnableCounter` return `*this` for chaining. The setters that write a prescaler return the status of the adapter, so they start a statement rather than a chain.

## Usage

### PWM with frequency and duty

```cpp
ATIM tim2(TIM2, 84000000u);
TIMOutputCompareHelper<float> pwm(tim2, ATIM::Channel::C1);

// Set 10 kHz, 25% duty
pwm.SetFrequencyInfo({ .frequencyHz = 10000.0f, .duty = 25.0f });
pwm.SetState(true);

// Change duty at runtime
pwm.SetDuty(50.0f);

// Read back
TIMOutputCompareHelper<float>::FrequencyInfo info = pwm.GetFrequencyInfo();
// info.frequencyHz ≈ 10000.0
// info.duty ≈ 50.0
```

### Square wave (50% duty)

```cpp
ATIM tim2(TIM2, 84000000u);
TIMOutputCompareHelper<float> wave(tim2, ATIM::Channel::C2);
tim2.SetPeriod(83999); // 84 MHz / 84000 ticks = 1 kHz at prescaler 0
wave.TuneHalfCompare(1000); // 1 kHz square wave
wave.SetState(true);
```

### Several settings in a row

```cpp
ATIM tim2(TIM2, 84000000u);
TIMOutputCompareHelper<float> pwm(tim2, ATIM::Channel::C1);
pwm.SetFrequency(20000.0f);
pwm.SetDuty(75.0f);
pwm.SetState(true);
pwm.EnableCounter(true);
```

## Notes

- `SetFrequencyInfo` applies prescaler, period, and compare inside a critical section to avoid glitches
- `SetFrequency` and `SetDuty` call `GetFrequencyInfo()` first to preserve the other parameter, then call `SetFrequencyInfo` — two register reads + one atomic update
- For 32-bit timers, prescaler is 0 and period is large; for 16-bit timers, the prescaler is computed to fit period into 16 bits. The limits and the clamping are the same as in `ITIMHelper`
- The frequency, duty and pulse arithmetic is done in `float` for a `float` `Type`. For an `IQ` `Type` it is integer arithmetic on the raw value, with the bus clock in Hz, so no `double` is used. `GetFrequencyInfo` converts the result to `Type`
- `TunePrescaler` writes the prescaler that gives the target frequency at the current period: the clock divided by the period, divided by the target, minus one. The register is kept in `[0, 0xFFFF]`, so a negative target gives 0, a zero target gives `0xFFFF`, and a target below the reach of 16 bits gives `0xFFFF`
- A pulse that needs more ticks than the compare register holds is clamped to the register's maximum, so 100 % duty at the slowest output gives `0xFFFF` (16-bit) or `0xFFFFFFFF` (32-bit), not a wrapped 0. A pulse below one tick is written as one tick
