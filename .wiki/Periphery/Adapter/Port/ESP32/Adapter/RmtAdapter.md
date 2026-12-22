# RmtAdapter

Adapter for the ESP32 RMT TX peripheral. It sends a byte buffer as timed pulses: each bit becomes one high part and one low part, the bytes go out most significant bit first, and a reset of low level follows the bits when one is set. The durations are given in nanoseconds and microseconds and are rounded to the nearest tick of the resolution.

Header: `#include <Adapter/Port/ESP32/Common/RmtAdapterESP.h>` (class `ARmt`, implementation of `RmtAdapter`, which is declared in `#include <Adapter/Port/ESP32/Adapter/RmtAdapter.h>`)

> **Note:** This adapter does not use a template parameter. ESP-IDF manages the channel and the encoders internally.

## Parameters

```cpp
struct Parameters {
    int pin = -1;
    uint32 resolutionHz = 20000000U;
    uint32 memorySymbols = 0U;
    bool useDma = false;
    BitTiming timing;
};

struct BitShape {
    uint32 highNanoseconds = 0U;
    uint32 lowNanoseconds = 0U;
};

struct BitTiming {
    BitShape zero;
    BitShape one;
    uint32 resetMicroseconds = 0U;
};
```

| Field | Default | Description |
|-------|---------|-------------|
| `pin` | `-1` | Output GPIO. A value below zero is refused |
| `resolutionHz` | `20000000U` | Tick rate of the channel. At 20 MHz one tick is 50 ns |
| `memorySymbols` | `0U` | Symbols of one memory block. Zero takes the smallest block of the chip (see the table below) |
| `useDma` | `false` | DMA for the channel. A chip without DMA for the RMT returns `notSupported` |
| `timing.zero` | `{ 0, 0 }` | High and low durations of a 0 bit, in nanoseconds. Each must round to 1 to 32767 ticks |
| `timing.one` | `{ 0, 0 }` | High and low durations of a 1 bit, in nanoseconds. Each must round to 1 to 32767 ticks |
| `timing.resetMicroseconds` | `0U` | Low time after the bits, in microseconds. Zero sends no reset. A reset must round to 1 to 65534 ticks |

A bit duration is one symbol half, and one symbol half holds at most 32767 ticks, the 15-bit duration of an RMT symbol (`components/hal/include/hal/rmt_types.h:31-35`). The reset is sent as one symbol of two low halves, each at most 32767 ticks, as `examples/peripherals/rmt/led_strip/main/led_strip_encoder.c:106-112` splits it.

## Chip Limits

The limits come from `components/soc/<chip>/include/soc/soc_caps.h` of ESP-IDF v5.5.2. The minimum of `memorySymbols` is `SOC_RMT_MEM_WORDS_PER_CHANNEL`, and it must be even (`components/esp_driver_rmt/src/rmt_tx.c:244-245`).

| Chip | TX channels per group | Words per channel (minimum `memorySymbols`) | DMA | Source |
|------|-----------------------|---------------------------------------------|-----|--------|
| ESP32 | 8 | 64 | no | `esp32/include/soc/soc_caps.h:280, 283`; no `SOC_RMT_SUPPORT_DMA` in lines 278-286 |
| ESP32-S3 | 4 | 48 | yes | `esp32s3/include/soc/soc_caps.h:282, 285, 296` |
| ESP32-P4 | 4 | 48 | yes | `esp32p4/include/soc/soc_caps.h:436, 439, 449` |
| ESP32-C6 | 2 | 48 | no | `esp32c6/include/soc/soc_caps.h:319, 322`; no `SOC_RMT_SUPPORT_DMA` |

The DMA check is the one the driver makes: `rmt_new_tx_channel()` returns `ESP_ERR_NOT_SUPPORTED` when `with_dma` is set on a chip without `SOC_RMT_SUPPORT_DMA` (`components/esp_driver_rmt/src/rmt_tx.c:246-253`). The adapter returns `notSupported` before any driver call.

## Constructor

```cpp
ARmt();
```

## API

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(Parameters val)` | `ResultStatus` | Creates the channel and its encoders. Returns `busy` while a frame runs |
| `Transmit(const uint8* bytes, uint32 size)` | `ResultStatus` | Starts a frame. Returns `busy` while a frame runs and `invalidParameter` for empty data |
| `IsBusy()` | `bool` | True from the start of a frame until its last transmission ends |
| `Wait(uint32 timeoutMs)` | `ResultStatus` | Waits for the frame to end: `ok`, `timeout`, or `noInit` without parameters |
| `SetOnComplete(handler)` | `void` | Replaces `onComplete` |
| `Deinitialization()` | `ResultStatus` | Releases the channel and the encoders |

`SetParameters()` returns:

| Status | When |
|--------|------|
| `ok` | The channel is enabled and the frame can be sent |
| `invalidParameter` | A pin below zero, a duration or reset outside its tick range, or `memorySymbols` odd or below the chip minimum. No driver call is made |
| `notSupported` | `useDma` on a chip without DMA for the RMT. No driver call is made |
| `busy` | A frame runs. The old channel is kept |
| `notAvailable` | The driver has no free channel |
| `error` | Any other driver failure. The handles made by the call are freed |

## Frame

A frame is two transactions on the channel. The first sends the bytes through a bytes encoder, one symbol per bit. The second sends one reset symbol through a copy encoder. Without a reset time only the first is sent. Both use `trans_queue_depth` 2 and an end-of-transmission level of 0, so the line is low between frames.

The driver reads the bytes while the frame runs, so the caller keeps the buffer unchanged until `IsBusy()` is false (`components/esp_driver_rmt/include/driver/rmt_tx.h:96`). When the reset cannot be queued, the bytes still go out, the status of the failed call is returned, and `onComplete` runs when the bytes end.

## Callbacks

| Callback | Type | Description |
|----------|------|-------------|
| `onComplete` | `Callback::Function<void()>` | Runs in the driver's interrupt after the last transmission of a frame ends (`components/esp_driver_rmt/include/driver/rmt_tx.h:20-27`). When the reset cannot be queued after the bytes have already ended, it runs inside `Transmit()`. It must not block |

`onComplete` is not called after `Deinitialization()`. The driver's callback is cleared before the channel is disabled.

## Deinitialization

`Deinitialization()` clears the frame count and the done callback, disables the channel, deletes the encoders, and deletes the channel, in that order. It does not wait for a frame that runs: the driver stops the channel in its run state (`components/esp_driver_rmt/src/rmt_tx.c:810-835`). A failing step returns `error` and keeps the handles it did not free, so a second call finishes the work. Until the next successful `SetParameters()`, `Transmit()` returns `noInit`. The destructor releases an initialized adapter.

## Usage Example

```cpp
ARmt pulses;

RmtAdapter::Parameters parameters;
parameters.pin = 18;
parameters.timing.zero.highNanoseconds = 350U;
parameters.timing.zero.lowNanoseconds = 950U;
parameters.timing.one.highNanoseconds = 700U;
parameters.timing.one.lowNanoseconds = 600U;
parameters.timing.resetMicroseconds = 300U;

if (pulses.SetParameters(parameters) == ResultStatus::ok) {
    pulses.SetOnComplete(OnFrameEnd);
}

uint8 frame[3] = { 0xFF, 0x00, 0x80 };
pulses.Transmit(frame, sizeof(frame));
pulses.Wait(100U);
```

With the 20 MHz default, the example gives 7 and 19 ticks for a 0 bit, 14 and 12 ticks for a 1 bit, and 6000 ticks for the reset.
