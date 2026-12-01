#pragma once
#include <concepts>
#include <cstddef>
#include <type_traits>


namespace Compensation {


// The configuration of a plug-in repetitive compensation. The number type appears here once: RepetitiveBuilder<float>() and so on. The
// builder accepts its calls in any order; the rules of the finished configuration are checked by Repetitive. The period is in samples,
// the taps are the number of samples of the centred zero-phase filter Q, and the learning gain is the factor of the error in the update.
//
//   using Repetitive = Compensation::Repetitive<+[] {
//       return Compensation::RepetitiveBuilder<float>().Period(200).QFilter(1).Learning(0.5f);
//   }>;
template<std::floating_point T>
class RepetitiveBuilder {
public:
	using Real = T;


private:
	std::size_t periodValue{};
	std::size_t tapsValue{};
	T learningValue{};
	bool hasPeriod = false;
	bool hasTaps = false;
	bool hasLearning = false;


public:
	// The period of the disturbance, in samples: the delay of the memory is one period.
	constexpr RepetitiveBuilder& Period(std::size_t samples) {
		periodValue = samples;
		hasPeriod = true;
		return *this;
	}


	// The number of taps of the centred zero-phase filter Q: odd, and below the period. One tap is no filter; more taps smooth the learned
	// signal and add no phase, as the window is centred on the delayed sample (the box weights 1 / M, Wang, Wang and Wang 2005, Eq. (2)).
	constexpr RepetitiveBuilder& QFilter(std::size_t taps) {
		tapsValue = taps;
		hasTaps = true;
		return *this;
	}


	// The learning gain: the factor of the error in the update, above zero and at most one.
	constexpr RepetitiveBuilder& Learning(T gain) {
		learningValue = gain;
		hasLearning = true;
		return *this;
	}


	constexpr bool HasPeriod() const {
		return hasPeriod;
	}


	constexpr bool HasTaps() const {
		return hasTaps;
	}


	constexpr bool HasLearning() const {
		return hasLearning;
	}


	constexpr std::size_t PeriodValue() const {
		return periodValue;
	}


	constexpr std::size_t TapsValue() const {
		return tapsValue;
	}


	constexpr T LearningValue() const {
		return learningValue;
	}
};


template<typename Builder>
concept RepetitiveBuilderType = requires {
	typename Builder::Real;
} && std::floating_point<typename Builder::Real> && std::same_as<Builder, RepetitiveBuilder<typename Builder::Real>>;


}
