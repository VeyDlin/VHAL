#pragma once
#include <Utilities/CompileTime/BuilderFunction.h>
#include <Utilities/CompileTime/OptionalStage.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Math/Estimation/Builder.h>
#include <Utilities/Math/Setters.h>
#include <Utilities/Math/Turns.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <limits>
#include <numbers>
#include <type_traits>


// A second-order phase-locked loop: the angle and the speed of a measured angle, in turns and turns per second. The angle is kept in
// [0, 1) turns, the range of an encoder measurement, so a float angle does not lose resolution as the rotor turns. The error is the
// difference of two values in [0, 1), reduced to [-1/2, 1/2] by Turns::WrapTurns: the estimate follows the short way round the cycle.
//
// The continuous loop, with the error e = theta_measured - theta_hat (wrapped), is
//
//     theta_hat' = omega_hat + 2 zeta wn e
//     omega_hat' = wn^2 e + a_ff
//
// where wn = 2 pi fn is the natural frequency in rad/s, zeta the damping, and a_ff the acceleration feedforward (a module of the
// builder, zero otherwise). The discrete form is the explicit Euler step with the sampling period Ts = 1 / rate, taken with the speed
// before the update:
//
//     e_k        = wrap(z_k - theta_k)                     (z_k in [0, 1), wrap to [-1/2, 1/2])
//     theta_k+1  = wrapUnit(theta_k + Ts (omega_k + 2 zeta wn e_k))   (into [0, 1))
//     omega_k+1  = omega_k + Ts (wn^2 e_k + a_ff,k)
//
// Stability. Without the input and the wrap, with c = wn Ts, the recurrence of (theta, omega) is
//
//     theta_k+1 = (1 - 2 zeta c) theta_k + Ts omega_k
//     omega_k+1 = omega_k - Ts wn^2 theta_k
//
// Its characteristic polynomial is p(lambda) = lambda^2 + a1 lambda + a0 with a1 = -(2 - 2 zeta c) and a0 = 1 - 2 zeta c + c^2. The
// Jury conditions for a second-order real polynomial are p(1) > 0, p(-1) > 0 and |a0| < 1, which are derived here as follows:
//
//     p(1)  = 1 + a1 + a0 = c^2                 > 0       for c > 0
//     p(-1) = 1 - a1 + a0 = c^2 - 4 zeta c + 4  > 0
//     a0 < 1    <=>  c^2 - 2 zeta c < 0          <=>  c < 2 zeta
//     a0 > -1   <=>  c^2 - 2 zeta c + 2 > 0
//
// The loop is stable exactly when c < 2 zeta, c^2 - 4 zeta c + 4 > 0 and c^2 - 2 zeta c + 2 > 0. For zeta = 0.707 the first is
// wn Ts < 1.414. An undamped loop (zeta = 0) is never stable with the Euler step. The builder and the setters refuse a loop outside
// the rule.
//
// Steady error of a ramp. Let the measured angle have a constant acceleration a, z_k = a (k Ts)^2 / 2. In steady state the error is
// constant, so the speed increment is zero in the error term: omega_k+1 - omega_k = Ts (wn^2 e + a_ff) must equal the increment of the
// true speed, a Ts. Without feedforward, e = a / wn^2 exactly; with a_ff = a, e = 0. The steady speed is a (k Ts + Ts / 2) - 2 zeta wn e.
//
// Step per tick. The estimate moves by Ts (omega + 2 zeta wn e) in one tick. With |e| <= 1/2 the move is below one turn when
// |omega| < (1 - zeta c) / Ts = (1 - zeta c) rate, so one wrap of the angle is enough for any speed the loop can follow. The rate
// and the speed are in turns per second.
//
// The builder is a chain of module calls. Bandwidth(hz, zeta) and FixedRate(hz) are required; Feedforward() adds the acceleration
// input, and SetFeedforward is declared only then. Every message starts with "PLL: ".
namespace Estimation {


// The Jury conditions of the error recurrence: with c = wn Ts (the natural frequency in rad/s times the sampling period) and the
// damping zeta, the loop is stable when the poles of lambda^2 + a1 lambda + a0 lie inside the unit circle.
template<std::floating_point T>
constexpr bool PllLoopStable(T c, T zeta) {
	const T a0 = T(1) - T(2) * zeta * c + c * c;
	const T a1 = std::abs(T(2) - T(2) * zeta * c);
	return a0 < T(1) && a0 > T(-1) && a1 < T(1) + a0;
}


// The natural frequency in rad/s of a frequency in hertz, in the number type.
template<std::floating_point T>
constexpr T PllAngularRate(T hertz) {
	return T(2 * std::numbers::pi) * hertz;
}


// The configuration of a PLL. The number type is a floating type. Each module is a type, so a builder without Feedforward has no
// input and no setter for it.
template<std::floating_point T, bool Ff = false>
struct PllBuilder {
	using Type = T;

	static constexpr bool feedforward = Ff;

	T naturalHertz = T(0);
	T damping = T(0);
	uint32 hertz = 0;

	// The natural frequency in hertz and the damping of the loop.
	constexpr PllBuilder<T, Ff> Bandwidth(T naturalFrequency, T zeta) const {
		return PllBuilder<T, Ff>{ naturalFrequency, zeta, hertz };
	}


	// The rate of the estimator in hertz; the sampling period is its inverse.
	constexpr PllBuilder<T, Ff> FixedRate(uint32 rate) const {
		return PllBuilder<T, Ff>{ naturalHertz, damping, rate };
	}


	// The acceleration feedforward, in turns per second squared. It is given once.
	constexpr PllBuilder<T, true> Feedforward() const requires (!Ff) {
		return PllBuilder<T, true>{ naturalHertz, damping, hertz };
	}


	// The rules between the modules, checked on the finished builder.
	constexpr void Check() const {
		Require<"PLL: Bandwidth(hz, zeta) is required, with a natural frequency above zero">(naturalHertz > T(0));
		Require<"PLL: the natural frequency must be finite">(naturalHertz < std::numeric_limits<T>::infinity());
		Require<"PLL: the damping must be zero or more">(damping >= T(0));
		Require<"PLL: the damping must be finite">(damping < std::numeric_limits<T>::infinity());
		Require<"PLL: FixedRate(hz) is required, with a rate above zero">(hertz > 0);
		Require<"PLL: the loop is unstable at this bandwidth and rate: lower the natural frequency or raise the rate">(
			PllLoopStable(PllAngularRate(naturalHertz) / static_cast<T>(hertz), damping));
	}
};


namespace PllDetail {


// The input of a PLL with the feedforward module: a value, and no field at all without it.
template<typename Type>
struct Feedforward {
	Type value = Type(0);
};


// An angle of any finite value in turns, wrapped into [0, 1). The whole-turn part is taken off by a truncating conversion, and the
// fraction, which lies in (-1, 1), is wrapped by Turns::WrapUnit. A value of at least 2^(digits - 1) has no fraction: every such float is
// a whole number of turns, and it wraps to zero. The whole part is a 32-bit integer for a float and a 64-bit one for a double, so the
// conversion is valid for every magnitude below the limit.
template<std::floating_point T>
constexpr T WrapAngle(T turns) {
	using Whole = std::conditional_t<std::same_as<T, float>, std::int32_t, std::int64_t>;
	constexpr T wholeLimit = static_cast<T>(std::uint64_t{1} << (std::numeric_limits<T>::digits - 1));
	if (std::abs(turns) >= wholeLimit) {
		return T(0);
	}

	const Whole whole = static_cast<Whole>(turns);
	return Turns::WrapUnit<T>(turns - static_cast<T>(whole));
}


}


// A PLL whose configuration is the builder returned by Make: Pll<+[] { return PllBuilder<float>().Bandwidth(50.0f, 0.707f)
// .FixedRate(10000); }>. Update takes the measured angle in [0, 1) turns once per tick.
template<auto Make>
requires BuilderFunction<Make>
class Pll {
	using Config = decltype(Make());
	using Type = typename Config::Type;

	static constexpr bool feedforward = Config::feedforward;
	static constexpr Config config = Checked(Make());
	static constexpr Type period = Type(1) / static_cast<Type>(config.hertz);
	static constexpr Type initialRate = PllAngularRate(config.naturalHertz);

	Type angle = Type(0);
	Type speed = Type(0);
	Type error = Type(0);
	Type naturalRate = initialRate;
	Type damping = config.damping;
	Type twoDampingRate = Type(2) * config.damping * initialRate;
	Type rateSquared = initialRate * initialRate;

	[[no_unique_address]] OptionalStage<feedforward, PllDetail::Feedforward<Type>> input;


public:
	// The estimated angle in [0, 1) turns and the estimated speed in turns per second, both for the next tick.
	Type Angle() const {
		return angle;
	}


	Type Speed() const {
		return speed;
	}


	// The error of the last tick, wrapped to [-1/2, 1/2] turns.
	Type Error() const {
		return error;
	}


	// The natural frequency in rad/s and the damping as they are now.
	Type NaturalRate() const {
		return naturalRate;
	}


	Type Damping() const {
		return damping;
	}


	// The acceleration input. Declared only with the Feedforward module.
	Type Acceleration() const requires (feedforward) {
		return input.value;
	}


	// Sets the estimated angle and speed, and clears the error. The angle of any finite value is wrapped into [0, 1) by its whole-turn part.
	// A NaN or an infinite angle or speed is refused with outOfRange, and the old state stays.
	ResultStatus Reset(Type theta, Type omega) {
		if (!std::isfinite(theta) || !std::isfinite(omega)) {
			return ResultStatus::outOfRange;
		}

		angle = PllDetail::WrapAngle<Type>(theta);
		speed = omega;
		error = Type(0);
		return ResultStatus::ok;
	}


	// One tick: the measured angle in [0, 1) turns.
	void Update(Type measured) {
		error = Turns::WrapTurns<Type>(measured - angle);
		Type previousSpeed = speed;
		Type acceleration = Type(0);
		if constexpr (feedforward) {
			acceleration = input.value;
		}
		angle = Turns::WrapUnit<Type>(angle + period * (previousSpeed + twoDampingRate * error));
		speed += period * (rateSquared * error + acceleration);
	}


	// The natural frequency in hertz and the damping. A value that does not fit the type, or a NaN, is refused with outOfRange. A
	// natural frequency of zero or less, or a negative damping, and a loop the rate cannot follow, are refused with invalidParameter.
	// The old values stay in every case.
	template<std::floating_point F>
	ResultStatus SetBandwidth(F naturalFrequency, F zeta) {
		if (!Setters::ValueFits<Type>(naturalFrequency) || !Setters::ValueFits<Type>(zeta)) {
			return ResultStatus::outOfRange;
		}
		if (!(naturalFrequency > F(0)) || !(zeta >= F(0))) {
			return ResultStatus::invalidParameter;
		}
		const Type hertzValue = static_cast<Type>(naturalFrequency);
		const Type zetaValue = static_cast<Type>(zeta);
		if (!PllLoopStable(PllAngularRate(hertzValue) * period, zetaValue)) {
			return ResultStatus::invalidParameter;
		}
		naturalRate = PllAngularRate(hertzValue);
		damping = zetaValue;
		twoDampingRate = Type(2) * zetaValue * naturalRate;
		rateSquared = naturalRate * naturalRate;
		return ResultStatus::ok;
	}


	// The acceleration input, in turns per second squared. A value that is not a number or is too large for the type is refused with
	// outOfRange, and the old value stays. Declared only with the Feedforward module.
	template<std::floating_point F>
	ResultStatus SetFeedforward(F value) requires (feedforward) {
		if (!Setters::ValueFits<Type>(value)) {
			return ResultStatus::outOfRange;
		}
		input.value = static_cast<Type>(value);
		return ResultStatus::ok;
	}
};


}
