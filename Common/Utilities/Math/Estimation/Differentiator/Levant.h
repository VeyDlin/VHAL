#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Math/MathUtilities.h>
#include <Utilities/Math/Setters.h>
#include <Utilities/Math/SquareRoot.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>


// Levant's robust exact differentiator of the first order. The signal f has a second derivative bounded by L, and the block estimates
// f (the signal) and f' (the derivative) from f alone. The continuous form, with the error e = z0 - f, is (Levant 1998, eqs. 3 and 4,
// with the printed gains alpha = 1.1 L and lambda = L^(1/2); Levant 2003, P1 eq. (14), with lambda0 = L^(1/2) on the power term):
//
//     z0' = z1 - lambda0 |e|^(1/2) sign(e)
//     z1' = -lambda1 sign(e),     lambda0 = L^(1/2),  lambda1 = 1.1 L
//
// The discrete form is the explicit Euler step of these equations at the sampling period Ts = 1 / rate. At order one the Taylor terms
// of the homogeneous discrete differentiator (Barbot, Levant, Livne, Lunz 2020, P2 eqs. 16 and 17) are empty, so the Euler step is that
// form, and the optional correction of its eq. (21) is not used. Its accuracy, P1 Theorem 7, is tau^(n+1-i) for the estimate of f^(i):
// tau^2 for the signal and tau for the derivative. The noise accuracy is eps^(1/2) for the derivative (Levant 1998, Theorem 2).
//
// The gains are fixed by the bound L, and the builder checks that the bound is above zero. The condition of the 1998 paper, alpha > C
// and the sufficient inequality lambda^2 >= 4 C (alpha + C) / (alpha - C), is not enforced by the builder: the paper calls it a crude
// estimate, and its own printed choice (alpha = 1.1 C, lambda = C^(1/2)) does not meet it. The printed pair is the one used, with the
// convergence function Phi = 0.988 < 1 that Theorem 1 of the paper requires.
//
// The builder is a chain of module calls. Order1(bound) and FixedRate(hz) are required. Every message starts with "Levant: ".
namespace Estimation {


// The ratio of the sign gain to the bound in the 1998 paper: alpha = 1.1 C.
template<std::floating_point T>
constexpr T LevantSignRatio() {
	return T(1.1);
}


// The configuration of a Levant differentiator. The number type is a floating type.
template<std::floating_point T>
struct LevantBuilder {
	using Type = T;

	T lipschitz = T(0);
	uint32 hertz = 0;
	uint8 order = 0;

	// The first order, with the bound L on the second derivative of the signal, in units of the signal per second squared.
	constexpr LevantBuilder<T> Order1(T bound) const {
		return LevantBuilder<T>{ bound, hertz, 1 };
	}


	// The rate of the estimator in hertz; the sampling period is its inverse.
	constexpr LevantBuilder<T> FixedRate(uint32 rate) const {
		return LevantBuilder<T>{ lipschitz, rate, order };
	}


	// The rules between the modules, checked on the finished builder.
	constexpr void Check() const {
		Require<"Levant: Order1(bound) is required, with a bound above zero">(order == 1 && lipschitz > T(0));
		Require<"Levant: FixedRate(hz) is required, with a rate above zero">(hertz > 0);
	}
};


namespace LevantDetail {


// The builder's rules, evaluated at the point of the differentiator's definition.
template<typename Config>
constexpr Config Checked(Config value) {
	value.Check();
	return value;
}


}


// A differentiator whose configuration is the builder returned by Make: Levant<+[] { return LevantBuilder<float>().Order1(100.0f)
// .FixedRate(10000); }>. Update takes the signal once per tick and returns the derivative estimate.
template<auto (*Make)()>
class Levant {
	using Config = decltype(Make());
	using Type = typename Config::Type;

	static constexpr Config config = LevantDetail::Checked(Make());
	static constexpr Type period = Type(1) / static_cast<Type>(config.hertz);

	Type lipschitz = config.lipschitz;
	Type powerGain = SquareRoot<Type>(config.lipschitz);
	Type signGain = LevantSignRatio<Type>() * config.lipschitz;
	Type signal = Type(0);
	Type derivative = Type(0);


public:
	// The estimate of the signal and of its derivative, for the next tick.
	Type Signal() const {
		return signal;
	}


	Type Derivative() const {
		return derivative;
	}


	// The bound L on the second derivative, as it is now.
	Type Lipschitz() const {
		return lipschitz;
	}


	// Sets the signal and the derivative estimates. The derivative is zero unless the caller knows it.
	void Reset(Type value, Type rate) {
		signal = value;
		derivative = rate;
	}


	// One tick: the signal sample. The error of the estimate is taken before the step, then both estimates step by Euler. Returns the
	// derivative estimate for the next tick.
	Type Update(Type sample) {
		const Type error = signal - sample;
		const Type sign = MathUtilities::Sign(error);
		const Type magnitude = error < Type(0) ? -error : error;
		const Type nextSignal = signal + period * (derivative - powerGain * SquareRoot<Type>(magnitude) * sign);
		derivative -= period * signGain * sign;
		signal = nextSignal;
		return derivative;
	}


	// The bound L. A value that is not above zero, or NaN, is refused with invalidParameter, and an infinite or too large value with
	// outOfRange; the old values stay (R1).
	template<std::floating_point F>
	ResultStatus SetLipschitz(F bound) {
		if (!(bound > F(0))) {
			return ResultStatus::invalidParameter;
		}
		if (!Setters::ValueFits<Type>(bound)) {
			return ResultStatus::outOfRange;
		}
		lipschitz = static_cast<Type>(bound);
		powerGain = SquareRoot<Type>(lipschitz);
		signGain = LevantSignRatio<Type>() * lipschitz;
		return ResultStatus::ok;
	}
};


}
