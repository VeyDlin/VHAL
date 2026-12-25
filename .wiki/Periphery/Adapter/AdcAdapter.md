# AdcAdapter

Abstract adapter for ADC (Analog-to-Digital Converter) peripherals. Supports multi-channel scanning, regular and injected conversion groups, configurable resolution, DMA integration, and interrupt-driven conversion.

Header: `#include <Adapter/AdcAdapter.h>`

## Template Parameters

```cpp
template<typename HandleType, typename DmaHandleType = void*>
class AdcAdapter : public IAdapter;
```

- `HandleType` — platform-specific ADC register structure
- `DmaHandleType` — DMA handle type (optional, defaults to `void*`)

## Option Types

| Type | Base | Description |
|------|------|-------------|
| `TriggerSourceOption` | `IOption<uint32>` | Conversion trigger source (platform-specific values) |
| `CommonSamplingOption` | `IOption<uint32>` | Common sampling time (platform-specific values) |

## Parameters

```cpp
struct Parameters {
    ScanMode scanMode = ScanMode::Enable;
    Resolution resolution = Resolution::B12;
    DataAlignment dataAlignment = DataAlignment::Right;
};
```

## Regular & Injected Groups

```cpp
struct RegularParameters {
    TriggerSourceOption triggerSource;
    ContinuousMode continuousMode = ContinuousMode::Single;
};

struct RegularChannel {
    uint8 channel;
    uint32 maxSamplingTimeNs;
};

struct InjectedParameters {
    TriggerSourceOption triggerSource;
    ContinuousMode continuousMode = ContinuousMode::Single;
};

struct InjecteChannel {
    uint8 channel;
    uint32 maxSamplingTimeNs;
};
```

## Enums

| Enum | Values | Description |
|------|--------|-------------|
| `Resolution` | `B6`, `B8`, `B10`, `B12`, `B14`, `B16` | ADC resolution in bits |
| `Irq` | `Conversion`, `Injected`, `Watchdog`, `Sampling`, `ConfigReady` | Interrupt sources |
| `Error` | `None`, `Overrun`, `ModeFault`, `FrameFormat`, `AdcConfig` | Error types |

## API

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(Parameters val)` | `ResultStatus` | Apply base configuration |
| `ConfigRegularGroup(RegularParameters, initializer_list<RegularChannel>)` | `ResultStatus` | Configure regular conversion group |
| `ConfigInjectedGroup(initializer_list<InjecteChannel>)` | `ResultStatus` | Configure injected conversion group |
| `ConfigInjectedGroup(InjectedParameters, initializer_list<InjecteChannel>)` | `ResultStatus` | Configure injected conversion group with its trigger and mode |
| `StartInjected()` | `ResultStatus` | Start the injected group (software trigger) or arm its external trigger, and enable its end interrupt |
| `ReadInjected(uint8 rank)` | `Result<uint16>` | Result of injected rank 1 to 4 (`notSupported` in the base) |
| `ReadInjectedGroup(std::span<uint16> out)` | `ResultStatus` | Start the group, wait for its end, and copy each rank into `out` |
| `SetWatchdog(const WatchdogParameters&)` | `ResultStatus` | Thresholds and channels of one analog watchdog; enables it and its interrupt (`notSupported` in the base) |
| `DisableWatchdog(uint8 number)` | `ResultStatus` | Disables one analog watchdog and its interrupt (`notSupported` in the base) |
| `SetSamplingEvent(bool enable)` | `ResultStatus` | Enables or disables the end-of-sampling interrupt, which calls `onInterrupt(Irq::Sampling, 0)` (`notSupported` in the base) |
| `Read<DataType>()` | `Result<DataType>` | Synchronous single conversion |
| `ReadArray<DataType>(DataType* buffer)` | `ResultStatus` | Synchronous read of one value through a pointer, as `ReadArray(buffer, 1)` does |
| `ReadArray<DataType>(DataType* buffer, uint32 size)` | `ResultStatus` | Synchronous multi-channel read. A C array needs its count: `ReadArray(buffer)` with a C array does not compile |
| `ReadAsync<DataType>(DataType& data)` | `ResultStatus` | Start async conversion |
| `ReadArrayAsync<DataType>(DataType* buffer)` | `ResultStatus` | Start an async read of one value through a pointer, as `ReadArrayAsync(buffer, 1)` does |
| `ReadArrayAsync<DataType>(DataType* buffer, uint32 size)` | `ResultStatus` | Start async multi-channel read. A C array needs its count, as for `ReadArray` |
| `Calibration()` | `ResultStatus` | Run ADC self-calibration |
| `SetTimeout(uint32 val)` | `void` | Set conversion timeout (ms) |
| `SetTimeout(std::chrono::milliseconds)` | `ResultStatus` | The same in a duration. A negative duration, or one above 2^32 - 1 ms, returns `invalidParameter` and the timeout stays as it was |
| `SetDma(DmaHandleType* dma)` | `void` | Attach DMA adapter for transfers |
| `IrqHandler()` | `void` | Call from ADC IRQ |
| `AbortRegular()` | `void` | Abort regular group conversion |
| `AbortInjected()` | `void` | Abort injected group |
| `AbortAll()` | `void` | Abort all conversions |

On STM32 (F1, F4, G0 and G4), the DMA path is compiled only when the family's DMA module is enabled, `#define VHAL_STM32_<family>_DMA` (for example `VHAL_STM32_F1_DMA`). With the define, the adapter has the `SetDma()` override, the DMA branch of `ReadByteArrayAsync()`, and the DMA checks. Without it, the adapter derives from `AdcAdapter<ADC_TypeDef>`, includes no DMA adapter header, and has no `SetDma()` override or DMA code, so an application that does not use DMA pays nothing for it. The reads of G0 and G4 still clear the ADC's DMA request bits, and the G0 watchdog 1 write still goes through the `CFGR1` helper, in every build.

On STM32 G0, attach the DMA adapter with `SetDma()` before starting a DMA-backed read. `SetDma()` installs the DMA completion and error callbacks used by the ADC adapter. DMA behavior is port-specific; this wiring is not provided by every ADC port. On STM32 G0, `ReadByteArrayAsync()` with a DMA attached checks the DMA first, before the ADC is touched. The DMA's request must be ADC1 (the G0 has one ADC, RM0444 section 11.3, Table 55) and the pointer must be ADC1. The direction is peripheral-to-memory, the address mode `FixedToIncrementing`, and the width one byte per sample at 6 and 8-bit resolution or one halfword at 10 and 12-bit; 6 and 8-bit with left alignment is refused too. A mismatch returns `invalidParameter`. The request mode follows the DMA's circular mode, not the continuous mode: a normal DMA takes one shot (`DMACFG = 0`), a circular DMA the circular request (`DMACFG = 1`), as RM0444 section 15.5.5 describes. `CFGR1` may be written only while the ADC is disabled (RM0444 section 15.12.4), so the DMA bits, the synchronous and interrupt reads' clearing of those bits, and watchdog 1 go through one helper: with the ADC enabled it stops a running group, disables the ADC, writes the bits and enables the ADC again, and a wait that runs out returns `timeout`. Watchdog 1 then starts a stopped group again, so a continuous read keeps its state and buffer position; the conversions during the gap are lost, and the write costs a stop, a disable and an enable while the ADC is on. The port page is [G0](Port/STM32/G0/AdcAdapterG0.md).

On STM32 G4, `ReadByteArrayAsync()` with a DMA attached reads the regular group from `ADC_DR` into the buffer, with the count in bytes. `CheckDma()` runs first and refuses with `invalidParameter`, before the ADC is touched, when the DMA does not serve the instance. The DMA's request must be the DMAMUX request of the ADC: ADC1 is request 5, and ADC2 to ADC5 are requests 36 to 39 (RM0440 section 13.3.2, Table 93). It must also move peripheral-to-memory with the address mode `FixedToIncrementing`, and its width is one byte per sample at 6 and 8-bit resolution or one halfword at 10 and 12-bit. At 6 and 8-bit resolution with left alignment the start is refused too. The DMA's circular mode sets the ADC's request mode: a normal DMA takes one shot (`DMACFG = 0`), and a circular DMA takes the circular request (`DMACFG = 1`), as RM0440 section 21.4.26 "Managing conversions using the DMA" describes. A complete transfer reports `Irq::Conversion` once, and a DMA error reports `Error::Overrun`. `AbortRegular()` stops the DMA and clears the ADC's request. Every write of the request first stops a running regular conversion, because DMACFG and DMAEN are written only while ADSTART = 0 (RM0440 sections 21.4.17 and 21.7.4). The stop is bounded by the adapter timeout, and a stop that does not finish returns `timeout`. The port page is [G4](Port/STM32/G4/AdcAdapterG4.md).

On STM32 F4, `ReadByteArrayAsync()` with a DMA set reads the regular data register into the buffer, and the port checks the DMA first. The DMA must be on DMA2 and on the stream and request of its instance (RM0090 Table 44): ADC1 on channel 0 of streams 0 and 4, ADC2 on channel 1 of streams 2 and 3, ADC3 on channel 2 of streams 0 and 1; the F411 has ADC1 only (RM0383 Table 28). It must move peripheral-to-memory with the peripheral address fixed, and one item per sample: a byte at 6 and 8-bit, a halfword at 10 and 12-bit. Six and 8-bit results with left alignment are refused. A mismatch returns `invalidParameter`, and nothing is started. The request mode follows the DMA's circular mode: `DDS` is set for a circular DMA and cleared for a normal one, and `DMA` is written 0 and then 1 at each start, since with `DDS` cleared the hardware does not clear it after the last transfer (RM0090 13.8.1 and 13.13.3, RM0383 11.8.1 and 11.12.3). A normal transfer's completion turns the overrun interrupt off, and a DMA error reports `Overrun`. The port page is [F4](Port/STM32/F4/AdcAdapterF4.md).

On STM32 F1, `ReadByteArrayAsync()` with a DMA set reads the regular data register into the buffer, with the count in bytes. `CheckDma()` runs first: ADC1 takes the request of DMA1 channel 1 and ADC3 the request of DMA2 channel 5 (RM0008 13.3.7, Tables 78 and 79). ADC2 has no DMA request (RM0008 11.8), so a DMA set on it returns `notSupported`. A wrong request, direction, address mode or item (the F1 converts 12 bits, so a halfword) returns `invalidParameter`, and nothing is started. The F1 has one request bit, CR2.DMA, and no DDS bit or overrun flag (RM0008 11.12.1 and 11.12.3), so the DMA's circular mode does not change the request. A normal DMA clears CR2.DMA at its transfer complete, and a circular DMA keeps it. A complete transfer reports `Irq::Conversion` once, and a DMA error reports `Error::Overrun`. `AbortRegular()` stops the DMA and clears CR2.DMA. The port page is [F1](Port/STM32/F1/AdcAdapterF1.md).

## Callbacks

| Callback | Type | Description |
|----------|------|-------------|
| `onInterrupt` | `Callback::Function<void(Irq, uint8 channel)>` | Conversion complete (with channel number) |
| `onError` | `Callback::Function<void(Error)>` | Conversion error |

Replace a callback while its interrupt may run with its setter: `SetOnInterrupt(handler)` and `SetOnError(handler)`. See [Changing a callback while its interrupt may run](IAdapter.md#changing-a-callback-while-its-interrupt-may-run).

## ESP32 Port

`AAdc` is `AdcAdapterESP` (`Periphery/Adapter/Port/ESP32/Common/AdcAdapterESP.h`), built on the ESP-IDF `esp_adc` oneshot and calibration API. `HandleType` is `void`.

```cpp
AAdc(adc_unit_t unit);
```

The project must list the `esp_adc` ESP-IDF component in `REQUIRES` of its `main/CMakeLists.txt`.

- Resolution: `SetParameters()` returns `ResultStatus::notSupported` when the resolution is outside `SOC_ADC_RTC_MIN_BITWIDTH` to `SOC_ADC_RTC_MAX_BITWIDTH`. On classic ESP32 this range is 9 to 12 bits. Samples wider than 8 bits are read as 16-bit values.
- Regular groups hold up to 8 channels. `ConfigInjectedGroup()` returns `notSupported`. `maxSamplingTimeNs` is not used on ESP32.
- `SetAttenuation(AttenuationOption val)` takes one of `AAdc::Attenuation::Db0`, `Db2_5`, `Db6`, `Db12` (default `Db12`). The value applies to channels configured after the call, so call it before `ConfigRegularGroup()`. Channels already configured keep their attenuation.
- `Calibration()` creates calibration data for every configured channel of the regular group. Call it after `ConfigRegularGroup()`. It returns `noInit` before `SetParameters()`, `notReady` when no channel is configured, `notSupported` when the ESP-IDF build has no calibration scheme, and `error` on driver failure. Reconfiguring a rank discards its calibration, so run `Calibration()` again.
- `ReadVoltage(uint8 rank = 1)` converts the channel of the given rank and returns `Result<uint32>` in millivolts. Errors: `noInit` before `SetParameters()`, `outOfRange` when the rank is not configured, `notReady` when that rank has no calibration, `error` on driver failure.
- `RawToVoltage(uint32 raw, uint8 rank = 1)` converts a raw sample for the given rank without starting a conversion and returns `Result<uint32>` in millivolts. Errors: `outOfRange`, `notReady`, `error`.
- `ReadByteArrayAsync` (`ReadAsync`, `ReadArrayAsync`) returns `notSupported`.

Reading a voltage in millivolts:

```cpp
AAdc adc1(ADC_UNIT_1);

adc1.SetParameters({
    .resolution = AAdc::Resolution::B12
});

adc1.SetAttenuation(AAdc::Attenuation::Db12);
adc1.ConfigRegularGroup({ .continuousMode = AAdc::ContinuousMode::Single }, { { 0, 0 } }); // ADC1 channel 0
adc1.Calibration();

Result<uint32> voltage = adc1.ReadVoltage(1);
if (voltage.IsOk()) {
    uint32 millivolts = voltage.Value();
}
```

## Deinitialization on ESP32

`Deinitialization()` deletes the calibration handles first, then the oneshot unit with `adc_oneshot_del_unit()`. The driver frees the unit only when it is in use (`components/esp_adc/adc_oneshot.c`). A failed unit delete returns `error` and keeps the unit handle, so a second call finishes the work. After a successful call, `ReadVoltage()`, `RawToVoltage()`, `Calibration()` and the regular reads return `noInit` until the next successful `SetParameters()`. The channel table is cleared only once the unit is gone. The destructor calls `Deinitialization()` only for an initialized adapter.

## Deinitialization on ENS 001

`Deinitialization()` stops a running conversion, clears the start bit (`ADC_CTRL` bit 8) and the enable bit (`ADC_CTRL` bit 0), clears the end-of-conversion and overrun interrupt enables (`ADC_IER`), and clears the pending flags. The device header names no reset bit for this block, so the other registers keep the values `Initialization()` wrote. The clock gate (`APB_CLKEN` bit 13) stays on, because the BSP owns the clock and does it in `afterPeripheryDeinitialization`. A failing before-hook changes nothing. After a successful call, the operations that return a status return `noInit` until the next `SetParameters()`. The destructor turns an initialized port off.

## BSP Configuration Example

```cpp
// Bsp.h
class Bsp {
public:
    static AAdc adc1;
};

// Bsp.cpp
AAdc Bsp::adc1 = { ADC1 };

void Bsp::InitAdapterPeripheryEvents() {
    adc1.beforePeripheryInitialization = []() {
        LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_ADC);

        // Configure analog input pins
        AGpio::AnalogInit({ GPIOA, 0 }); // Channel 0
        AGpio::AnalogInit({ GPIOA, 1 }); // Channel 1

        NVIC_SetPriority(ADC1_IRQn, 2);
        NVIC_EnableIRQ(ADC1_IRQn);

        return ResultStatus::ok;
    };
}

// DeviceIrq.cpp
void ADC1_IRQHandler() {
    Bsp::adc1.IrqHandler();
}
```

## Usage Example

```cpp
Bsp::adc1.SetParameters({
    .scanMode = AAdc::ScanMode::Enable,
    .resolution = AAdc::Resolution::B12,
    .dataAlignment = AAdc::DataAlignment::Right
});

Bsp::adc1.ConfigRegularGroup(
    { .continuousMode = AAdc::ContinuousMode::Single },
    { { 0, 5000 }, { 1, 5000 } } // channel, maxSamplingTimeNs
);

Bsp::adc1.Calibration();

// After configuring Bsp::dma1ch1 for the ADC transfer, attach it on STM32 G0.
Bsp::adc1.SetDma(&Bsp::dma1ch1);

// Single conversion
auto result = Bsp::adc1.Read<uint16>();
if (result.IsOk()) {
    uint16 adcValue = result.Value();
}
```


## Analog watchdog thresholds

`WatchdogParameters` holds `low` and `high` in result units at the current resolution, right aligned as `Read` returns them. At 8 bits the range is 0 to 255. The default `high` is `WatchdogParameters::FullScale` (0xFFFF), which means the top of the range, `(1 << n) - 1`. Any other `high` above that range is `invalidParameter`.

The port converts the thresholds into its register format with the same rule on every port:

- A watchdog that compares the full resolution, or more bits, takes the value shifted up. Nothing is refused for this reason.
- A watchdog that compares fewer bits than the resolution, such as the G4 watchdogs 2 and 3 with 8 bits, needs `low` to be a multiple of 2 to the power `n - 8`, and `high` to be one less than such a multiple, or `FullScale`. Any other value is `invalidParameter`. Nothing is rounded.

The default parameters are accepted on every watchdog of every port.
