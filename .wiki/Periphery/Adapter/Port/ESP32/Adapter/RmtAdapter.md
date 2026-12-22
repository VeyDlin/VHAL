# RmtAdapter

Adapter for the ESP32 RMT TX peripheral. It sends a byte buffer as timed pulses: each bit becomes one high part and one low part, the bytes go out most significant bit first, and a reset of low level follows the bits when one is set. The durations are given in nanoseconds and microseconds and are rounded to the nearest tick of the resolution.

Header: `#include <Adapter/Port/ESP32/Common/RmtAdapterESP.h>` (class `ARmt`, implementation of `RmtAdapter`, which is declared in `#include <Adapter/Port/ESP32/Adapter/RmtAdapter.h>`)

> **Note:** The adapter creates the channel and its encoders with the driver in `SetParameters()`, and frees them in `Deinitialization()`.

## Parameters

`Parameters` has the fields below. `timing` is a `BitTiming`, which holds `zero` and `one` (each a `BitShape` with `highNanoseconds` and `lowNanoseconds`) and `resetMicroseconds`.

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
| ESP32-C3 | 2 | 48 | no | `esp32c3/include/soc/soc_caps.h:42, 246, 249`; no `SOC_RMT_SUPPORT_DMA` |

The DMA check is the one the driver makes: `rmt_new_tx_channel()` returns `ESP_ERR_NOT_SUPPORTED` when `with_dma` is set on a chip without `SOC_RMT_SUPPORT_DMA` (`components/esp_driver_rmt/src/rmt_tx.c:246-253`). The adapter returns `notSupported` before any driver call.

The adapter was run on a classic ESP32, and on an ESP32-P4 with and without DMA: an RMT receiver on the same pin read the frames back. For the ESP32-S3 and the ESP32-C3 it is only built with ESP-IDF v5.5.2, not run. The host tests compile the DMA branch against the classic ESP32 headers only.

## Constructor

The constructor takes no arguments: `ARmt pulses;`. The copy constructor and the copy assignment are deleted: a copy would share the channel and its callback context.

## API

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(Parameters val)` | `ResultStatus` | Creates the channel and its encoders. Returns `busy` while a frame runs |
| `Transmit(const uint8* bytes, uint32 size)` | `ResultStatus` | Starts a frame. Returns `busy` while a frame runs and `invalidParameter` for empty data |
| `IsBusy()` | `bool` | True from the start of a frame until its last transmission ends |
| `Wait(uint32 timeoutMs)` | `ResultStatus` | Waits for the frame to end: `ok`, `timeout`, or `noInit` without parameters |
| `SetOnComplete(handler)` | `void` | Replaces `onComplete` |
| `Deinitialization()` | `ResultStatus` | Releases the channel and the encoders (see Deinitialization) |

`SetParameters()` returns:

| Status | When |
|--------|------|
| `ok` | The channel is enabled and the frame can be sent |
| `invalidParameter` | A pin below zero, a duration or reset outside its tick range, or `memorySymbols` odd or below the chip minimum. No driver call is made |
| `notSupported` | `useDma` on a chip without DMA for the RMT. No driver call is made |
| `busy` | A frame runs. The old channel is kept and no driver call is made |
| `notAvailable` | The driver has no free channel |
| `error` | Any other driver failure. The handles made by the call are freed. A handle that cannot be freed is kept, and the next `SetParameters()`, the next `Deinitialization()` or the destructor frees it |

The driver's `ESP_ERR_INVALID_ARG` is reported as `invalidParameter`, and its `ESP_ERR_NOT_FOUND` as `notAvailable`.

## Frame

A frame is two transactions on the channel. The first sends the bytes through a bytes encoder, one symbol per bit. The second sends one reset symbol through a copy encoder. Without a reset time only the first is sent. Both use `trans_queue_depth` 2 and an end-of-transmission level of 0, so the line is low between frames.

The driver reads the bytes while the frame runs, so the caller keeps the buffer unchanged until `IsBusy()` is false (`components/esp_driver_rmt/include/driver/rmt_tx.h:96`). When the reset cannot be queued, the bytes still go out, the status of the failed call is returned, and `onComplete` runs when the bytes end.

A flash write or erase during a frame is not safe. The transmit interrupt is allocated without `ESP_INTR_FLAG_IRAM` unless `CONFIG_RMT_TX_ISR_CACHE_SAFE` is set (`components/esp_driver_rmt/src/rmt_private.h:62-66`, used by `rmt_tx.c:309`), so the interrupt that refills the channel memory cannot run while the cache is off. A frame longer than the channel memory then goes out wrong. Do not write the flash while `IsBusy()` is true. The page of the WS2812B_SK6812 driver gives the same advice.

## Callbacks

| Callback | Type | Description |
|----------|------|-------------|
| `onComplete` | `Callback::Function<void()>` | Runs in the driver's interrupt after the last transmission of a frame ends (`components/esp_driver_rmt/include/driver/rmt_tx.h:20-27`). When the reset cannot be queued after the bytes have already ended, it runs inside `Transmit()`. It must not block |

`onComplete` is not called after `Deinitialization()` returns, with one exception: an interrupt that was already running when `Deinitialization()` began may call it once after the call returns. The driver's callback is cleared before the channel is disabled.

## Unsupported Options

`CONFIG_RMT_TX_ISR_CACHE_SAFE` is not supported. With that option the driver refuses a done callback that is not in IRAM and an adapter context outside internal RAM (`components/esp_driver_rmt/src/rmt_tx.c:513, 516`), and a payload outside internal RAM (`rmt_tx.c:534`). The adapter reports the first two as `invalidParameter` from `SetParameters()`, and the payload as `invalidParameter` from `Transmit()`.

## Deinitialization

`Deinitialization()` clears the done callback, disables the channel, clears the frame count, deletes the channel, and then deletes the encoders. The frame count is cleared after the disable, so `IsBusy()` stays true while the driver still reads the caller's bytes.

The classic ESP32 has no asynchronous stop. Its driver's disable fills the channel memory with an end marker and busy-waits until the running transmission reports done (`components/esp_driver_rmt/src/rmt_tx.c:828-840`). The call can therefore last as long as the peripheral takes to report the end, and it is not bounded on that chip.

A failing step returns `error`, and the adapter stays `deinitialized`: `Transmit()`, `Wait()` and the other calls return `noInit` until the next successful `SetParameters()`. The handles that were not freed are kept, and a second `Deinitialization()` or the destructor frees them. The destructor releases every handle that is still allocated.

## Usage Example

```cpp
#include <driver/rmt_tx.h>
#include <Adapter/Port/ESP32/Common/RmtAdapterESP.h>

void OnFrameEnd() {
}


void SendPulses() {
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
    pulses.Transmit(frame, static_cast<uint32>(sizeof(frame)));
    pulses.Wait(100U);
}
```

With the 20 MHz default, the example gives 7 and 19 ticks for a 0 bit, 14 and 12 ticks for a 1 bit, and 6000 ticks for the reset.
