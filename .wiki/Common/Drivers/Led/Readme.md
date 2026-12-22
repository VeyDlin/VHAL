# WS2812B_SK6812

A driver for the single-wire addressable LEDs WS2812B, WS2812B-V5 and SK6812. The driver keeps the frame in colour-order bytes and hands it to a transport. Two transports come with it: `RmtLedTransport` on the RMT peripheral, and `SpiLedTransport` on an SPI bus. A transport is a compile-time plug-in, so an own transport needs no base class.

Headers: `Drivers/Led/WS2812B_SK6812/WS2812B.h` (the strip, `LedOrder`), `LedStripTransport.h` (the concept), `RmtLedTransport.h`, `SpiLedTransport.h` (with `SpiLedCode`, `Ws2812bSpiCode`, `Ws2812bV5Sk6812SpiCode`).

## Which transport for which part

| Part | RMT (`RmtLedTransport`) | SPI, 3-bit code (`Ws2812bSpiCode`) | SPI, 4-bit code (`Ws2812bV5Sk6812SpiCode`) |
|------|-------------------------|-------------------------------------|---------------------------------------------|
| WS2812B | yes | yes, the only part of the 3-bit code | no |
| WS2812B-V5 | yes | no | yes |
| SK6812 | yes | no | yes |

The 3-bit code cannot meet the WS2812B-V5 or SK6812 windows at any clock. For WS2812B-V5 a 0 has a one-bit high part, which must be at most 380 ns, and a 1 has a one-bit low part, which must be at least 580 ns. For SK6812 a 1 has a one-bit low part, which must be at least 450 ns, and a two-bit high part, which must be at most 750 ns, so one bit is at most 375 ns. No bit time meets both limits in either part (the windows are in the table of the RMT timing above). The RMT transport carries the one timing set that sits inside all three windows, so it is the one transport for mixed strips.

## Usage with RMT

```cpp
#include <Drivers/Led/WS2812B_SK6812/WS2812B.h>
#include <Drivers/Led/WS2812B_SK6812/RmtLedTransport.h>
#include <Adapter/Port/ESP32/Adapter/RmtAdapter.h>

void Blink(RmtAdapter& pulses) {
	RmtAdapter::Parameters parameters;
	parameters.pin = 18;
	parameters.timing = RmtLedTransport<RmtAdapter>::Timing();
	pulses.SetParameters(parameters);

	RmtLedTransport<RmtAdapter> transport(pulses);
	WS2812B<8U, LedOrder::Grb, RmtLedTransport<RmtAdapter>> strip(transport);
	strip.Fill(Colors::URgb{ 16, 0, 0 });
	strip.Show();
}
```

The ESP32 adapter is `ARmt` (`Adapter/Port/ESP32/Common/RmtAdapterESP.h`, see the RmtAdapter page); it is passed to `RmtLedTransport<ARmt>` the same way.

## Timing of the RMT transport

`RmtLedTransport<RmtType>::Timing()` gives one set for the three parts: a 0 is 350 ns high and 950 ns low, a 1 is 700 ns high and 600 ns low, and the reset is 300 us. Each bit period is 1.3 us. The windows of the three switching tables:

| Part | T0H | T1H | T0L | T1L | Reset | Source |
|------|-----|-----|-----|-----|-------|--------|
| WS2812B | 0.25-0.55 us | 0.65-0.95 us | 0.70-1.00 us | 0.30-0.60 us | above 50 us | [WS2812B.pdf](https://cdn-shop.adafruit.com/datasheets/WS2812B.pdf), page 3 (0.4, 0.8, 0.85, 0.45 us, each +/- 150 ns) |
| WS2812B-V5 | 0.22-0.38 us | 0.58-1.00 us | 0.58-1.00 us | 0.58-1.00 us | above 280 us | [WS2812B_V5WDatasheet_V6.1_EN.pdf](https://www.world-semi.com/web/userfiles/productfile/WS2812B_V5WDatasheet_V6.1_EN.pdf), page 4 (the document footer says WS2812B-V6, V1.5) |
| SK6812 | 0.15-0.45 us | 0.45-0.75 us | 0.75-1.05 us | 0.45-0.75 us | 80 us | [SK6812 datasheet](https://cdn-shop.adafruit.com/product-files/1138/SK6812+LED+datasheet+.pdf), page 5 (0.3, 0.6, 0.9, 0.6 us, each +/- 0.15 us) |

The set lies inside every window. The 600 ns T1L is the upper edge of the WS2812B window, so the RMT tick must not round it above 600 ns. With the default 20 MHz resolution the ticks are 7, 19, 14 and 12, and the reset is 6000 ticks.

Input-high level, as the sheets state it: WS2812B VIH min 0.7 VDD (page 3); WS2812B-V5 VIH min 0.55 VDD (page 3); SK6812 VIH typ 3.4 V at VDD 5 V (page 4). At VDD 5 V the minima are 3.5 V for the WS2812B and 2.75 V for the WS2812B-V5, so a 3.3 V logic high is below the WS2812B minimum and above the WS2812B-V5 minimum.

## SPI codes

Each LED bit is one code of SPI bits, most significant bit first. A 0 is `zeroPattern` and a 1 is `onePattern`; both start with 1 and end with 0.

| Code | Bits per LED bit | 0 | 1 | Clock window | One SPI bit | Parts |
|------|------------------|---|---|--------------|-------------|-------|
| `Ws2812bSpiCode` | 3 | 100 | 110 | 2105264 to 2857142 Hz | 350 to 475 ns | WS2812B |
| `Ws2812bV5Sk6812SpiCode` | 4 | 1000 | 1100 | 3000000 to 3200000 Hz | 312.5 to 333.3 ns | WS2812B-V5, SK6812 |

Both codes take a reset of 300 us, sent as zero bytes at the maximum clock. The limits of the three parts are checked at both ends of each window by the host test `TestTimingWithinTheDatasheets`.

### Clock table

The table gives the result of `Init()` for a clock that the port could read back. `Init()` itself requests 2857142 Hz for the 3-bit code and 3200000 Hz for the 4-bit code, and accepts the transport only when the clock read back is inside the window.

| Clock read back | One SPI bit | Code | Result of `Init()` |
|-----------------|-------------|------|--------------------|
| 1.3125 MHz | 762 ns | 3-bit | refused: below 2105264 Hz, the window minimum (the 1 low part would be 762 ns, above the 600 ns of the WS2812B window) |
| 2.105264 MHz | 475 ns | 3-bit | accepted, the window minimum |
| 2.4 MHz | 417 ns | 3-bit | accepted |
| 2.5 MHz | 400 ns | 3-bit | accepted |
| 2.625 MHz | 381 ns | 3-bit | accepted |
| 2.857142 MHz | 350 ns | 3-bit | accepted, the window maximum |
| 2.625 MHz | 381 ns | 4-bit | refused: below 3000000 Hz |
| 3.0 MHz | 333 ns | 4-bit | accepted, the window minimum |
| 3.2 MHz | 312.5 ns | 4-bit | accepted, the window maximum |

`Init()` requests the window maximum and reads the clock back with `ClockHz()`. The STM32 F4 port takes the first divider at or below the request (`Periphery/Adapter/Port/STM32/F4/SpiAdapterF4.h:352-362`). On an 84 MHz F4 bus the dividers are 42, 21, 10.5, 5.25, 2.625 and 1.3125 MHz. The request of 2857142 Hz gives 2.625 MHz, which the 3-bit code accepts. The request of 3200000 Hz also gives 2.625 MHz, which the 4-bit code refuses, so that bus runs the 3-bit code only.

### Which ports have a background write

Only the ESP32 port overrides `BeginWriteBytes` (`Periphery/Adapter/Port/ESP32/Common/SpiAdapterESP.h`). Every other port uses the base class, which returns notSupported (`Periphery/Adapter/SpiAdapter.h:361-367`). On those ports `Send()` makes a synchronous `WriteArray`, and the frame has ended when `Send()` returns.

## Synchronous write

A synchronous write blocks for the whole frame. Its time is the coded bytes times 8 divided by the clock. For 60 GRB pixels with the 3-bit code at 2.5 MHz the frame is 60 x 3 x 3 = 540 coded bytes, so `Send()` blocks for 540 x 8 / 2.5 MHz = 1.73 ms.

The STM32 F1, F4, G0 and G4 ports write the frame from the CPU, in a loop that waits for each TXE flag (`Periphery/Adapter/Port/STM32/F4/SpiAdapterF4.h:418-440` for F4). An interrupt that lasts longer than the port can buffer leaves a gap in the frame. With the 4-bit code a byte ends at the end of a code, so a gap only lengthens a low part. With the 3-bit code a byte can end inside a high part, so a gap can turn a 0 into a 1. Use the background write where the port has one, and keep interrupts short on the rest.

## RAM

| Item | Per pixel | Notes |
|------|-----------|-------|
| The strip (frame) | 3 bytes (`Grb`, `Rgb`), 4 bytes (`Grbw`, `Rgbw`) | Colour-order bytes, kept by `WS2812B` |
| RMT transport | 0 bytes | The bytes encoder streams the frame. The channel memory is `memorySymbols` x 4 bytes: 256 bytes for the 64-symbol minimum on the classic ESP32 |
| SPI, 3-bit code | 9 bytes (GRB, RGB), 12 bytes (RGBW) | One buffer in the transport, which must be DMA-capable on ports that check it |
| SPI, 4-bit code | 12 bytes (GRB, RGB), 16 bytes (RGBW) | One buffer in the transport |

The SPI buffer is `1 + bytes x bitsPerBit + reset bytes` bytes, where the reset bytes are the reset time in seconds times the maximum clock, divided by 8 and rounded up (108 bytes for the 3-bit code at 2857142 Hz). It is at most 65535 bytes, checked at compile time. On the classic ESP32 the transport reads internal RAM only: 1000 GRB pixels with the 3-bit code need 9000 bytes of internal RAM.

## Flash writes during an RMT frame

Do not write the flash while `IsBusy()` is true. The RMT transmit interrupt is allocated without the IRAM flag unless `CONFIG_RMT_TX_ISR_CACHE_SAFE` is set (`components/esp_driver_rmt/src/rmt_private.h:62-66`). The interrupt that refills the channel memory during a frame then cannot run while the cache is off, which a flash write or erase needs. A frame longer than the channel memory goes out wrong. The RmtAdapter page lists `CONFIG_RMT_TX_ISR_CACHE_SAFE` as unsupported.

## Writing an own transport

A transport needs two members with these types. The concept is checked at compile time:

```cpp
#include <Drivers/Led/WS2812B_SK6812/LedStripTransport.h>
#include <span>

class LoopbackTransport {
public:
	ResultStatus Send(std::span<const uint8> bytes) {
		static_cast<void>(bytes);
		return ResultStatus::ok;
	}

	bool IsBusy() {
		return false;
	}
};

static_assert(LedStripTransport<LoopbackTransport>);
```

A transport that starts a frame in the background returns `busy` from `Send()` while the frame runs, and `IsBusy()` returns true until the last bit and the reset have gone out. The strip always passes `FrameBytes` bytes to `Send()`.
