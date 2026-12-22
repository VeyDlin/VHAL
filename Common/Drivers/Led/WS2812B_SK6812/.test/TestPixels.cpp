#include "FakeLedTransports.h"
#include <Drivers/Led/WS2812B_SK6812/WS2812B.h>
#include <Utilities/Data/Colors/URgb.h>
#include <VhalCheck.h>


// Host tests of the pixel buffer and of Show(): the byte order of each colour order, the bounds of a pixel index, Fill and Clear, the
// frame that Show() hands to the transport, and a Show() while a frame runs.


namespace {


void CheckFrame(const std::vector<uint8>& received, const std::vector<uint8>& expected) {
	VHAL_CHECK_EQ(received.size(), expected.size());
	if (received.size() != expected.size()) {
		return;
	}

	for (std::size_t index = 0; index < expected.size(); index++) {
		VHAL_CHECK_EQ(received[index], expected[index]);
	}
}


void TestOrders() {
	const Colors::URgb color{ 1, 2, 3 };

	RecordingTransport grbTransport;
	WS2812B<1, LedOrder::Grb, RecordingTransport> grb(grbTransport);
	VHAL_CHECK_EQ(grb.SetPixel(0, color), ResultStatus::ok);
	VHAL_CHECK_EQ(grb.Show(), ResultStatus::ok);
	CheckFrame(grbTransport.received, { 2, 1, 3 });

	RecordingTransport rgbTransport;
	WS2812B<1, LedOrder::Rgb, RecordingTransport> rgb(rgbTransport);
	VHAL_CHECK_EQ(rgb.SetPixel(0, color), ResultStatus::ok);
	VHAL_CHECK_EQ(rgb.Show(), ResultStatus::ok);
	CheckFrame(rgbTransport.received, { 1, 2, 3 });

	RecordingTransport grbwTransport;
	WS2812B<1, LedOrder::Grbw, RecordingTransport> grbw(grbwTransport);
	VHAL_CHECK_EQ(grbw.SetPixel(0, color, 4), ResultStatus::ok);
	VHAL_CHECK_EQ(grbw.Show(), ResultStatus::ok);
	CheckFrame(grbwTransport.received, { 2, 1, 3, 4 });

	RecordingTransport rgbwTransport;
	WS2812B<1, LedOrder::Rgbw, RecordingTransport> rgbw(rgbwTransport);
	VHAL_CHECK_EQ(rgbw.SetPixel(0, color, 4), ResultStatus::ok);
	VHAL_CHECK_EQ(rgbw.Show(), ResultStatus::ok);
	CheckFrame(rgbwTransport.received, { 1, 2, 3, 4 });

	VHAL_CHECK_EQ((WS2812B<1, LedOrder::Grb, RecordingTransport>::BytesPerPixel), 3U);
	VHAL_CHECK_EQ((WS2812B<1, LedOrder::Rgbw, RecordingTransport>::BytesPerPixel), 4U);
	VHAL_CHECK_EQ((WS2812B<5, LedOrder::Grbw, RecordingTransport>::FrameBytes), 20U);
}


void TestSetPixelBounds() {
	RecordingTransport transport;
	WS2812B<2, LedOrder::Grb, RecordingTransport> strip(transport);
	VHAL_CHECK_EQ(strip.SetPixel(0, Colors::URgb{ 9, 9, 9 }), ResultStatus::ok);
	VHAL_CHECK_EQ(strip.SetPixel(2, Colors::URgb{ 1, 2, 3 }), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(strip.SetPixel(1, Colors::URgb{ 4, 5, 6 }), ResultStatus::ok);
	VHAL_CHECK_EQ(strip.Show(), ResultStatus::ok);
	CheckFrame(transport.received, { 9, 9, 9, 5, 4, 6 });
}


void TestFillAndClear() {
	RecordingTransport transport;
	WS2812B<2, LedOrder::Rgbw, RecordingTransport> strip(transport);
	strip.Fill(Colors::URgb{ 1, 2, 3 });
	VHAL_CHECK_EQ(strip.Show(), ResultStatus::ok);
	CheckFrame(transport.received, { 1, 2, 3, 0, 1, 2, 3, 0 });
	transport.Finish();

	strip.Clear();
	VHAL_CHECK_EQ(strip.Show(), ResultStatus::ok);
	CheckFrame(transport.received, { 0, 0, 0, 0, 0, 0, 0, 0 });
}


void TestShowSendsTheFrame() {
	RecordingTransport transport;
	WS2812B<3, LedOrder::Grb, RecordingTransport> strip(transport);
	strip.SetPixel(0, Colors::URgb{ 0x10, 0x20, 0x30 });
	strip.SetPixel(2, Colors::URgb{ 0xAA, 0xBB, 0xCC });
	VHAL_CHECK_EQ(strip.Show(), ResultStatus::ok);
	VHAL_CHECK_EQ(transport.sendCount, 1U);
	VHAL_CHECK_EQ(transport.received.size(), 9U);
	CheckFrame(transport.received, { 0x20, 0x10, 0x30, 0, 0, 0, 0xBB, 0xAA, 0xCC });
}


void TestShowWhileBusy() {
	RecordingTransport transport;
	WS2812B<1, LedOrder::Grb, RecordingTransport> strip(transport);
	strip.SetPixel(0, Colors::URgb{ 1, 1, 1 });

	VHAL_CHECK_EQ(strip.Show(), ResultStatus::ok);
	VHAL_CHECK(strip.IsBusy());
	VHAL_CHECK_EQ(strip.Show(), ResultStatus::busy);
	VHAL_CHECK_EQ(transport.sendCount, 1U);

	transport.Finish();
	VHAL_CHECK(!strip.IsBusy());
	VHAL_CHECK_EQ(strip.Show(), ResultStatus::ok);
	VHAL_CHECK_EQ(transport.sendCount, 2U);
}


}


int main() {
	TestOrders();
	TestSetPixelBounds();
	TestFillAndClear();
	TestShowSendsTheFrame();
	TestShowWhileBusy();
	return VhalCheck::Finish("TestPixels");
}
