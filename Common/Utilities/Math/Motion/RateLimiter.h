#pragma once
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Motion/RateKernel.h>
#include <concepts>
#include <type_traits>


namespace Motion {


// The configuration of a rate limiter. The number type appears here once: RateLimiterBuilder<float>() and so on. The builder accepts
// its calls in any order; the rules of the finished configuration are checked by RateLimiter.
//
//   using Limit = Motion::RateLimiter<+[] {
//       return Motion::RateLimiterBuilder<float>().Rising(2.0f).Falling(4.0f).Period(0.001f);
//   }>;
template<RealType T>
class RateLimiterBuilder {
public:
	using Real = T;


private:
	T symmetricSlope{};
	T risingSlope{};
	T fallingSlope{};
	T periodValue{};
	bool hasSymmetric = false;
	bool hasRising = false;
	bool hasFalling = false;
	bool hasPeriod = false;


public:
	// The same slope in both directions, in units per second.
	constexpr RateLimiterBuilder& Symmetric(T slope) {
		symmetricSlope = slope;
		hasSymmetric = true;
		return *this;
	}


	// The slope of a rising target, in units per second.
	constexpr RateLimiterBuilder& Rising(T slope) {
		risingSlope = slope;
		hasRising = true;
		return *this;
	}


	// The slope of a falling target, in units per second.
	constexpr RateLimiterBuilder& Falling(T slope) {
		fallingSlope = slope;
		hasFalling = true;
		return *this;
	}


	// The fixed period of Step, in seconds. Without it Step takes the period as an argument.
	constexpr RateLimiterBuilder& Period(T seconds) {
		periodValue = seconds;
		hasPeriod = true;
		return *this;
	}


	constexpr bool HasSymmetric() const {
		return hasSymmetric;
	}


	constexpr bool HasRising() const {
		return hasRising;
	}


	constexpr bool HasFalling() const {
		return hasFalling;
	}


	constexpr bool HasPeriod() const {
		return hasPeriod;
	}


	constexpr T SymmetricSlope() const {
		return symmetricSlope;
	}


	constexpr T RisingSlope() const {
		return risingSlope;
	}


	constexpr T FallingSlope() const {
		return fallingSlope;
	}


	constexpr T PeriodValue() const {
		return periodValue;
	}
};


// The slopes of a rate limiter. A symmetric limiter keeps one slope; an asymmetric one keeps a rising and a falling slope.
// Only the setter of the configured form is declared.
template<RealType T, bool symmetric>
class RateSlopes {
private:
	T risingSlope{};
	T fallingSlope{};


public:
	constexpr RateSlopes(T rising, T falling) : risingSlope(rising), fallingSlope(falling) {
	}


	void SetRising(T slope) {
		risingSlope = slope;
	}


	void SetFalling(T slope) {
		fallingSlope = slope;
	}


protected:
	constexpr T RiseStep(T period) const {
		return risingSlope * period;
	}


	constexpr T FallStep(T period) const {
		return fallingSlope * period;
	}
};


template<RealType T>
class RateSlopes<T, true> {
private:
	T symmetricSlope{};


public:
	// The second argument is the falling slope of the asymmetric form; a symmetric limiter has only the one slope.
	constexpr RateSlopes(T slope, T) : symmetricSlope(slope) {
	}


	void SetSymmetric(T slope) {
		symmetricSlope = slope;
	}


protected:
	constexpr T RiseStep(T period) const {
		return symmetricSlope * period;
	}


	constexpr T FallStep(T period) const {
		return symmetricSlope * period;
	}
};


template<typename Builder>
concept RateLimiterBuilderType = requires {
	typename Builder::Real;
} && std::same_as<Builder, RateLimiterBuilder<typename Builder::Real>>;


// The symmetric flag of the configuration that Make returns. A template variable, so the base class can be chosen from it.
template<auto Make>
inline constexpr bool RateLimiterIsSymmetric = Make().HasSymmetric();


// A rate limiter that moves a value toward a target by at most its slope times the period in one step. The configuration is a
// captureless lambda that returns a RateLimiterBuilder (see RateLimiterBuilder).
//
// Step(target) takes the period of the builder. Step(target, period) takes it as an argument; it exists when the builder has no
// Period(). The slope setters exist for the configured form only: SetSymmetric for a symmetric limiter, SetRising and SetFalling
// otherwise.
//
// The value moves by MoveToward, the rate-limit kernel of Motion/RateKernel.h. The rules of the configuration are checked here, on
// the finished builder, so a message names this class.
template<auto Make>
requires RateLimiterBuilderType<decltype(Make())>
class RateLimiter : public RateSlopes<typename decltype(Make())::Real, RateLimiterIsSymmetric<Make>> {
public:
	using Real = typename decltype(Make())::Real;


private:
	static constexpr decltype(Make()) config = Make();
	static constexpr bool fixedPeriod = config.HasPeriod();
	Real value{};

	static_assert(
		config.HasSymmetric() || (config.HasRising() && config.HasFalling()),
		"RateLimiter: give Symmetric, or both Rising and Falling");
	static_assert(
		!(config.HasSymmetric() && (config.HasRising() || config.HasFalling())),
		"RateLimiter: Symmetric cannot be combined with Rising or Falling");
	static_assert(!config.HasSymmetric() || !(config.SymmetricSlope() < Real(0)), "RateLimiter: the slope must not be negative");
	static_assert(!config.HasRising() || !(config.RisingSlope() < Real(0)), "RateLimiter: the rising slope must not be negative");
	static_assert(!config.HasFalling() || !(config.FallingSlope() < Real(0)), "RateLimiter: the falling slope must not be negative");
	static_assert(!config.HasPeriod() || (Real(0) < config.PeriodValue()), "RateLimiter: the period must be positive");


public:
	constexpr RateLimiter() : RateSlopes<Real, RateLimiterIsSymmetric<Make>>(
		config.HasSymmetric() ? config.SymmetricSlope() : config.RisingSlope(),
		config.HasSymmetric() ? config.SymmetricSlope() : config.FallingSlope()) {
	}


	// The value that the limiter holds.
	constexpr Real Get() const {
		return value;
	}


	// Sets the value without a step.
	void Reset(Real start) {
		value = start;
	}


	// One step toward the target with the period of the builder. Without a Period() in the builder this is a compile error: give the
	// period to Step(target, period).
	void Step(Real target) {
		static_assert(
			fixedPeriod,
			"RateLimiter: Step(target) needs the period of the builder; give Period() in the builder or call Step(target, period)");

		value = Motion::MoveToward<Real>(
			value,
			target,
			this->RiseStep(config.PeriodValue()),
			this->FallStep(config.PeriodValue()));
	}


	// One step toward the target over period seconds. Exists when the builder has no Period(). A negative period counts as zero, so the
	// value does not move: the kernel takes non-negative steps only.
	void Step(Real target, Real period) requires (!fixedPeriod) {
		Real elapsed = period < Real(0) ? Real(0) : period;
		value = Motion::MoveToward<Real>(value, target, this->RiseStep(elapsed), this->FallStep(elapsed));
	}
};


}
