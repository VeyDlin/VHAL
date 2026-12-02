#pragma once
#include <VHAL.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Math/Finite.h>
#include <Utilities/Math/Tuning/Model/Fopdt.h>
#include <cmath>
#include <concepts>
#include <type_traits>


namespace Tuning {


// The configuration of a two-point step identification. Step is the size of the step, FixedRate the sample rate in hertz (the model is in seconds over it), Samples the number of samples of the
// record, and Tail the number of the last samples
// that give the final value. The record starts at the instant of the step, so its first sample is the baseline. Filter declares that
// the samples pass a filter; the two-point method reads the filter's lag as dead time, so such a configuration is refused.
//
//   using Identifier = Tuning::StepTwoPoint<+[] {
//       return Tuning::StepTwoPointBuilder<float>().Step(1.0f).FixedRate(10.0f).Samples(150).Tail(10);
//   }>;
template<std::floating_point T>
class StepTwoPointBuilder {
public:
	using Real = T;


private:
	T stepValue{};
	T rateValue{};
	T filterValue{};
	uint32 samplesValue = 0;
	uint32 tailValue = 0;
	bool hasStep = false;
	bool hasRate = false;
	bool hasSamples = false;
	bool hasTail = false;
	bool hasFilter = false;
	bool stepRepeated = false;
	bool rateRepeated = false;
	bool samplesRepeated = false;
	bool tailRepeated = false;
	bool filterRepeated = false;


public:
	// The size of the step, in the unit of the output divided by the unit of the input.
	constexpr StepTwoPointBuilder& Step(T size) {
		stepRepeated = stepRepeated || hasStep;
		stepValue = size;
		hasStep = true;
		return *this;
	}


	// The sample rate in hertz. The time constant and the dead time are counts of samples over this rate, in seconds.
	constexpr StepTwoPointBuilder& FixedRate(T hertz) {
		rateRepeated = rateRepeated || hasRate;
		rateValue = hertz;
		hasRate = true;
		return *this;
	}


	// The number of samples of the record.
	constexpr StepTwoPointBuilder& Samples(uint32 count) {
		samplesRepeated = samplesRepeated || hasSamples;
		samplesValue = count;
		hasSamples = true;
		return *this;
	}


	// The number of the last samples that give the final value.
	constexpr StepTwoPointBuilder& Tail(uint32 count) {
		tailRepeated = tailRepeated || hasTail;
		tailValue = count;
		hasTail = true;
		return *this;
	}


	// The cut-off of a filter in front of the samples. A configuration that has one is refused.
	constexpr StepTwoPointBuilder& Filter(T cutoff) {
		filterRepeated = filterRepeated || hasFilter;
		filterValue = cutoff;
		hasFilter = true;
		return *this;
	}


	constexpr bool HasStep() const {
		return hasStep;
	}


	constexpr bool HasRate() const {
		return hasRate;
	}


	constexpr bool HasSamples() const {
		return hasSamples;
	}


	constexpr bool HasTail() const {
		return hasTail;
	}


	constexpr bool HasFilter() const {
		return hasFilter;
	}


	constexpr bool StepRepeated() const {
		return stepRepeated;
	}


	constexpr bool RateRepeated() const {
		return rateRepeated;
	}


	constexpr bool SamplesRepeated() const {
		return samplesRepeated;
	}


	constexpr bool TailRepeated() const {
		return tailRepeated;
	}


	constexpr bool FilterRepeated() const {
		return filterRepeated;
	}


	constexpr T StepValue() const {
		return stepValue;
	}


	constexpr T RateValue() const {
		return rateValue;
	}


	constexpr uint32 SamplesValue() const {
		return samplesValue;
	}


	constexpr uint32 TailValue() const {
		return tailValue;
	}
};


template<typename Builder>
concept StepTwoPointBuilderType = requires {
	typename Builder::Real;
} && std::floating_point<typename Builder::Real> && std::same_as<Builder, StepTwoPointBuilder<typename Builder::Real>>;


// The state of an identification: collecting samples, done with a model, or invalid. An invalid record has a NaN sample, or a response
// whose final value does not move in the direction of the step. Once the state is not collecting, further samples do not change it.
enum class StepTwoPointState {
	collecting,
	done,
	invalid
};


// The two-point identification: the 28.3 % and 63.2 % times of the response, the time constant tau = 1.5 (t63 - t28) and the dead time
// theta = t63 - tau, and the gain as the change of the output over the step. The times are linear interpolations between samples. The
// dead time is not negative: a negative estimate, which noise can give, is set to zero. The record is held in the identifier, and the
// identification runs once, when the last sample is pushed.
template<auto Make>
requires StepTwoPointBuilderType<decltype(Make())>
class StepTwoPoint {
public:
	using Real = typename decltype(Make())::Real;


private:
	static constexpr decltype(Make()) config = Make();
	static constexpr bool hasStep = config.HasStep();
	static constexpr bool hasRate = config.HasRate();
	static constexpr bool hasSamples = config.HasSamples();
	static constexpr bool hasTail = config.HasTail();
	static constexpr bool hasFilter = config.HasFilter();
	static constexpr Real stepLimit = config.StepValue();
	static constexpr Real rateLimit = config.RateValue();
	static constexpr Real periodLimit = rateLimit > Real(0) ? Real(1) / rateLimit : Real(0);
	static constexpr bool stepFinite = IsFinite(stepLimit);
	static constexpr bool rateFinite = IsFinite(rateLimit);

	static_assert(hasStep, "StepTwoPoint: give a Step");
	static_assert(hasRate, "StepTwoPoint: give a FixedRate");
	static_assert(hasSamples, "StepTwoPoint: give Samples");
	static_assert(hasTail, "StepTwoPoint: give a Tail");
	static_assert(!config.StepRepeated(), "StepTwoPoint: give Step once");
	static_assert(!config.RateRepeated(), "StepTwoPoint: give FixedRate once");
	static_assert(!config.SamplesRepeated(), "StepTwoPoint: give Samples once");
	static_assert(!config.TailRepeated(), "StepTwoPoint: give Tail once");
	static_assert(!config.FilterRepeated(), "StepTwoPoint: give Filter once");
	static_assert(!hasStep || (stepFinite && stepLimit != Real(0)), "StepTwoPoint: the step must be finite and not zero");
	static_assert(!hasRate || (rateFinite && rateLimit > Real(0)), "StepTwoPoint: the fixed rate must be finite and above zero");
	static_assert(!hasSamples || config.SamplesValue() >= 8, "StepTwoPoint: Samples needs at least eight samples");
	static_assert(!hasSamples || config.SamplesValue() <= 4096, "StepTwoPoint: Samples must be at most 4096");
	static_assert(!hasSamples || !hasTail || (config.TailValue() >= 1 && config.TailValue() * 2 <= config.SamplesValue()),
		"StepTwoPoint: Tail must be from one sample to half of Samples");
	static_assert(!hasFilter, "StepTwoPoint: a filtered step needs the least-squares fit");

	static constexpr uint32 sampleCount = config.SamplesValue();
	static constexpr uint32 tailCount = config.TailValue();
	static constexpr uint32 storageCount = sampleCount > 0 ? sampleCount : 1;
	static constexpr Real lowLevel = Real(0.283);
	static constexpr Real highLevel = Real(0.632);
	static constexpr Real tauFactor = Real(1.5);

	Real record[storageCount]{};
	uint32 recorded = 0;
	StepTwoPointState state = StepTwoPointState::collecting;
	Real gainValue = Real(0);
	Real timeConstantValue = Real(0);
	Real deadTimeValue = Real(0);


public:
	constexpr StepTwoPoint() = default;


	// One sample of the response, in order, from the instant of the step. The identification runs when the last sample of the record
	// is pushed. A NaN sample makes the state invalid.
	StepTwoPointState Push(Real sample) {
		if (state != StepTwoPointState::collecting) {
			return state;
		}

		if (!IsFinite(sample)) {
			state = StepTwoPointState::invalid;
			return state;
		}

		record[recorded] = sample;
		recorded = recorded + 1;
		if (recorded == sampleCount) {
			Identify();
		}
		return state;
	}


	StepTwoPointState State() const {
		return state;
	}


	// The model of a done identification: the gain, the time constant and the dead time, in seconds. The state must be
	// done.
	Fopdt<Real> Model() const {
		SystemAssert(state == StepTwoPointState::done);
		return Fopdt<Real>(gainValue, timeConstantValue, deadTimeValue);
	}


private:
	struct Crossing {
		bool found;
		Real index;
	};


	// The first sample from the baseline on that reaches the level, in samples, with a linear interpolation to the level. The largest
	// sample of the record is past both levels, because the final value is the mean of the tail and the levels are below it, so a
	// finite record always has a crossing; the not-found branch is defensive.
	Crossing FindCrossing(Real level, Real change) const {
		for (uint32 index = 1; index < sampleCount; index = index + 1) {
			const bool reached = change > Real(0) ? record[index] >= level : record[index] <= level;
			if (reached) {
				const Real before = record[index - 1];
				const Real fraction = (level - before) / (record[index] - before);
				return Crossing{true, static_cast<Real>(index - 1) + fraction};
			}
		}
		return Crossing{false, Real(0)};
	}


	void Identify() {
		const Real baseline = record[0];
		Real tailSum = Real(0);
		for (uint32 index = sampleCount - tailCount; index < sampleCount; index = index + 1) {
			tailSum = tailSum + record[index];
		}
		const Real change = tailSum / static_cast<Real>(tailCount) - baseline;
		if (!(change * stepLimit > Real(0))) {
			state = StepTwoPointState::invalid;
			return;
		}

		const Crossing low = FindCrossing(baseline + lowLevel * change, change);
		const Crossing high = FindCrossing(baseline + highLevel * change, change);
		if (!low.found || !high.found || !(high.index > low.index)) {
			state = StepTwoPointState::invalid;
			return;
		}

		const Real timeConstant = tauFactor * (high.index - low.index) * periodLimit;
		Real deadTime = high.index * periodLimit - timeConstant;
		if (deadTime < Real(0)) {
			deadTime = Real(0);
		}

		gainValue = change / stepLimit;
		timeConstantValue = timeConstant;
		deadTimeValue = deadTime;
		state = StepTwoPointState::done;
	}
};


}
