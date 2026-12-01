#pragma once
#include <VHAL.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Math/Filter/LowPassFilter.h>
#include <Utilities/Math/Tuning/Extremum/Dither.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cmath>
#include <concepts>


namespace Tuning {


// The configuration of an extremum seeker. The builder accepts its calls in any order, and ExtremumSeeker checks the finished
// configuration. A call given twice is refused. Limits is a module: without it the estimate is not bounded.
template<std::floating_point T>
class ExtremumSeekerBuilder {
public:
	using Real = T;


private:
	T amplitudeValue = T(0);
	T frequencyValue = T(0);
	T gainValue = T(0);
	T highPassValue = T(0);
	T demodulationValue = T(0);
	T initialValue = T(0);
	T rateValue = T(0);
	T minValue = T(0);
	T maxValue = T(0);
	bool hasDither = false;
	bool hasGain = false;
	bool hasHighPass = false;
	bool hasDemodulation = false;
	bool hasInitial = false;
	bool hasRate = false;
	bool hasLimits = false;
	bool ditherRepeated = false;
	bool gainRepeated = false;
	bool highPassRepeated = false;
	bool demodulationRepeated = false;
	bool initialRepeated = false;
	bool rateRepeated = false;
	bool limitsRepeated = false;


public:
	// The dither: its amplitude a and its frequency w in hertz. Its period in ticks is the fixed rate over the frequency.
	constexpr ExtremumSeekerBuilder& Dither(T amplitude, T frequency) {
		ditherRepeated = ditherRepeated || hasDither;
		amplitudeValue = amplitude;
		frequencyValue = frequency;
		hasDither = true;
		return *this;
	}


	// The gain k of the integrator, per second: the estimate moves by k h times the demodulated gradient each tick, h = 1 / FixedRate.
	constexpr ExtremumSeekerBuilder& Gain(T gain) {
		gainRepeated = gainRepeated || hasGain;
		gainValue = gain;
		hasGain = true;
		return *this;
	}


	// The corner of the washout, in hertz. It removes the mean of the measured objective.
	constexpr ExtremumSeekerBuilder& HighPass(T corner) {
		highPassRepeated = highPassRepeated || hasHighPass;
		highPassValue = corner;
		hasHighPass = true;
		return *this;
	}


	// The corner of the low-pass after the multiplier, in hertz.
	constexpr ExtremumSeekerBuilder& Demodulation(T corner) {
		demodulationRepeated = demodulationRepeated || hasDemodulation;
		demodulationValue = corner;
		hasDemodulation = true;
		return *this;
	}


	// The estimate at the start.
	constexpr ExtremumSeekerBuilder& Initial(T start) {
		initialRepeated = initialRepeated || hasInitial;
		initialValue = start;
		hasInitial = true;
		return *this;
	}


	// The tick rate of the loop, in hertz. The loop calls Input and Update once per tick at this rate.
	constexpr ExtremumSeekerBuilder& FixedRate(T hz) {
		rateRepeated = rateRepeated || hasRate;
		rateValue = hz;
		hasRate = true;
		return *this;
	}


	// The estimate and the probe are clamped to [Min, Max].
	constexpr ExtremumSeekerBuilder& Limits(T min, T max) {
		limitsRepeated = limitsRepeated || hasLimits;
		minValue = min;
		maxValue = max;
		hasLimits = true;
		return *this;
	}


	constexpr bool HasDither() const {
		return hasDither;
	}


	constexpr bool HasGain() const {
		return hasGain;
	}


	constexpr bool HasHighPass() const {
		return hasHighPass;
	}


	constexpr bool HasDemodulation() const {
		return hasDemodulation;
	}


	constexpr bool HasInitial() const {
		return hasInitial;
	}


	constexpr bool HasRate() const {
		return hasRate;
	}


	constexpr bool HasLimits() const {
		return hasLimits;
	}


	constexpr bool DitherRepeated() const {
		return ditherRepeated;
	}


	constexpr bool GainRepeated() const {
		return gainRepeated;
	}


	constexpr bool HighPassRepeated() const {
		return highPassRepeated;
	}


	constexpr bool DemodulationRepeated() const {
		return demodulationRepeated;
	}


	constexpr bool InitialRepeated() const {
		return initialRepeated;
	}


	constexpr bool RateRepeated() const {
		return rateRepeated;
	}


	constexpr bool LimitsRepeated() const {
		return limitsRepeated;
	}


	constexpr T AmplitudeValue() const {
		return amplitudeValue;
	}


	constexpr T FrequencyValue() const {
		return frequencyValue;
	}


	constexpr T GainValue() const {
		return gainValue;
	}


	constexpr T HighPassValue() const {
		return highPassValue;
	}


	constexpr T DemodulationValue() const {
		return demodulationValue;
	}


	constexpr T InitialValue() const {
		return initialValue;
	}


	constexpr T RateValue() const {
		return rateValue;
	}


	constexpr T MinValue() const {
		return minValue;
	}


	constexpr T MaxValue() const {
		return maxValue;
	}
};


template<typename Builder>
concept ExtremumSeekerBuilderType = requires {
	typename Builder::Real;
} && std::floating_point<typename Builder::Real> && std::same_as<Builder, ExtremumSeekerBuilder<typename Builder::Real>>;


// The sinusoidal-dither extremum seeker for a maximum, as a per-tick stepper. Input returns the value to apply this tick, the estimate
// plus a times the dither's sine, and Update takes the objective measured there. The estimate moves by k h times z, where z is the
// washed and demodulated product of the measurement and the sine, h = 1 / FixedRate and k the gain per second: theta += k h z (the
// ascent law). A measurement that is not finite, or an update without an input, is refused with invalidParameter, and the estimate
// does not move. The seeker never stops.
//
// The builder requires time-scale separation: the separation number Q = k a w_d / w^2 = k a Demodulation / (2 pi f^2) must be below
// 0.04, where w_d = 2 pi Demodulation and w = 2 pi f. This is a requirement, not a derived bound. The averaging needs the loop slow
// against the dither. The measured edge of the averaging lies between 0.06 and 0.10, and 0.04 keeps a margin.
//
// Jury bound of the sampled averaged system, derived in TestExtremumSeeker.cpp: 0 < k a G H / (2 FixedRate) < 4 T + 2 with
// T = FixedRate / (2 pi Demodulation), G the washout factor and H = -J''. The separation rule binds first for the configuration of
// TestExtremumSeeker: at k a = 0.05, FixedRate 1000 Hz and Demodulation 0.5 Hz the Jury bound needs G H below about 5.1e7.
template<auto Make>
requires ExtremumSeekerBuilderType<decltype(Make())>
class ExtremumSeeker {
public:
	using Real = typename decltype(Make())::Real;


private:
	static constexpr decltype(Make()) config = Make();
	static constexpr Real pi = static_cast<Real>(3.14159265358979323846L);
	static constexpr Real amplitudeLimit = config.AmplitudeValue();
	static constexpr Real frequencyLimit = config.FrequencyValue();
	static constexpr Real gainLimit = config.GainValue();
	static constexpr Real highPassLimit = config.HighPassValue();
	static constexpr Real demodulationLimit = config.DemodulationValue();
	static constexpr Real initialLimit = config.InitialValue();
	static constexpr Real rateLimit = config.RateValue();
	static constexpr Real minLimit = config.MinValue();
	static constexpr Real maxLimit = config.MaxValue();
	static constexpr bool limited = config.HasLimits();

	static_assert(config.HasDither(), "ExtremumSeeker: give a Dither");
	static_assert(config.HasGain(), "ExtremumSeeker: give a Gain");
	static_assert(config.HasHighPass(), "ExtremumSeeker: give a HighPass");
	static_assert(config.HasDemodulation(), "ExtremumSeeker: give a Demodulation");
	static_assert(config.HasInitial(), "ExtremumSeeker: give an Initial");
	static_assert(config.HasRate(), "ExtremumSeeker: give a FixedRate");
	static_assert(!config.DitherRepeated(), "ExtremumSeeker: give Dither once");
	static_assert(!config.GainRepeated(), "ExtremumSeeker: give Gain once");
	static_assert(!config.HighPassRepeated(), "ExtremumSeeker: give HighPass once");
	static_assert(!config.DemodulationRepeated(), "ExtremumSeeker: give Demodulation once");
	static_assert(!config.InitialRepeated(), "ExtremumSeeker: give Initial once");
	static_assert(!config.RateRepeated(), "ExtremumSeeker: give FixedRate once");
	static_assert(!config.LimitsRepeated(), "ExtremumSeeker: give Limits once");
	static_assert(std::isfinite(amplitudeLimit) && amplitudeLimit > Real(0), "ExtremumSeeker: the dither amplitude must be positive");
	static_assert(std::isfinite(frequencyLimit) && frequencyLimit > Real(0), "ExtremumSeeker: the dither frequency must be positive");
	static_assert(std::isfinite(rateLimit) && rateLimit > Real(0), "ExtremumSeeker: the fixed rate must be positive");
	static_assert(std::isfinite(gainLimit) && gainLimit > Real(0), "ExtremumSeeker: the gain must be positive");
	static_assert(std::isfinite(initialLimit), "ExtremumSeeker: the initial estimate must be finite");
	static_assert(highPassLimit > Real(0) && highPassLimit < frequencyLimit,
		"ExtremumSeeker: the high-pass corner must be below the dither frequency");
	static_assert(demodulationLimit > Real(0) && demodulationLimit < frequencyLimit,
		"ExtremumSeeker: the demodulation corner must be below the dither frequency");
	static_assert(!limited || minLimit < maxLimit, "ExtremumSeeker: Limits needs Min < Max");
	static_assert(!limited || (initialLimit >= minLimit && initialLimit <= maxLimit),
		"ExtremumSeeker: the initial estimate must lie between the limits");

	// The dither period in ticks: the rate over the frequency, an integer of at least four.
	static constexpr Real periodTicks = rateLimit / frequencyLimit;
	static constexpr uint32 period = static_cast<uint32>(periodTicks + Real(0.5));
	static constexpr Real periodOffset = periodTicks - static_cast<Real>(period);
	static_assert(period >= 4 && periodOffset < Real(0.001) && periodOffset > Real(-0.001),
		"ExtremumSeeker: the dither period must be an integer number of ticks, at least 4");

	// The separation number Q = k a w_d / w^2 = k a Demodulation / (2 pi f^2), with the gain k per second. A requirement, not derived.
	static constexpr Real separationNumber = gainLimit * amplitudeLimit * demodulationLimit / (Real(2) * pi * frequencyLimit * frequencyLimit);
	static_assert(separationNumber < Real(0.04),
		"ExtremumSeeker: the separation number Gain Amplitude Demodulation / (2 pi Frequency^2) must be below 0.04, so the loop is slow against the dither");

	static constexpr Real samplingTime = Real(1) / rateLimit;
	static constexpr Real gainPerTick = gainLimit * samplingTime;
	static constexpr Real demodulationTime = Real(1) / (Real(2) * pi * demodulationLimit);
	static constexpr Real washoutTime = Real(1) / (Real(2) * pi * highPassLimit);

	// The washout is the first-order low-pass of the same discretisation as LowPassFilter, with its state primed at the first
	// measurement. A zero start would pass the objective's level into the product for about a cutoff time, and the drift it builds
	// is not small against the gain.
	static constexpr Real washoutSamples = washoutTime / samplingTime;
	static constexpr Real washoutGain = Real(1) / (washoutSamples + Real(1));
	static constexpr Real washoutPole = washoutSamples / (washoutSamples + Real(1));

	DitherOscillator<Real, period> oscillator;
	LowPassFilter<Real> demodulation{ demodulationTime, samplingTime };
	Real washoutLevel = Real(0);
	bool washoutPrimed = false;
	Real estimate = initialLimit;
	Real pendingSine = Real(0);
	Real pendingProbe = Real(0);
	bool awaiting = false;


public:
	// The value to apply this tick: the estimate plus the dither, clamped to the limits. Until it is reported the same value is returned.
	Real Input() {
		if (!awaiting) {
			pendingSine = oscillator.Next();
			pendingProbe = Bounded(estimate + amplitudeLimit * pendingSine);
			awaiting = true;
		}
		return pendingProbe;
	}


	// The objective measured at the value of Input. It is washed, multiplied by the sine of the tick, demodulated, and integrated.
	ResultStatus Update(Real measured) {
		if (!awaiting || !std::isfinite(measured)) {
			return ResultStatus::invalidParameter;
		}

		awaiting = false;
		if (!washoutPrimed) {
			washoutLevel = measured;
			washoutPrimed = true;
		}
		washoutLevel = washoutGain * measured + washoutPole * washoutLevel;
		const Real highPassed = measured - washoutLevel;
		demodulation.Set(highPassed * pendingSine).Resolve();
		estimate = Bounded(estimate + gainPerTick * demodulation.Get());
		return ResultStatus::ok;
	}


	// The searched value, the estimate of the extremum.
	Real Estimate() const {
		return estimate;
	}


private:
	static Real Bounded(Real value) {
		if constexpr (limited) {
			return std::clamp(value, minLimit, maxLimit);
		} else {
			return value;
		}
	}
};


}
