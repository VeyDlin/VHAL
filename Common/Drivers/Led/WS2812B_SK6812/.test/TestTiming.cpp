#include "FakeLedTransports.h"
#include <Drivers/Led/WS2812B_SK6812/RmtLedTransport.h>
#include <Drivers/Led/WS2812B_SK6812/SpiLedTransport.h>
#include <VhalCheck.h>


// Host test of the timing against the datasheets. The limits of each part are the numbers of its switching table, in nanoseconds,
// and microseconds for the reset: WS2812B (Adafruit copy of the Worldsemi Feature sheet, page 3, 0.4 +/- 0.15 us and so on), WS2812B-V5
// (Worldsemi document V1.5, page 4, titled WS2812B-V6 in its footer), and SK6812 (szledcolor Technical Data Sheet Rev 01, page 5, 0.3,
// 0.6, 0.9, 0.6 us +/- 0.15 us). The RMT timing must sit inside every part's window. Each SPI code must sit inside the windows of the
// parts it is for, at both ends of its clock window.


namespace {


struct Window {
	double minimumNanoseconds;
	double maximumNanoseconds;
};


struct PartLimits {
	Window zeroHigh;
	Window oneHigh;
	Window zeroLow;
	Window oneLow;
	double minimumPeriodNanoseconds;
	double minimumResetMicroseconds;
};


// WS2812B: T0H 0.4, T1H 0.8, T0L 0.85, T1L 0.45 us, each +/- 150 ns; RES above 50 us; TH+TL = 1.25 us +/- 600 ns.
constexpr PartLimits ws2812b{
	{ 250.0, 550.0 },
	{ 650.0, 950.0 },
	{ 700.0, 1000.0 },
	{ 300.0, 600.0 },
	650.0,
	50.0
};


// WS2812B-V5: T0H 220-380 ns, T1H 580 ns-1 us, T0L 580 ns-1 us, T1L 580 ns-1 us; RES above 280 us; TDATA at least 1.25 us.
constexpr PartLimits ws2812bV5{
	{ 220.0, 380.0 },
	{ 580.0, 1000.0 },
	{ 580.0, 1000.0 },
	{ 580.0, 1000.0 },
	1250.0,
	280.0
};


// SK6812: T0H 0.3, T1H 0.6, T0L 0.9, T1L 0.6 us, each +/- 0.15 us; Trst 80 us; TH+TL = 1.25 us +/- 600 ns.
constexpr PartLimits sk6812{
	{ 150.0, 450.0 },
	{ 450.0, 750.0 },
	{ 750.0, 1050.0 },
	{ 450.0, 750.0 },
	650.0,
	80.0
};


bool Inside(double value, const Window& window) {
	return value >= window.minimumNanoseconds && value <= window.maximumNanoseconds;
}


// Checks the four pulses of one bit timing against the window of a part. The periods are checked as the sums of each bit.
void CheckAgainst(const PartLimits& part, double zeroHigh, double zeroLow, double oneHigh, double oneLow, double resetMicroseconds) {
	VHAL_CHECK(Inside(zeroHigh, part.zeroHigh));
	VHAL_CHECK(Inside(oneHigh, part.oneHigh));
	VHAL_CHECK(Inside(zeroLow, part.zeroLow));
	VHAL_CHECK(Inside(oneLow, part.oneLow));
	VHAL_CHECK(zeroHigh + zeroLow >= part.minimumPeriodNanoseconds);
	VHAL_CHECK(oneHigh + oneLow >= part.minimumPeriodNanoseconds);
	VHAL_CHECK(resetMicroseconds >= part.minimumResetMicroseconds);
}


void CheckRmtTiming() {
	const FakeRmtAdapter::BitTiming timing = RmtLedTransport<FakeRmtAdapter>::Timing();

	VHAL_CHECK_EQ(timing.zero.highNanoseconds, 350U);
	VHAL_CHECK_EQ(timing.zero.lowNanoseconds, 950U);
	VHAL_CHECK_EQ(timing.one.highNanoseconds, 700U);
	VHAL_CHECK_EQ(timing.one.lowNanoseconds, 600U);
	VHAL_CHECK_EQ(timing.resetMicroseconds, 300U);

	for (const PartLimits* part : { &ws2812b, &ws2812bV5, &sk6812 }) {
		CheckAgainst(
			*part,
			static_cast<double>(timing.zero.highNanoseconds),
			static_cast<double>(timing.zero.lowNanoseconds),
			static_cast<double>(timing.one.highNanoseconds),
			static_cast<double>(timing.one.lowNanoseconds),
			static_cast<double>(timing.resetMicroseconds));
	}
}


// The number of ones of a pattern, which is the number of SPI bits of its high part. The patterns of the two codes, 100, 110, 1000 and 1100,
// each have one run of ones at the start, so the high part is the ones and the low part is the zeros.
uint32 CountOnes(uint32 pattern, uint32 bitsPerBit) {
	uint32 ones = 0U;
	for (uint32 bitIndex = 0U; bitIndex < bitsPerBit; bitIndex++) {
		ones += (pattern >> bitIndex) & 1U;
	}

	return ones;
}


// One SPI bit lasts 1e9 / clock nanoseconds. Each LED bit is its pattern: the high part is the ones of the pattern and the low part is
// its zeros, so the four parts are counts of SPI bits times that duration.
void CheckCodeAtClock(const PartLimits& part, const SpiLedCode& code, uint32 clockHz) {
	const double bit = 1000000000.0 / static_cast<double>(clockHz);
	const uint32 zeroOnes = CountOnes(code.zeroPattern, code.bitsPerBit);
	const uint32 oneOnes = CountOnes(code.onePattern, code.bitsPerBit);
	const double zeroHigh = static_cast<double>(zeroOnes) * bit;
	const double zeroLow = static_cast<double>(code.bitsPerBit - zeroOnes) * bit;
	const double oneHigh = static_cast<double>(oneOnes) * bit;
	const double oneLow = static_cast<double>(code.bitsPerBit - oneOnes) * bit;
	CheckAgainst(part, zeroHigh, zeroLow, oneHigh, oneLow, static_cast<double>(code.resetMicroseconds));
}


void CheckSpiCodes() {
	// The 3-bit code is for the original WS2812B, and the 4-bit code for WS2812B-V5 and SK6812.
	CheckCodeAtClock(ws2812b, Ws2812bSpiCode, Ws2812bSpiCode.minimumClockHz);
	CheckCodeAtClock(ws2812b, Ws2812bSpiCode, Ws2812bSpiCode.maximumClockHz);

	CheckCodeAtClock(ws2812bV5, Ws2812bV5Sk6812SpiCode, Ws2812bV5Sk6812SpiCode.minimumClockHz);
	CheckCodeAtClock(ws2812bV5, Ws2812bV5Sk6812SpiCode, Ws2812bV5Sk6812SpiCode.maximumClockHz);
	CheckCodeAtClock(sk6812, Ws2812bV5Sk6812SpiCode, Ws2812bV5Sk6812SpiCode.minimumClockHz);
	CheckCodeAtClock(sk6812, Ws2812bV5Sk6812SpiCode, Ws2812bV5Sk6812SpiCode.maximumClockHz);
}


void TestTimingWithinTheDatasheets() {
	CheckRmtTiming();
	CheckSpiCodes();
}


}


int main() {
	TestTimingWithinTheDatasheets();
	return VhalCheck::Finish("TestTiming");
}
