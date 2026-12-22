#pragma once
#include <VHAL.h>
#include <Utilities/Result/ResultStatus.h>
#include <span>


// Sends a LED frame through an RMT adapter, which needs no code of its own: the adapter's bit timing is the one of Timing(), and the
// frame is the bytes the strip gives, most significant bit first. The adapter sends the reset after the bits, from its own
// resetMicroseconds. The caller sets the adapter's parameters with Timing() before the first Show(). The transport keeps no copy of
// the frame, so it adds no RAM per pixel.
//
// The timing is one set for the three parts. Each part's input-high window in the table below is the window of its switching table:
//
//   part          T0H (us)     T1H (us)     T0L (us)     T1L (us)     reset
//   WS2812B       0.25-0.55    0.65-0.95    0.70-1.00    0.30-0.60    above 50 us   Adafruit copy of the Worldsemi sheet, p. 3
//   WS2812B-V5    0.22-0.38    0.58-1.00    0.58-1.00    0.58-1.00    above 280 us  Worldsemi V1.5 document, p. 4 (footer: WS2812B-V6)
//   SK6812        0.15-0.45    0.45-0.75    0.75-1.05    0.45-0.75    80 us         szledcolor Technical Data Sheet Rev 01, p. 5
//
// The set is 350 ns high and 950 ns low for a 0, and 700 ns high and 600 ns low for a 1, with a reset of 300 us. The bit periods are
// 1.3 us each. The set sits inside every part's window; T1L = 600 ns is the upper edge of the WS2812B window, so the RMT tick must not
// round it above 600 ns. The URLs are https://cdn-shop.adafruit.com/datasheets/WS2812B.pdf,
// https://www.world-semi.com/web/userfiles/productfile/WS2812B_V5WDatasheet_V6.1_EN.pdf and
// https://cdn-shop.adafruit.com/product-files/1138/SK6812+LED+datasheet+.pdf.
//
// Input-high levels, as the sheets state them: WS2812B VIH min 0.7 VDD (p. 3); WS2812B-V5 VIH min 0.55 VDD (p. 3); SK6812 VIH typ 3.4 V at
// VDD 5 V (p. 4).
//
// A flash write or erase during a frame is not safe: the RMT transmit interrupt is not allocated with the IRAM flag unless
// CONFIG_RMT_TX_ISR_CACHE_SAFE is set (components/esp_driver_rmt/src/rmt_private.h:62-66), and the interrupt that refills the channel
// memory is then held off while the cache is off. A frame longer than the channel memory goes out wrong. Do not write the flash while
// IsBusy() is true.
template<typename RmtType>
class RmtLedTransport {
private:
	RmtType& rmtAdapter;


public:
	// The bit timing of the three LED parts: a 0 is 350 ns high and 950 ns low, a 1 is 700 ns high and 600 ns low, the reset is 300 us.
	static constexpr typename RmtType::BitTiming Timing() {
		return typename RmtType::BitTiming{
			.zero = {
				.highNanoseconds = 350U,
				.lowNanoseconds = 950U
			},
			.one = {
				.highNanoseconds = 700U,
				.lowNanoseconds = 600U
			},
			.resetMicroseconds = 300U
		};
	}


	explicit RmtLedTransport(RmtType& rmtAdapterValue) : rmtAdapter(rmtAdapterValue) { }


	// Starts a frame with the bytes of the strip. Returns what the adapter's Transmit returns: busy while an earlier frame runs.
	ResultStatus Send(std::span<const uint8> bytes) {
		return rmtAdapter.Transmit(bytes.data(), static_cast<uint32>(bytes.size()));
	}


	// True from the start of a frame until the adapter reports its end.
	bool IsBusy() const {
		return rmtAdapter.IsBusy();
	}
};
