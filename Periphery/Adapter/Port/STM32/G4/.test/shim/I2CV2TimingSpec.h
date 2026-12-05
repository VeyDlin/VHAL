#pragma once
// The timing invariant of the I2C v2 controller, for the G0 and G4 host tests. The bus limits are UM10204 Rev 7.0: tLOW, tHIGH,
// tSU;DAT and tVD;DAT (Table 10), and tr and tf (Table 11, the same values as RM0444 Table 169). tHD;DAT has a minimum of 0. The
// analog filter delay tAF is the G4 value of the STM32G431 datasheet (Table 82, 50 ns to 90 ns); the G0 test passes its own tAF.
// Each condition is recomputed from the register fields of the TIMINGR value, so the check does not reuse the arithmetic of the
// adapter. The formulas are RM0444 section 32.4.5 (SDADEL and SCLDEL) and section 32.4.9 (SCLL and SCLH). The synchronisation is the
// shortest one: two I2CCLK per edge, plus the analog and digital filter delays.
#include <cstdint>


struct I2CV2BusSpec {
	std::int64_t lowNs;
	std::int64_t highNs;
	std::int64_t setupNs;
	std::int64_t dataValidMaxNs;
	std::int64_t riseNs;
	std::int64_t fallNs;
};


inline constexpr I2CV2BusSpec I2CV2StandardSpec = { 4700, 4000, 250, 3450, 1000, 300 };
inline constexpr I2CV2BusSpec I2CV2FastSpec = { 1300, 600, 100, 900, 300, 300 };
inline constexpr std::int64_t I2CV2NanosecondsPerSecond = 1000000000;


// Returns the name of the first condition the TIMINGR value breaks, or nullptr when every condition holds. The bit-rate condition
// is checked only when withBitRate is set. The analog filter delays are the part's tAF, used only when analog is set.
inline const char* I2CV2TimingFailure(std::uint32_t timing, std::uint32_t clockHz, std::uint32_t speedHz, bool analog, std::uint32_t digital,
	std::int64_t analogMinNs, std::int64_t analogMaxNs, const I2CV2BusSpec &spec, bool withBitRate) {
	std::int64_t f = clockHz;
	std::int64_t tp = ((timing >> 28) & 0xFU) + 1;
	std::int64_t scldel = (timing >> 20) & 0xFU;
	std::int64_t sdadel = (timing >> 16) & 0xFU;
	std::int64_t sclh = (timing >> 8) & 0xFFU;
	std::int64_t scll = timing & 0xFFU;
	std::int64_t d = digital;
	std::int64_t tafMin = analog ? analogMinNs : 0;
	std::int64_t tafMax = analog ? analogMaxNs : 0;
	const std::int64_t scale = I2CV2NanosecondsPerSecond;

	// The shortest synchronisation of one edge, in I2CCLK ticks: the analog filter delay (rounded down) and the digital filter.
	std::int64_t sync = (tafMin * f) / scale + d + 2;

	if (withBitRate) {
		std::int64_t period = (scll + sclh + 2) * tp + 2 * sync;
		if (period * static_cast<std::int64_t>(speedHz) < f) {
			return "bit rate above the requested speed";
		}
	}

	if (((scll + 1) * tp + sync) * scale < spec.lowNs * f) {
		return "tLOW";
	}

	if (((sclh + 1) * tp + sync) * scale < spec.highNs * f) {
		return "tHIGH";
	}

	if (sdadel * tp * scale < (spec.fallNs - tafMin) * f - (d + 3) * scale) {
		return "SDADEL below the hold time";
	}

	if (sdadel * tp * scale > (spec.dataValidMaxNs - spec.riseNs - tafMax) * f - (d + 4) * scale) {
		return "SDADEL above the data valid time";
	}

	if ((scldel + 1) * tp * scale < (spec.riseNs + spec.setupNs) * f) {
		return "SCLDEL below the setup time";
	}

	return nullptr;
}


// Returns true when no TIMINGR value can hold SDADEL: for every prescaler, no whole number of tPRESC steps k in 0..15 lies between
// the hold bound and the data-valid bound (RM0444 section 32.4.5). This is the only reason the computed timing may be notSupported
// for a clock and a speed that the bus can otherwise run. The bounds are computed here, not taken from the adapter.
inline bool I2CV2SdadelHasNoValue(std::uint32_t clockHz, bool analog, std::uint32_t digital, std::int64_t analogMinNs, std::int64_t analogMaxNs, const I2CV2BusSpec &spec) {
	std::int64_t f = clockHz;
	std::int64_t tafMin = analog ? analogMinNs : 0;
	std::int64_t tafMax = analog ? analogMaxNs : 0;
	std::int64_t d = digital;
	const std::int64_t scale = I2CV2NanosecondsPerSecond;
	std::int64_t hold = (spec.fallNs - tafMin) * f - (d + 3) * scale;
	std::int64_t valid = (spec.dataValidMaxNs - spec.riseNs - tafMax) * f - (d + 4) * scale;

	for (std::int64_t presc = 0; presc <= 15; presc++) {
		std::int64_t step = (presc + 1) * scale;
		for (std::int64_t k = 0; k <= 15; k++) {
			std::int64_t value = k * step;
			if (value >= hold && value <= valid) {
				return false;
			}
		}
	}

	return true;
}
