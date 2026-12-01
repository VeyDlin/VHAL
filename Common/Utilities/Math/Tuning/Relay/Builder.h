#pragma once
#include <Utilities/DataTypes.h>
#include <concepts>
#include <type_traits>


namespace Tuning {


// The configuration of a relay tuner. The number type appears here once: RelayTunerBuilder<float>() and so on. The builder accepts its
// calls in any order, and a call given twice is refused by RelayTuner on the finished configuration. The relay is the one with
// hysteresis: its output is the bias plus the amplitude while the measurement is above +hysteresis, and the bias minus the amplitude
// while it is below -hysteresis.
//
//   using Tuner = Tuning::RelayTuner<+[] {
//       return Tuning::RelayTunerBuilder<float>().Relay(2.0f, 0.5f, 0.0f).Measure(3, 1).Timeout(20000).FixedRate(1000.0f);
//   }>;
template<std::floating_point T>
class RelayTunerBuilder {
public:
	using Real = T;


private:
	T amplitudeValue{};
	T hysteresisValue{};
	T biasValue{};
	T rateValue{};
	uint32 cyclesValue = 0;
	uint32 settleValue = 0;
	uint32 timeoutValue = 0;
	bool hasRelay = false;
	bool hasMeasure = false;
	bool hasTimeout = false;
	bool hasRate = false;
	bool relayRepeated = false;
	bool measureRepeated = false;
	bool timeoutRepeated = false;
	bool rateRepeated = false;


public:
	// The relay: its amplitude d, its hysteresis h, and its bias b. The output is b + d or b - d.
	constexpr RelayTunerBuilder& Relay(T amplitude, T hysteresis, T bias) {
		relayRepeated = relayRepeated || hasRelay;
		amplitudeValue = amplitude;
		hysteresisValue = hysteresis;
		biasValue = bias;
		hasRelay = true;
		return *this;
	}


	// The cycles averaged, and the cycles dropped at the start before the first one of them.
	constexpr RelayTunerBuilder& Measure(uint32 cycles, uint32 settle) {
		measureRepeated = measureRepeated || hasMeasure;
		cyclesValue = cycles;
		settleValue = settle;
		hasMeasure = true;
		return *this;
	}


	// The ticks of the run. A run that has not converged by then ends with the timeout state.
	constexpr RelayTunerBuilder& Timeout(uint32 ticks) {
		timeoutRepeated = timeoutRepeated || hasTimeout;
		timeoutValue = ticks;
		hasTimeout = true;
		return *this;
	}


	// The tick rate of the loop, in hertz. The period of the result is in seconds: the measured ticks over this rate.
	constexpr RelayTunerBuilder& FixedRate(T hz) {
		rateRepeated = rateRepeated || hasRate;
		rateValue = hz;
		hasRate = true;
		return *this;
	}


	constexpr bool HasRelay() const {
		return hasRelay;
	}


	constexpr bool HasMeasure() const {
		return hasMeasure;
	}


	constexpr bool HasTimeout() const {
		return hasTimeout;
	}


	constexpr bool HasRate() const {
		return hasRate;
	}


	constexpr bool RelayRepeated() const {
		return relayRepeated;
	}


	constexpr bool MeasureRepeated() const {
		return measureRepeated;
	}


	constexpr bool TimeoutRepeated() const {
		return timeoutRepeated;
	}


	constexpr bool RateRepeated() const {
		return rateRepeated;
	}


	constexpr T AmplitudeValue() const {
		return amplitudeValue;
	}


	constexpr T HysteresisValue() const {
		return hysteresisValue;
	}


	constexpr T BiasValue() const {
		return biasValue;
	}


	constexpr uint32 CyclesValue() const {
		return cyclesValue;
	}


	constexpr uint32 SettleValue() const {
		return settleValue;
	}


	constexpr uint32 TimeoutValue() const {
		return timeoutValue;
	}


	constexpr T RateValue() const {
		return rateValue;
	}
};


template<typename Builder>
concept RelayTunerBuilderType = requires {
	typename Builder::Real;
} && std::floating_point<typename Builder::Real> && std::same_as<Builder, RelayTunerBuilder<typename Builder::Real>>;


}
