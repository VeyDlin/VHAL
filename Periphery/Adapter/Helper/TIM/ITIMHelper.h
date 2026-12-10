#pragma once
#include <Adapter/TIMAdapter.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <type_traits>
#include <utility>


struct TimerChannel {
	ATIM *timer;
	ATIM::ChannelOption channel;
};


// The arithmetic of a floating frequency search. A float target stays in float, so a float build does not link the double
// soft-float helpers. An IQ target does not use this type: its search is integer, on the raw value (see IQCounts).
template <RealType Type>
using FrequencyArithmetic = std::conditional_t<std::is_same_v<Type, float>, float, double>;


template <RealType Type = float>
class ITIMHelper {

protected:
	ATIM *timAdapter;
	ATIM::ChannelOption timChannel;


public:
	ITIMHelper() { }
	ITIMHelper(ATIM& adapter) : timAdapter(&adapter) { }
	ITIMHelper(ATIM& adapter, ATIM::ChannelOption channel) : timAdapter(&adapter), timChannel(channel)  { }
	ITIMHelper(TimerChannel& timerChannel) : timAdapter(timerChannel.timer), timChannel(timerChannel.channel)  { }


	ITIMHelper& SetState(bool isEnable) {
		timAdapter->SetChannelsState({{ timChannel, GetChannelEnableSelect(isEnable) }});
		return *this;
	}


	inline void SetDivision(ATIM::ClockDivisionOption division) {
		timAdapter->SetDivision(division);
	}


	inline ResultStatus SetPrescaler(uint32 prescaler) {
		return timAdapter->SetPrescaler(prescaler);
	}


	inline void SetPeriod(uint32 period) {
		timAdapter->SetPeriod(period);
	}


	inline void SetCompare(uint32 compare) {
		timAdapter->SetCompare(timChannel, compare);
	}


	inline void SetCompareMode(ATIM::OutputCompareOption mode) {
		timAdapter->SetCompareMode(timChannel, mode);
	}


	inline uint32 GetCapture() {
		return timAdapter->GetCapture(timChannel);
	}


	inline ATIM* GetAdapter() const {
        return timAdapter;
    }


	inline ATIM::ChannelOption GetChannel() const {
        return timChannel;
    }


	inline uint8 GetChannelNumber() {
        return timAdapter->GetChannelIndex(timChannel) + 1;
    }


	// The period is written only when the prescaler is accepted, so a refused prescaler leaves the timer as it was.
	ResultStatus SetBaseFrequency(Type targetFrequency) {
		auto [prescaler, period] = CalculateFrequency(timAdapter, targetFrequency);

	    System::CriticalSection(true);

	    ResultStatus status = SetPrescaler(prescaler);
	    if (status == ResultStatus::ok) {
	    	SetPeriod(period);
	    	timAdapter->GenerateUpdateEvent();
	    }

	    System::CriticalSection(false);
	    return status;
	}



protected:
	// Period register value for counts timer ticks per cycle, for a float target: round(counts) - 1, kept in [1, maxPeriod].
	// Truncating counts - 0.5 gives round(counts) - 1, so the divisor is rounded to nearest. A period of 0 is never used, so
	// fewer than two ticks per cycle give period 1.
	static uint32 PeriodFromCounts(FrequencyArithmetic<Type> counts, uint32 maxPeriod) {
		using Wide = FrequencyArithmetic<Type>;

		// Below 1.5 the divisor is 1 or 0, and the period is 1. The comparison is in Wide, and a NaN fails it.
		if (!(counts >= Wide(1.5))) {
			return 1;
		}

		// The period is round(counts) - 1, so it reaches maxPeriod when counts is at least maxPeriod + 0.5. The comparison is in
		// Wide: for a float the maximum 0xFFFFFFFF rounds up to 2^32, and a cast of that would overflow.
		if (counts >= static_cast<Wide>(maxPeriod) + Wide(0.5)) {
			return maxPeriod;
		}

		// Below that bound the cast is in range. The fraction of a float is exact, so the rounding is exact too, unlike a
		// subtraction of 0.5 from a float above 2^23, which would round the half away.
		uint32 whole = static_cast<uint32>(counts);
		Wide fraction = counts - static_cast<Wide>(whole);
		uint32 divisor = fraction >= Wide(0.5) ? whole + 1u : whole;

		return divisor - 1u;
	}


	// The same for an integer count of ticks, used by an IQ target. A count below 2 gives period 1.
	static uint32 PeriodFromRawCounts(uint64 counts, uint32 maxPeriod) {
		if (counts < 2) {
			return 1;
		}

		uint64 period = counts - 1;

		if (period >= maxPeriod) {
			return maxPeriod;
		}

		return static_cast<uint32>(period);
	}


	// Timer ticks per cycle for an IQ target, rounded to nearest: round(clock * 2^q / (division * divisor * raw)), where raw is
	// the target in units of 2^-q Hz. The ticks are floored first, then the rounding is (2 * ticks + raw) / (2 * raw), so the
	// whole step stays in 64 bits. Overflow: clock << q < 2^62, because clock < 2^32 and q <= 30. division * divisor < 2^34,
	// because division <= 4 and divisor <= 2^32. 2 * ticks < 2^63, and raw < 2^63 for every caller, so the sum does not wrap.
	// raw must not be 0.
	static uint64 IQCounts(uint32 clockHz, uint32 division, uint64 divisor, uint64 raw, int q) {
		uint64 scaled = static_cast<uint64>(clockHz) << q;
		uint64 ticks = scaled / (static_cast<uint64>(division) * divisor);

		return (2 * ticks + raw) / (2 * raw);
	}


	// An int32 raw value from a 64-bit one, saturated at the largest positive value.
	static int32 SaturateToRaw(uint64 value) {
		if (value > 0x7FFFFFFFu) {
			return 0x7FFFFFFF;
		}

		return static_cast<int32>(value);
	}


	// The bus clock is in Hz. A float target searches in FrequencyArithmetic, and an IQ target searches on its raw value in
	// integers, so no double is used for an IQ target.
	static std::pair<uint16, uint32> CalculateFrequency(ATIM *timAdapter, Type targetFrequency) {
		if constexpr (IQType<Type>) {
			return CalculateFrequencyRaw(timAdapter, targetFrequency.raw);
		} else {
			return CalculateFrequencyFloat(timAdapter, targetFrequency);
		}
	}


	// The raw value is the target in units of 2^-q Hz. A zero raw value gives the slowest output, which is what the float
	// path gives for a zero target. A negative one gives the fastest output (prescaler 0, period 1), as the float path does.
	// 16-bit: the period fits when the rounded counts are at most 65536, which is counts < 65536.5. Every such p has
	// p >= floor(X / (raw * 65537)), where X = floor(clock * 2^q / division), so the search starts there and steps up a few
	// times. Overflow: raw < 2^31, so raw * 65537 < 2^48.
	static std::pair<uint16, uint32> CalculateFrequencyRaw(ATIM *timAdapter, int32 raw) {
		uint32 clockHz = timAdapter->GetBusClockHz();
		uint32 division = static_cast<uint32>(static_cast<int>(timAdapter->GetClockDivision()));
		bool is32Bit = timAdapter->GetBitness() == ATIM::Bitness::B32;

		if (raw < 0) {
			return { 0, 1 };
		}

		if (raw == 0) {
			if (is32Bit) {
				return { 0, 0xFFFFFFFFu };
			}

			return { 0xFFFF, 0xFFFFu };
		}

		uint64 target = static_cast<uint64>(raw);

		if (is32Bit) {
			return { 0, PeriodFromRawCounts(IQCounts(clockHz, division, 1, target, Type::q), 0xFFFFFFFFu) };
		}

		uint64 candidate = ((static_cast<uint64>(clockHz) << Type::q) / division) / (target * 65537u);

		for (; candidate <= 0xFFFF; ++candidate) {
			uint64 counts = IQCounts(clockHz, division, candidate + 1, target, Type::q);

			if (counts <= 65536) {
				return { static_cast<uint16>(candidate), PeriodFromRawCounts(counts, 0xFFFFu) };
			}
		}

		return { 0xFFFF, 0xFFFFu };
	}


	// A float target. The counts are in FrequencyArithmetic, and the prescaler rises until the period fits in 16 bits.
	static std::pair<uint16, uint32> CalculateFrequencyFloat(ATIM *timAdapter, Type targetFrequency) {
		using Wide = FrequencyArithmetic<Type>;

		Wide clockHz = static_cast<Wide>(timAdapter->GetBusClockHz());
		Wide division = static_cast<Wide>(static_cast<int>(timAdapter->GetClockDivision()));
		Wide targetHz = static_cast<Wide>(targetFrequency);

		uint16 prescaler = 0;
		uint32 period = 0;

		if (timAdapter->GetBitness() == ATIM::Bitness::B32) {
			period = PeriodFromCounts(clockHz / (division * targetHz), 0xFFFFFFFFu);
		} else {
			// The counts at prescaler p are clockHz / (division * (p + 1) * targetHz), rounded. The divisor is the rounded count,
			// so the period fits in 16 bits when counts < 65536.5. The smallest p that fits is at least
			// floor(clockHz / (division * targetHz * 65537)), so the search starts there and needs only a few steps.
			Wide fitDivisor = clockHz / (division * targetHz) / Wide(65537);
			uint32 candidate = 0;

			if (fitDivisor >= Wide(0x10000)) {
				candidate = 0x10000;
			} else if (fitDivisor >= Wide(1)) {
				candidate = static_cast<uint32>(fitDivisor);
			}

			bool found = false;

			for (; candidate <= 0xFFFF; ++candidate) {
				Wide counts = clockHz / (division * (static_cast<Wide>(candidate) + Wide(1)) * targetHz);

				if (counts < Wide(65536.5)) {
					prescaler = static_cast<uint16>(candidate);
					period = PeriodFromCounts(counts, 0xFFFF);
					found = true;
					break;
				}
			}

			// No prescaler brings the period into the 16-bit range: the slowest output the timer can make.
			if (!found) {
				prescaler = 0xFFFF;
				period = 0xFFFF;
			}
		}

		return { prescaler, period };
	}



private:
	ATIM::ChannelEnableSelect GetChannelEnableSelect(bool isEnable) {
		auto select = timAdapter->GetOutputCompareParameters(timChannel).channelSelect;

		if(isEnable) {
			switch (select) {
				case ATIM::ChannelSelect::Positive: 		return ATIM::ChannelEnableSelect::EnablePositive;
				case ATIM::ChannelSelect::Negative: 		return ATIM::ChannelEnableSelect::EnableNegative;
				case ATIM::ChannelSelect::PositiveNegative: return ATIM::ChannelEnableSelect::EnableAll;
				case ATIM::ChannelSelect::NoOutput: 		return ATIM::ChannelEnableSelect::DisableAll;
			}
		} else {
			switch (select) {
				case ATIM::ChannelSelect::Positive: 		return ATIM::ChannelEnableSelect::DisablePositive;
				case ATIM::ChannelSelect::Negative: 		return ATIM::ChannelEnableSelect::DisableNegative;
				case ATIM::ChannelSelect::PositiveNegative: return ATIM::ChannelEnableSelect::DisableAll;
				case ATIM::ChannelSelect::NoOutput: 		return ATIM::ChannelEnableSelect::DisableAll;
			}
		}

		return ATIM::ChannelEnableSelect::DisableAll;
	}
};
