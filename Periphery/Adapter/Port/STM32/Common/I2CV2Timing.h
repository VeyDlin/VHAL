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
struct I2CV2Timing {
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

		std::int64_t f = clockHz;
		std::int64_t speed = speedHz;
		std::int64_t d = digitalFilter;
		std::int64_t tafMin = analogFilter ? analogMinNs : 0;
		std::int64_t tafMax = analogFilter ? analogMaxNs : 0;

		// Times in this function are kept as nanoseconds times the clock in hertz, so one I2CCLK tick is 1e9 of these units.
		// A count of ticks k with a prescaler tp is k * tp * NsPerSecond against a time t * f.
		std::int64_t sync = (tafMin * f) / NsPerSecond + d + 2;

		for(std::int64_t presc = 0; presc <= MaxPrescaler; presc++) {
			std::int64_t tp = presc + 1;

			// SCLL + 1 and SCLH + 1: the SCL low and high phases, each long enough with its synchronisation.
			std::int64_t low = CountFor(limits.lowNs * f, sync, tp);
			std::int64_t high = CountFor(limits.highNs * f, sync, tp);

			// The bit rate is at most the speed: the shortest period has at least 1 / speed. The low phase takes the rest.
			std::int64_t period = (low + high) * tp + 2 * sync;
			if(period * speed < f) {
				low += CeilDivide(f - period * speed, speed * tp);
			}

			if(low - 1 > MaxCount || high - 1 > MaxCount) {
				continue;
			}

			// SDADEL gives the data hold time: at least the fall time less the analog filter and (DNF + 3) ticks, and at most the
			// data valid time less the rise time, the analog filter and (DNF + 4) ticks. It is in the same units as the period.
			std::int64_t hold = (limits.fallNs - tafMin) * f - (d + 3) * NsPerSecond;
			std::int64_t sdadel = CeilDivide(hold, tp * NsPerSecond);
			std::int64_t valid = (limits.dataValidMaxNs - limits.riseNs - tafMax) * f - (d + 4) * NsPerSecond;
			if(valid < 0 || sdadel * tp * NsPerSecond > valid || sdadel > MaxDelay) {
				continue;
			}

			// SCLDEL gives the data setup time: (SCLDEL + 1) ticks of the prescaler cover the rise time and tSU;DAT.
			std::int64_t setup = CeilDivide((limits.riseNs + limits.setupNs) * f, tp * NsPerSecond);
			std::int64_t scldel = setup > 0 ? setup - 1 : 0;
			if(scldel > MaxDelay) {
				continue;
			}

			timing = static_cast<std::uint32_t>((presc << 28) | (scldel << 20) | (sdadel << 16) | ((high - 1) << 8) | (low - 1));
			return true;
		}

		return false;
	}



private:
	static constexpr std::int64_t NsPerSecond = 1000000000;
	static constexpr std::int64_t MaxPrescaler = 15;
	static constexpr std::int64_t MaxCount = 255;
	static constexpr std::int64_t MaxDelay = 15;



	// The smallest count k, at least 1, with (k * tp + sync) ticks covering the wanted time. The wanted time is in the units of
	// Compute, so it is compared with k * tp * NsPerSecond + sync * NsPerSecond.
	static std::int64_t CountFor(std::int64_t wanted, std::int64_t sync, std::int64_t tp) {
		std::int64_t count = CeilDivide(wanted - sync * NsPerSecond, tp * NsPerSecond);
		return count < 1 ? 1 : count;
	}



	// The quotient rounded up, or 0 for a numerator that is not positive.
	static std::int64_t CeilDivide(std::int64_t numerator, std::int64_t denominator) {
		if(numerator <= 0) {
			return 0;
		}
		return (numerator + denominator - 1) / denominator;
	}
};
