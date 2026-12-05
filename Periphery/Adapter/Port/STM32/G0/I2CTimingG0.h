#pragma once
#include <cstdint>


// The TIMINGR value of the I2C v2 controller for a kernel clock, a speed and the input filters. The formulas are RM0444 section 32.4.5
// (SDADEL and SCLDEL, with the data hold and setup times) and section 32.4.9 (SCLL and SCLH, with the SCL period). The bus limits are
// UM10204 Rev 7.0, Table 10 (tLOW, tHIGH, tSU;DAT and tVD;DAT) and Table 11 (tr and tf). tHD;DAT has a minimum of 0.
//
// The synchronisation of each SCL edge is taken at its shortest: two I2CCLK, plus the analog filter delay (rounded down, since it is
// a minimum) when the analog filter is on, plus DNF I2CCLK for the digital filter. Every condition is then met for the shortest
// synchronisation, so the bit rate is never above the requested speed.
//
// The prescaler is the smallest one that fits the SCL counts in their 8-bit fields, and the first prescaler that meets every
// condition is taken. A clock where no prescaler meets them has no timing: Compute returns false.
//
// Each bound is a count of I2CCLK ticks. Every bound is a rounded quotient of a product by one second (in ticks), so the product is
// rounded once, here, and the prescaler is then a small integer division. The rounding identities (a ceiling or a floor of a value
// shifted by an integer) give the same counts as rounding each step, so the values match the loop form of the search.
struct I2CTimingG0 {
	// The bus limits of one speed, in nanoseconds.
	struct BusLimits {
		std::int64_t lowNs;
		std::int64_t highNs;
		std::int64_t setupNs;
		std::int64_t dataValidMaxNs;
		std::int64_t riseNs;
		std::int64_t fallNs;
	};


	static constexpr BusLimits StandardLimits = { 4700, 4000, 250, 3450, 1000, 300 };
	static constexpr BusLimits FastLimits = { 1300, 600, 100, 900, 300, 300 };
	static constexpr std::uint32_t StandardHz = 100000;
	static constexpr std::uint32_t FastHz = 400000;
	static constexpr std::uint8_t MaxDigitalFilter = 15;



	// Returns true and sets timing when the clock, the speed and the filters have a TIMINGR value. The analogMinNs and analogMaxNs
	// are the analog filter delay limits of the part (tAF). They count only when analogFilter is set.
	static bool Compute(std::uint32_t clockHz, std::uint32_t speedHz, bool analogFilter, std::uint32_t analogMinNs, std::uint32_t analogMaxNs, std::uint8_t digitalFilter, std::uint32_t &timing) {
		if(speedHz != StandardHz && speedHz != FastHz) {
			return false;
		}

		if(digitalFilter > MaxDigitalFilter || clockHz == 0) {
			return false;
		}

		const BusLimits &limits = speedHz == StandardHz ? StandardLimits : FastLimits;

		const std::int64_t f = clockHz;
		const std::int64_t speed = speedHz;
		const std::int64_t tafMin = analogFilter ? analogMinNs : 0;
		const std::int64_t tafMax = analogFilter ? analogMaxNs : 0;
		const std::int32_t d = digitalFilter;

		// The bounds in ticks. The hold and data-valid numerators are positive for the family values (the fall time is longer than
		// tAF, and tVD;DAT is longer than the rise time and tAF).
		const std::int32_t sync = static_cast<std::int32_t>(tafMin * f / NsPerSecond) + d + 2;
		const std::int32_t lowTicks = CeilTicks(limits.lowNs * f);
		const std::int32_t highTicks = CeilTicks(limits.highNs * f);
		const std::int32_t holdTicks = CeilTicks((limits.fallNs - tafMin) * f) - (d + 3);
		const std::int32_t validTicks = static_cast<std::int32_t>((limits.dataValidMaxNs - limits.riseNs - tafMax) * f / NsPerSecond) - (d + 4);
		const std::int32_t setupTicks = CeilTicks((limits.riseNs + limits.setupNs) * f);

		for(std::int32_t presc = 0; presc <= MaxPrescaler; presc++) {
			const std::int32_t tp = presc + 1;

			// SCLL + 1 and SCLH + 1: the SCL low and high phases, each long enough with its synchronisation.
			std::int32_t low = CountFor(lowTicks - sync, tp);
			const std::int32_t high = CountFor(highTicks - sync, tp);

			// The bit rate is at most the speed: the shortest period has at least 1 / speed. The low phase takes the rest.
			const std::int64_t period = (low + high) * tp + 2 * sync;
			if(period * speed < f) {
				low += CeilDivide(static_cast<std::int32_t>(f - period * speed), static_cast<std::int32_t>(speed * tp));
			}

			if(low - 1 > MaxCount || high - 1 > MaxCount) {
				continue;
			}

			// SDADEL gives the data hold time, and at most the data valid time. Both are whole steps of tp.
			const std::int32_t sdadel = CeilDivide(holdTicks, tp);
			if(sdadel * tp > validTicks || sdadel > MaxDelay) {
				continue;
			}

			// SCLDEL gives the data setup time: (SCLDEL + 1) ticks of the prescaler cover the rise time and tSU;DAT.
			const std::int32_t setup = CeilDivide(setupTicks, tp);
			const std::int32_t scldel = setup > 0 ? setup - 1 : 0;
			if(scldel > MaxDelay) {
				continue;
			}

			timing = (static_cast<std::uint32_t>(presc) << 28) | (static_cast<std::uint32_t>(scldel) << 20) | (static_cast<std::uint32_t>(sdadel) << 16) | (static_cast<std::uint32_t>(high - 1) << 8) | static_cast<std::uint32_t>(low - 1);
			return true;
		}

		return false;
	}



private:
	static constexpr std::int64_t NsPerSecond = 1000000000;
	static constexpr std::int32_t MaxPrescaler = 15;
	static constexpr std::int32_t MaxCount = 255;
	static constexpr std::int32_t MaxDelay = 15;



	// The ticks of a nanosecond product (ns times Hz), rounded up. The product is positive.
	static std::int32_t CeilTicks(std::int64_t nsHz) {
		return static_cast<std::int32_t>((nsHz + NsPerSecond - 1) / NsPerSecond);
	}



	// The quotient rounded up, or 0 for a numerator that is not positive.
	static std::int32_t CeilDivide(std::int32_t numerator, std::int32_t denominator) {
		if(numerator <= 0) {
			return 0;
		}
		return (numerator + denominator - 1) / denominator;
	}



	// The smallest count of prescaler steps, at least 1, that covers the ticks after the synchronisation.
	static std::int32_t CountFor(std::int32_t ticks, std::int32_t tp) {
		std::int32_t count = CeilDivide(ticks, tp);
		return count < 1 ? 1 : count;
	}
};
