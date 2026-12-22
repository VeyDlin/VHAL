#include "FakeLedTransports.h"
#include <Drivers/Led/WS2812B_SK6812/SpiLedTransport.h>
#include <VhalCheck.h>


// Host tests of the SPI transport over the fake SPI adapter: the coding of a byte with the 3-bit and the 4-bit code, the clock window
// that Init accepts, the background write that IsBusy follows, and the synchronous fallback when the port has no background write.


namespace {


// The coded bytes of 0xA5. With the 3-bit code the bits 1 and 0 are 110 and 100, so the 24 bits are D3 49 A6. With the 4-bit code they
// are 1100 and 1000, so the 32 bits are C8 C8 8C 8C.
constexpr uint8 coded3Bit[] = { 0xD3, 0x49, 0xA6 };
constexpr uint8 coded4Bit[] = { 0xC8, 0xC8, 0x8C, 0x8C };
constexpr uint32 frameOneByte = 1U;


void CheckLeadAndCoding(const std::vector<uint8>& written, const uint8* coded, uint32 codedCount) {
	VHAL_CHECK_EQ(written[0], 0U);
	for (uint32 index = 0U; index < codedCount; index++) {
		VHAL_CHECK_EQ(written[1U + index], coded[index]);
	}
}


void CheckTailAtHighestClock(const std::vector<uint8>& written, uint32 tailStart, uint32 highestClockHz, uint32 resetMicroseconds) {
	for (std::size_t index = tailStart; index < written.size(); index++) {
		VHAL_CHECK_EQ(written[index], 0U);
	}

	// Each tail byte lasts 8 / clock seconds; the tail must last at least the reset time.
	const uint64 tailNanoseconds = static_cast<uint64>(written.size() - tailStart) * 8U * 1000000000U / highestClockHz;
	VHAL_CHECK(tailNanoseconds >= static_cast<uint64>(resetMicroseconds) * 1000U);
}


void TestSpiEncoding() {
	FakeSpiAdapter spi3;
	SpiLedTransport<FakeSpiAdapter, frameOneByte, Ws2812bSpiCode> transport3(spi3);
	VHAL_CHECK_EQ(transport3.Init(), ResultStatus::ok);
	const uint8 frame[] = { 0xA5 };
	VHAL_CHECK_EQ(transport3.Send(std::span<const uint8>(frame)), ResultStatus::ok);
	VHAL_CHECK_EQ(spi3.writeCount, 1U);
	VHAL_CHECK_EQ(spi3.written.size(), 112U);
	CheckLeadAndCoding(spi3.written, coded3Bit, 3U);
	CheckTailAtHighestClock(spi3.written, 4U, Ws2812bSpiCode.maximumClockHz, Ws2812bSpiCode.resetMicroseconds);

	// The 84 MHz divider gives 2625000 Hz for the 3.2 MHz request, which the 4-bit window refuses. The override stands in for a divider
	// that reaches 3.2 MHz.
	FakeSpiAdapter spi4;
	spi4.clockOverrideHz = 3200000U;
	SpiLedTransport<FakeSpiAdapter, frameOneByte, Ws2812bV5Sk6812SpiCode> transport4(spi4);
	VHAL_CHECK_EQ(transport4.Init(), ResultStatus::ok);
	VHAL_CHECK_EQ(transport4.Send(std::span<const uint8>(frame)), ResultStatus::ok);
	VHAL_CHECK_EQ(spi4.writeCount, 1U);
	VHAL_CHECK_EQ(spi4.written.size(), 125U);
	CheckLeadAndCoding(spi4.written, coded4Bit, 4U);
	CheckTailAtHighestClock(spi4.written, 5U, Ws2812bV5Sk6812SpiCode.maximumClockHz, Ws2812bV5Sk6812SpiCode.resetMicroseconds);

	const uint8 wrongSize[] = { 0xA5, 0x00 };
	VHAL_CHECK_EQ(transport3.Send(std::span<const uint8>(wrongSize)), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(spi3.writeCount, 1U);

	FakeSpiAdapter notInitialized;
	SpiLedTransport<FakeSpiAdapter, frameOneByte, Ws2812bSpiCode> transportNoInit(notInitialized);
	VHAL_CHECK_EQ(transportNoInit.Send(std::span<const uint8>(frame)), ResultStatus::noInit);
	VHAL_CHECK_EQ(notInitialized.writeCount, 0U);
}


void TestSpiClockWindow() {
	// The 3-bit code takes its window from 2105264 to 2857142 Hz. The divider of 84 MHz gives 2625000 for the request of the window maximum.
	FakeSpiAdapter inWindow;
	SpiLedTransport<FakeSpiAdapter, frameOneByte, Ws2812bSpiCode> accepted(inWindow);
	VHAL_CHECK_EQ(accepted.Init(), ResultStatus::ok);
	VHAL_CHECK_EQ(inWindow.ClockHz(), 2625000U);

	// The F4 divider does not produce 1312500 Hz for this request, so the override models a clock below the window. It tests the refusal.
	FakeSpiAdapter below;
	below.clockOverrideHz = 1312500U;
	SpiLedTransport<FakeSpiAdapter, frameOneByte, Ws2812bSpiCode> refused(below);
	VHAL_CHECK_EQ(refused.Init(), ResultStatus::notSupported);
	const uint8 frame[] = { 0xA5 };
	VHAL_CHECK_EQ(refused.Send(std::span<const uint8>(frame)), ResultStatus::noInit);
	VHAL_CHECK_EQ(below.writeCount, 0U);

	// A clock above the window is refused as well: 3000000 Hz is above the 3-bit window maximum of 2857142 Hz.
	FakeSpiAdapter above;
	above.clockOverrideHz = 3000000U;
	SpiLedTransport<FakeSpiAdapter, frameOneByte, Ws2812bSpiCode> tooFast(above);
	VHAL_CHECK_EQ(tooFast.Init(), ResultStatus::notSupported);

	// The 4-bit code takes 3000000 to 3200000 Hz, so the 2625000 Hz of the 84 MHz divider is refused for it.
	FakeSpiAdapter fourBitRefused;
	SpiLedTransport<FakeSpiAdapter, frameOneByte, Ws2812bV5Sk6812SpiCode> fourBit(fourBitRefused);
	VHAL_CHECK_EQ(fourBit.Init(), ResultStatus::notSupported);

	FakeSpiAdapter fourBitInWindow;
	fourBitInWindow.clockOverrideHz = 3200000U;
	SpiLedTransport<FakeSpiAdapter, frameOneByte, Ws2812bV5Sk6812SpiCode> fourBitOk(fourBitInWindow);
	VHAL_CHECK_EQ(fourBitOk.Init(), ResultStatus::ok);
}


void TestSpiBackgroundWrite() {
	FakeSpiAdapter spi;
	spi.asyncSupported = true;
	SpiLedTransport<FakeSpiAdapter, frameOneByte, Ws2812bSpiCode> transport(spi);
	VHAL_CHECK_EQ(transport.Init(), ResultStatus::ok);

	const uint8 frame[] = { 0xA5 };
	VHAL_CHECK_EQ(transport.Send(std::span<const uint8>(frame)), ResultStatus::ok);
	VHAL_CHECK_EQ(spi.beginCount, 1U);
	VHAL_CHECK(transport.IsBusy());
	CheckLeadAndCoding(spi.written, coded3Bit, 3U);

	VHAL_CHECK_EQ(transport.Send(std::span<const uint8>(frame)), ResultStatus::busy);
	VHAL_CHECK_EQ(spi.beginCount, 1U);

	spi.CompleteWrite();
	VHAL_CHECK(!transport.IsBusy());
	VHAL_CHECK_EQ(transport.Send(std::span<const uint8>(frame)), ResultStatus::ok);
	VHAL_CHECK_EQ(spi.beginCount, 2U);
	VHAL_CHECK_EQ(spi.writeCount, 0U);
}


void TestSpiFallsBackToTheSynchronousWrite() {
	FakeSpiAdapter spi;
	SpiLedTransport<FakeSpiAdapter, frameOneByte, Ws2812bSpiCode> transport(spi);
	VHAL_CHECK_EQ(transport.Init(), ResultStatus::ok);

	const uint8 frame[] = { 0xA5 };
	VHAL_CHECK_EQ(transport.Send(std::span<const uint8>(frame)), ResultStatus::ok);
	VHAL_CHECK_EQ(spi.writeCount, 1U);
	VHAL_CHECK_EQ(spi.beginCount, 0U);
	VHAL_CHECK_EQ(spi.written.size(), 112U);
	CheckLeadAndCoding(spi.written, coded3Bit, 3U);
	VHAL_CHECK(!transport.IsBusy());

	spi.writeStatus = ResultStatus::writeError;
	VHAL_CHECK_EQ(transport.Send(std::span<const uint8>(frame)), ResultStatus::writeError);
	VHAL_CHECK_EQ(spi.writeCount, 2U);
}


}


int main() {
	TestSpiEncoding();
	TestSpiClockWindow();
	TestSpiBackgroundWrite();
	TestSpiFallsBackToTheSynchronousWrite();
	return VhalCheck::Finish("TestSpi");
}
