#pragma once
#include <Utilities/DataTypes.h>
#include <cstdint>


// The pure rules of the SAADC adapter: the result range of a resolution, the volts of a code, the reference of a channel, the acquisition
// time the hardware can hold, and the oversampling count. They have no register in them, so the host tests can check them.
//
// The result range (nrfx hal/nrf_saadc.h, nrf_saadc_value_min_get and nrf_saadc_value_max_get, lines 1646 to 1690): a code is in
// -(2^N) to 2^N - 1 for the resolution N. A single-ended input gives 0 to 2^N - 1; a differential input can give a negative code.
//
// The full scale of an input is the reference divided by the gain: volts = code * (reference / gain) / 2^N. With the gain 1/6 and the
// internal reference of 0.6 V, the full scale is 3.6 V (the gain values are the GAIN field of SAADC_CH_CONFIG, MDK
// nrf52840_bitfields.h lines 13974 to 13983).
class SaadcConversion {
public:
	// A gain as a fraction: the input is multiplied by numerator / denominator before the conversion (1/6 is an attenuation of 6).
	struct GainFraction {
		uint32 numerator;
		uint32 denominator;
	};


	// The internal reference of the SAADC, in millivolts (REFSEL Internal, 0.6 V: MDK nrf52840_bitfields.h line 13970).
	static constexpr uint32 internalReferenceMv = 600U;

	// The acquisition times the TACQ field holds, in nanoseconds, shortest first (MDK nrf52840_bitfields.h lines 13960 to 13965).
	static constexpr uint32 samplingTimesNs[] = { 3000U, 5000U, 10000U, 15000U, 20000U, 40000U };

	// The oversampling levels of the OVERSAMPLE field, 0 (bypass) to 8 (256 samples), as the MDK names them (lines 14029 to 14037).
	static constexpr uint8 maxOversampleLevel = 8U;


public:
	// True for the resolutions the SAADC has: 8, 10, 12 and 14 bits (nrfx hal/nrf_saadc.h, nrf_saadc_resolution_t, lines 327 to 334).
	static constexpr bool IsResolution(uint8 bits) {
		return bits == 8U || bits == 10U || bits == 12U || bits == 14U;
	}


	// The number of codes of a single-ended input at the resolution: 2^N.
	static constexpr uint32 CodeCount(uint8 bits) {
		return 1U << bits;
	}


	// The number of samples one result is the average of: 1 for bypass, 2^level otherwise.
	static constexpr uint32 OversampleCount(uint8 level) {
		return level == 0U ? 1U : 1U << level;
	}


	// Millivolts of a code. The code is signed for a differential input. The division truncates toward zero.
	static constexpr int32 MillivoltsFromCode(int32 code, uint8 bits, GainFraction gain, uint32 referenceMv) {
		const int64 fullScaleMv = static_cast<int64>(referenceMv) * static_cast<int64>(gain.denominator) / static_cast<int64>(gain.numerator);
		return static_cast<int32>(static_cast<int64>(code) * fullScaleMv / static_cast<int64>(CodeCount(bits)));
	}


	// The reference of a conversion in millivolts. The internal reference is fixed; VDD/4 follows the supply, which is given in millivolts.
	static constexpr uint32 ReferenceMillivolts(bool vddReference, uint32 vddMv) {
		return vddReference ? vddMv / 4U : internalReferenceMv;
	}


	// The index into samplingTimesNs of the shortest time at or above maxSamplingTimeNs. A request above the longest time gets the longest,
	// and a request of zero gets the shortest. outSamplingTimeNs holds the time that is set.
	static constexpr uint8 SamplingTimeIndex(uint32 maxSamplingTimeNs, uint32 &outSamplingTimeNs) {
		constexpr uint8 lastIndex = static_cast<uint8>(sizeof(samplingTimesNs) / sizeof(samplingTimesNs[0]) - 1U);
		uint8 index = 0;
		while (index < lastIndex && samplingTimesNs[index] < maxSamplingTimeNs) {
			index++;
		}

		outSamplingTimeNs = samplingTimesNs[index];
		return index;
	}
};
