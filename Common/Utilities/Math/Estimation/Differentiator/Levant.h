#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Math/MathUtilities.h>
#include <Utilities/Math/Setters.h>
#include <Utilities/Math/SquareRoot.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <concepts>


// Levant's robust exact differentiator, of the first and the second order. The signal f has its (n+1)th derivative bounded by L: the
// second derivative for order one, the third for order two. The block estimates f (the signal) and the derivatives from f alone. With
// the error e = z0 - f, the continuous forms are:
//
// Order one (Levant 1998, eqs. 3 and 4, with the printed gains alpha = 1.1 L and lambda = L^(1/2); Levant 2003, P1 eq. (14), with
// lambda0 = L^(1/2) on the power term):
//
//     z0' = z1 - lambda0 |e|^(1/2) sign(e)
//     z1' = -lambda1 sign(e),     lambda0 = L^(1/2),  lambda1 = 1.1 L
//
// Order two (Levant 2003, P1 section 7, printed p. 933, scaled by L with P1 Proposition 4, printed p. 932):
//
//     z0' = v0 = z1 - 3 L^(1/3) |e|^(2/3) sign(e)
//     z1' = v1 = z2 - 1.5 L^(1/2) |z1 - v0|^(1/2) sign(z1 - v0)
//     z2' = -1.1 L sign(z2 - v1)
//
// The discrete form is the explicit Euler step of these equations at the sampling period Ts = 1 / rate, with one more term at the
// second order. The homogeneous discrete differentiator (Barbot, Levant, Livne, Lunz 2020, P2 eqs. 16 and 17) adds the Taylor term
// H of its eq. (17): at order two, H is z2 Ts^2 / 2 for the signal and nothing for the derivatives, so z0 gains z2 Ts^2 / 2 per tick.
// At order one H is empty, so the Euler step is that form. The optional correction of its eq. (21) is not used.
//
// The accuracy is P1 Theorem 7: the estimate of f^(i) has the error Ts^(n+1-i), so the signal has Ts^(n+1) and the i-th derivative
// Ts^(n+1-i). The noise accuracy is eps^((n+1-i)/(n+1)) (P1 Theorem 6); the order-one derivative, eps^(1/2) (Levant 1998, Theorem 2).
// The constants of these theorems are not given in the sources, so the tests check the exponents, not the bounds.
//
// The gains are fixed by the bound L, and the builder checks that the bound is above zero. The condition of the 1998 paper, alpha > C
// and the sufficient inequality lambda^2 >= 4 C (alpha + C) / (alpha - C), is not enforced by the builder: the paper calls it a crude
// estimate, and its own printed choice (alpha = 1.1 C, lambda = C^(1/2)) does not meet it. The printed pair is the one used, with the
// convergence function Phi = 0.988 < 1 that Theorem 1 of the paper requires. The order-two gains are the source's and are not checked
// against a convergence condition.
//
// The order-two powers are a cube root and a square root. The cube root is std::cbrt, which links from libm; on Cortex-M4 at -Os it
// costs about 180 bytes of text and no data or bss.
//
// The builder is a chain of module calls. One of Order1(bound) and Order2(bound), and FixedRate(hz), are required. Every message starts
// with "Levant: ".
namespace Estimation {


// The ratio of the sign gain to the bound in the 1998 paper: alpha = 1.1 C, and the sign gain of the second order is 1.1 L too.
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


	// The second order, with the bound L on the third derivative of the signal, in units of the signal per cube second.
	constexpr LevantBuilder<T> Order2(T bound) const {
		return LevantBuilder<T>{ bound, hertz, 2 };
	}


	// The rate of the estimator in hertz; the sampling period is its inverse.
	constexpr LevantBuilder<T> FixedRate(uint32 rate) const {
		return LevantBuilder<T>{ lipschitz, rate, order };
	}


	// The rules between the modules, checked on the finished builder.
	constexpr void Check() const {
		Require<"Levant: Order1(bound) or Order2(bound) is required, with a bound above zero">((order == 1 || order == 2) && lipschitz > T(0));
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


// The cube root of a non-negative value, for the powers of the second order.
template<std::floating_point T>
T CubeRoot(T value) {
	return std::cbrt(value);
}


// The state of the second order: the gain of its middle power term and the estimate of the second derivative. The first order has
// neither, so its differentiator has no such field and no code for it.
template<std::floating_point T, bool HasSecond>
struct Curvature {
	T middleGain;
	T second = T(0);


	explicit constexpr Curvature(T bound) : middleGain(T(1.5) * SquareRoot<T>(bound)) {
	}
};


template<std::floating_point T>
struct Curvature<T, false> {
	explicit constexpr Curvature(T) {
	}
};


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
	Type powerGain = config.order == 1
		? SquareRoot<Type>(config.lipschitz)
		: Type(3) * LevantDetail::CubeRoot<Type>(config.lipschitz);
	Type signGain = LevantSignRatio<Type>() * config.lipschitz;
	Type signal = Type(0);
	Type derivative = Type(0);
	[[no_unique_address]] LevantDetail::Curvature<Type, config.order == 2> curvature{ config.lipschitz };


public:
	// The estimate of the signal and of its derivative, for the next tick.
	Type Signal() const {
		return signal;
	}


	Type Derivative() const {
		return derivative;
	}


	// The estimate of the second derivative. It is zero at the first order, where the block does not use it.
	Type Second() const {
		if constexpr (config.order == 1) {
			return Type(0);
		} else {
			return curvature.second;
		}
	}


	// The bound L on the derivative of the highest order, as it is now.
	Type Lipschitz() const {
		return lipschitz;
	}


	// Sets the signal, the derivative and the second derivative estimates. The derivatives are zero unless the caller knows them.
	void Reset(Type value, Type rate, [[maybe_unused]] Type second = Type(0)) {
		signal = value;
		derivative = rate;
		if constexpr (config.order == 2) {
			curvature.second = second;
		}
	}


	// One tick: the signal sample. The estimates are taken before the step, then all of them step by Euler. Returns the derivative
	// estimate for the next tick.
	Type Update(Type sample) {
		if constexpr (config.order == 1) {
			const Type error = signal - sample;
			const Type sign = MathUtilities::Sign(error);
			const Type magnitude = error < Type(0) ? -error : error;
			const Type nextSignal = signal + period * (derivative - powerGain * SquareRoot<Type>(magnitude) * sign);
			derivative -= period * signGain * sign;
			signal = nextSignal;
		} else {
			const Type error = signal - sample;
			const Type sign = MathUtilities::Sign(error);
			const Type magnitude = error < Type(0) ? -error : error;
			const Type root = LevantDetail::CubeRoot<Type>(magnitude);
			const Type signalRate = derivative - powerGain * root * root * sign;
			const Type rateError = derivative - signalRate;
			const Type rateSign = MathUtilities::Sign(rateError);
			const Type rateMagnitude = rateError < Type(0) ? -rateError : rateError;
			const Type second = curvature.second;
			const Type derivativeRate = second - curvature.middleGain * SquareRoot<Type>(rateMagnitude) * rateSign;
			const Type curvatureSign = MathUtilities::Sign(second - derivativeRate);
			const Type nextSignal = signal + period * signalRate + Type(0.5) * period * period * second;
			derivative += period * derivativeRate;
			curvature.second = second - period * signGain * curvatureSign;
			signal = nextSignal;
		}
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
		SetGains();
		return ResultStatus::ok;
	}


private:
	// The gains of the bound L: the order one has the square root and the sign gain; the order two has the cube root, the square root
	// and the sign gain.
	void SetGains() {
		if constexpr (config.order == 1) {
			powerGain = SquareRoot<Type>(lipschitz);
		} else {
			powerGain = Type(3) * LevantDetail::CubeRoot<Type>(lipschitz);
			curvature.middleGain = Type(1.5) * SquareRoot<Type>(lipschitz);
		}
		signGain = LevantSignRatio<Type>() * lipschitz;
	}
};


}
