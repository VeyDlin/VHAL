#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Math/Setters.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>
#include <cstddef>


// A second-order phase-locked loop: the angle and the speed of a measured angle, in turns and turns per second. The loop is the
// normalized second-order loop: with the error e = theta_measured - theta_hat (wrapped to the half turn), the estimates follow
//
//     theta_hat' = omega_hat + 2 zeta wn e
//     omega_hat' = wn^2 e + a_ff
//
// where wn = 2 pi fn is the natural frequency in rad/s, zeta the damping, and a_ff the acceleration feedforward (a module of the
// builder, zero otherwise). The error transfer of the loop without feedforward is s^2 / (s^2 + 2 zeta wn s + wn^2), so a ramp in
// angle with constant acceleration a leaves the steady error a / wn^2 (Best, Phase-Locked Loops: Design, Simulation, and
// Applications, 7th ed., McGraw-Hill, 2016, ch. 2, the second-order loop; Gardner, Phaselock Techniques, 3rd ed., Wiley, 2005,
// ch. 4, the damping and the natural frequency).
//
// The discrete form is the explicit Euler step with the sampling period Ts = 1 / rate, taken with the speed before the update:
//
//     e_k        = wrap(z_k - theta_k)
//     theta_k+1  = theta_k + Ts (omega_k + 2 zeta wn e_k)
//     omega_k+1  = omega_k + Ts (wn^2 e_k + a_ff)
//
// The error recurrence has the characteristic polynomial lambda^2 + a1 lambda + a0 with a0 = 1 - 2 zeta c + c^2 and a1 = -(2 - 2 zeta
// c), where c = wn Ts. The Jury conditions give stability for every zeta at c below 2 zeta, and the builder refuses a loop outside
// them. For a ramp the Euler step keeps the steady error exactly a / wn^2: the speed grows by a Ts per tick only when wn^2 e = a.
//
// The angle is unwrapped: it counts the whole turns, so the measured angle and the estimate can differ by any number of turns. The
// error is the short way round the cycle: every whole turn is removed (WrapHalfTurn), not one turn as Turns::WrapTurns does.
//
// The builder is a chain of module calls. Bandwidth(hz, zeta) and FixedRate(hz) are required; Feedforward() adds the acceleration
// input, and Controller<Make> has its setter for the input only then. Every message starts with "PLL: ".
namespace Estimation {


// The Jury conditions of the error recurrence: with c = wn Ts (the natural frequency in rad/s times the sampling period) and the
// damping zeta, the loop is stable when the poles of lambda^2 + a1 lambda + a0 lie inside the unit circle.
template<std::floating_point T>
constexpr bool PllLoopStable(T c, T zeta) {
	const T a0 = T(1) - T(2) * zeta * c + c * c;
	T a1 = T(2) - T(2) * zeta * c;
	if (a1 < T(0)) {
		a1 = -a1;
	}
	return a0 < T(1) && a0 > T(-1) && a1 < T(1) + a0;
}


// The natural frequency in rad/s of a frequency in hertz, in the number type.
template<std::floating_point T>
constexpr T PllAngularRate(T hertz) {
	return T(6.283185307179586476925286766559) * hertz;
}


// The difference of two angles in turns, reduced to the half turn [-1/2, 1/2]: every whole turn is removed. The whole turns are the
// truncation of the difference shifted by a half turn towards its sign, taken to 32 bits: the difference must be below 2^30 turns in
// magnitude, which an encoder difference always is. A 32-bit conversion is the cheap one on a Cortex-M0+.
template<std::floating_point T>
constexpr T WrapHalfTurn(T difference) {
	const T shifted = difference + (difference < T(0) ? T(-0.5) : T(0.5));
	const T wholeTurns = static_cast<T>(static_cast<int32>(shifted));
	return difference - wholeTurns;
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
		Require<"PLL: the damping must be zero or more">(damping >= T(0));
		Require<"PLL: FixedRate(hz) is required, with a rate above zero">(hertz > 0);
		Require<"PLL: the loop is unstable at this bandwidth and rate: lower the natural frequency or raise the rate">(
			PllLoopStable(PllAngularRate(naturalHertz) / static_cast<T>(hertz), damping));
	}
};


namespace PllDetail {


// The builder's rules, evaluated at the point of the controller's definition.
template<typename Config>
constexpr Config Checked(Config value) {
	value.Check();
	return value;
}


// The input of a PLL with the feedforward module: a value, and no field at all without it.
template<typename Type, bool On>
struct Feedforward {
	Type value = Type(0);
};


template<typename Type>
struct Feedforward<Type, false> {
};


}


// A PLL whose configuration is the builder returned by Make: Pll<+[] { return PllBuilder<float>().Bandwidth(50.0f, 0.707f)
// .FixedRate(10000); }>. Update takes the measured angle in turns once per tick.
template<auto (*Make)()>
class Pll {
	using Config = decltype(Make());
	using Type = typename Config::Type;

	static constexpr bool feedforward = Config::feedforward;
	static constexpr Config config = PllDetail::Checked(Make());
	static constexpr Type period = Type(1) / static_cast<Type>(config.hertz);
	static constexpr Type initialRate = PllAngularRate(config.naturalHertz);

	Type angle = Type(0);
	Type speed = Type(0);
	Type error = Type(0);
	Type naturalRate = initialRate;
	Type damping = config.damping;
	Type twoDampingRate = Type(2) * config.damping * initialRate;
	Type rateSquared = initialRate * initialRate;

	[[no_unique_address]] PllDetail::Feedforward<Type, feedforward> input;


public:
	// The estimated angle in turns, unwrapped, and the estimated speed in turns per second, both for the next tick.
	Type Angle() const {
		return angle;
	}


	Type Speed() const {
		return speed;
	}


	// The error of the last tick, wrapped to the half turn.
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


	// Sets the estimated angle and speed, and clears the error.
	void Reset(Type theta, Type omega) {
		angle = theta;
		speed = omega;
		error = Type(0);
	}


	// One tick: the measured angle in turns.
	void Update(Type measured) {
		error = WrapHalfTurn(measured - angle);
		Type previousSpeed = speed;
		Type acceleration = Type(0);
		if constexpr (feedforward) {
			acceleration = input.value;
		}
		angle += period * (previousSpeed + twoDampingRate * error);
		speed += period * (rateSquared * error + acceleration);
	}


	// The natural frequency in hertz and the damping. A loop the rate cannot follow is refused with invalidParameter, and the old
	// values stay. A natural frequency of zero or less, or a negative damping, is refused the same way.
	template<std::floating_point F>
	ResultStatus SetBandwidth(F naturalFrequency, F zeta) {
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
