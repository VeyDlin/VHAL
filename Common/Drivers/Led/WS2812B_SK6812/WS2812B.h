#pragma once
#include <VHAL.h>
#include <Utilities/Data/Colors/URgb.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>
#include "LedStripTransport.h"


// The byte order of a pixel on the wire. The RGBW orders add a white byte after the three colour bytes.
enum class LedOrder : uint8 {
	Grb,
	Rgb,
	Grbw,
	Rgbw
};


// A strip of PixelCount pixels of one colour order, with the frame kept in the bytes of that order: 3 bytes per pixel, or 4 for the
// RGBW orders. The transport gets the frame of Show() and expands it for its own signal. The strip does not own the transport, which
// must outlive it. Changing a pixel while IsBusy() is true changes the frame that is running, so the caller changes pixels only when
// IsBusy() is false.
//
// RAM: the strip holds FrameBytes bytes. A transport keeps its own expansion of the frame: the RMT transport keeps none, and the SPI
// transport keeps one buffer of the size given in its header.
template<uint32 PixelCount, LedOrder Order, LedStripTransport Transport>
class WS2812B {
public:
	static constexpr uint32 BytesPerPixel = (Order == LedOrder::Grbw || Order == LedOrder::Rgbw) ? 4U : 3U;
	static constexpr uint32 FrameBytes = PixelCount * BytesPerPixel;


private:
	Transport& transport;
	std::array<uint8, FrameBytes> frame{};


public:
	explicit WS2812B(Transport& ledTransport) : transport(ledTransport) { }


	// Sets a pixel. The white byte of the RGBW orders becomes 0. An index past the end returns outOfRange and changes no byte.
	ResultStatus SetPixel(uint32 index, Colors::URgb color) {
		return StorePixel(index, color, 0U);
	}


	// Sets a pixel of an RGBW order with its white byte. An index past the end returns outOfRange and changes no byte.
	ResultStatus SetPixel(uint32 index, Colors::URgb color, uint8 white) requires (BytesPerPixel == 4U) {
		return StorePixel(index, color, white);
	}


	// Sets every pixel to the colour, with the white byte of the RGBW orders at 0.
	void Fill(Colors::URgb color) {
		for (uint32 index = 0U; index < PixelCount; index++) {
			StorePixel(index, color, 0U);
		}
	}


	// Sets every byte of the frame to 0, which is a dark strip.
	void Clear() {
		frame.fill(0U);
	}


	// Hands the frame to the transport. Returns what the transport's Send returns: busy while an earlier frame runs.
	ResultStatus Show() {
		return transport.Send(std::span<const uint8>(frame));
	}


	// True while the transport sends a frame.
	bool IsBusy() {
		return transport.IsBusy();
	}


private:
	ResultStatus StorePixel(uint32 index, Colors::URgb color, uint8 white) {
		if (index >= PixelCount) {
			return ResultStatus::outOfRange;
		}

		const uint32 offset = index * BytesPerPixel;
		if constexpr (Order == LedOrder::Grb) {
			frame[offset] = color.g;
			frame[offset + 1U] = color.r;
			frame[offset + 2U] = color.b;
		} else if constexpr (Order == LedOrder::Rgb) {
			frame[offset] = color.r;
			frame[offset + 1U] = color.g;
			frame[offset + 2U] = color.b;
		} else if constexpr (Order == LedOrder::Grbw) {
			frame[offset] = color.g;
			frame[offset + 1U] = color.r;
			frame[offset + 2U] = color.b;
			frame[offset + 3U] = white;
		} else {
			frame[offset] = color.r;
			frame[offset + 1U] = color.g;
			frame[offset + 2U] = color.b;
			frame[offset + 3U] = white;
		}

		return ResultStatus::ok;
	}
};
