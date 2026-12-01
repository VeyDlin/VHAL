#pragma once
#include <Utilities/Math/Compensation/Friction/Builder.h>
#include <Utilities/Math/Models/Friction.h>
#include <Utilities/Math/Setters.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>
#include <type_traits>


namespace Compensation {


// The friction compensation: the torque of the friction equation that a controller feeds forward to cancel the friction of a shaft.
// The static equation and its smoothed sign are in Models/Friction.h, shared with the plant's rotor. The configuration is a captureless
// lambda that returns a FrictionBuilder (see Builder.h). The rules of the configuration are checked here, on the finished builder, so
// each message names this class.
//
// The units are those of the loop and are not converted: Compensate takes the speed in turns per second and returns a torque in N m,
// the viscous coefficient is in N m per turn/s, and the band is in turns/s. The setters exist for the modules the configuration has:
// SetCoulomb, SetViscous, SetBand and SetStribeck. A refused value returns ResultStatus and keeps the old value. With a Stribeck
// curve, a Coulomb torque above the static torque is refused, and so is a static torque below the Coulomb torque.
//
// With the LuGre module the compensation is dynamic: the bristle is one state, stepped once per call of Compensate, which is one tick of
// the FixedRate. The static equation is then not used, and the Band is refused, since the LuGre model has no sign term to smooth.
//
// The state is per module: a module the configuration does not have holds no field (the state of each is an empty type that takes no
// bytes), so a Coulomb-only compensation holds only its Coulomb torque.
template<auto Make>
requires FrictionBuilderType<decltype(Make())>
class Friction {
public:
	using Real = typename decltype(Make())::Real;


private:
	static constexpr decltype(Make()) config = Make();
	static constexpr bool hasCoulomb = config.HasCoulomb();
	static constexpr bool hasViscous = config.HasViscous();
	static constexpr bool hasBand = config.HasBand();
	static constexpr bool hasStribeck = config.HasStribeck();
	static constexpr bool hasLuGre = config.HasLuGre();
	static constexpr bool hasRate = config.HasFixedRate();

	static_assert(hasCoulomb || hasViscous, "Friction: give Coulomb or Viscous");
	static_assert(!hasCoulomb || !(config.CoulombValue() < Real(0)), "Friction: Coulomb must not be negative");
	static_assert(!hasViscous || !(config.ViscousValue() < Real(0)), "Friction: Viscous must not be negative");
	static_assert(!hasBand || hasCoulomb, "Friction: Band needs Coulomb or Stribeck");
	static_assert(!hasBand || Real(0) < config.BandValue(), "Friction: Band must be positive");
	static_assert(!hasStribeck || hasCoulomb, "Friction: Stribeck needs Coulomb");
	static_assert(!hasStribeck || !(config.StaticValue() < config.CoulombValue()), "Friction: Stribeck Fs below Coulomb");
	static_assert(!hasStribeck || Real(0) < config.StribeckSpeedValue(), "Friction: Stribeck speed must be positive");
	static_assert(
		!hasStribeck || config.ExponentValue() == 1 || config.ExponentValue() == 2,
		"Friction: Stribeck exponent must be 1 or 2"
	);
	static_assert(!hasLuGre || (hasCoulomb && hasStribeck), "Friction: LuGre needs Coulomb and Stribeck");
	static_assert(!hasLuGre || Real(0) < config.CoulombValue(), "Friction: LuGre needs Coulomb above zero");
	static_assert(!hasLuGre || Real(0) < config.Sigma0Value(), "Friction: LuGre sigma0 must be positive");
	static_assert(!hasLuGre || !(config.Sigma1Value() < Real(0)), "Friction: LuGre sigma1 must not be negative");
	static_assert(!hasLuGre || !hasBand, "Friction: LuGre has no sign term: remove Band");
	static_assert(!hasLuGre || hasRate, "Friction: LuGre needs FixedRate");
	static_assert(!hasRate || hasLuGre, "Friction: FixedRate needs LuGre");
	static_assert(!hasRate || config.FixedRateValue() > 0, "Friction: FixedRate must be positive");

	// A module the configuration does not have takes an Absent type: each slot has its own type, so the empty members do not share an
	// address and take no bytes.
	template<int Slot>
	struct Absent {
	};

	struct CoulombState {
		Real torque = config.CoulombValue();
	};

	struct ViscousState {
		Real coefficient = config.ViscousValue();
	};

	struct BandState {
		Real width = config.BandValue();
	};

	struct StribeckState {
		Real staticTorque = config.StaticValue();
		Real stribeckSpeed = config.StribeckSpeedValue();
		int exponent = config.ExponentValue();
	};

	struct LuGreState {
		Real sigmaStiffness = config.Sigma0Value();
		Real sigmaDamping = config.Sigma1Value();
		Real tickSeconds = config.FixedRateValue() > 0 ? Real(1) / static_cast<Real>(config.FixedRateValue()) : Real(0);
		Real bristle = Real(0);
	};

	[[no_unique_address]] std::conditional_t<hasCoulomb, CoulombState, Absent<0>> coulombState{};
	[[no_unique_address]] std::conditional_t<hasViscous, ViscousState, Absent<1>> viscousState{};
	[[no_unique_address]] std::conditional_t<hasBand, BandState, Absent<2>> bandState{};
	[[no_unique_address]] std::conditional_t<hasStribeck, StribeckState, Absent<3>> stribeckState{};
	[[no_unique_address]] std::conditional_t<hasLuGre, LuGreState, Absent<4>> lugreState{};


public:
	constexpr Friction() = default;


	// The static friction torque to feed forward, N m, at a speed in turns per second.
	constexpr Real Compensate(Real speed) const requires(!hasLuGre) {
		if constexpr (hasStribeck) {
			return Models::StribeckTorque<Real>(
				Viscous(),
				Coulomb(),
				stribeckState.staticTorque,
				stribeckState.stribeckSpeed,
				stribeckState.exponent,
				speed,
				Band()
			);
		} else {
			return Models::StaticTorque<Real>(Viscous(), Coulomb(), speed, Band());
		}
	}


	// The LuGre friction torque to feed forward, N m, at a speed in turns per second. Each call steps the bristle one tick at the held speed
	// (the exact step of Models::LuGreBristleStep), then returns sigma0 z + sigma1 dz/dt + Fv v with dz/dt = v - a z.
	Real Compensate(Real speed) requires hasLuGre {
		const Real rate = Models::LuGreRate<Real>(
			lugreState.sigmaStiffness,
			Coulomb(),
			stribeckState.staticTorque,
			stribeckState.stribeckSpeed,
			stribeckState.exponent,
			speed
		);

		lugreState.bristle = Models::LuGreBristleStep<Real>(rate, speed, lugreState.bristle, lugreState.tickSeconds);

		const Real bristleRate = speed - rate * lugreState.bristle;

		return lugreState.sigmaStiffness * lugreState.bristle + lugreState.sigmaDamping * bristleRate + Viscous() * speed;
	}


	// Sets the bristle to zero, the state of rest from rest. A NaN speed sets the bristle to NaN, and the state keeps it until Reset. Only a
	// LuGre compensation has a bristle, so the method exists only with the LuGre module.
	void Reset() requires hasLuGre {
		lugreState.bristle = Real(0);
	}


	// Sets the static torque Fs of the Stribeck curve, N m. A negative or NaN value is invalidParameter, and so is a value below the
	// Coulomb torque; a value above the number type's range is outOfRange.
	template<typename F>
	requires Setters::SetterValue<F, Real>
	ResultStatus SetStribeck(F value) requires hasStribeck {
		const ResultStatus status = CheckMagnitude(value);

		if (status != ResultStatus::ok) {
			return status;
		}

		const Real torque = Setters::ToNumber<Real>(value);

		if (torque < Coulomb()) {
			return ResultStatus::invalidParameter;
		}

		stribeckState.staticTorque = torque;
		return ResultStatus::ok;
	}


	// Sets the Coulomb torque, N m. A negative or NaN value is invalidParameter; a value above the number type's range is outOfRange.
	// With a Stribeck curve the value must not be above the static torque, and with LuGre it must be above zero.
	template<typename F>
	requires Setters::SetterValue<F, Real>
	ResultStatus SetCoulomb(F value) requires hasCoulomb {
		const ResultStatus status = CheckMagnitude(value);

		if (status != ResultStatus::ok) {
			return status;
		}

		const Real torque = Setters::ToNumber<Real>(value);

		if constexpr (hasStribeck) {
			if (torque > stribeckState.staticTorque) {
				return ResultStatus::invalidParameter;
			}
		}

		if constexpr (hasLuGre) {
			if (!(torque > Real(0))) {
				return ResultStatus::invalidParameter;
			}
		}

		coulombState.torque = torque;
		return ResultStatus::ok;
	}


	// Sets the viscous coefficient, N m per turn/s. A negative or NaN value is invalidParameter, and a value above the range of the number
	// type is outOfRange. The Stribeck and LuGre rules of SetCoulomb do not apply to it.
	template<typename F>
	requires Setters::SetterValue<F, Real>
	ResultStatus SetViscous(F value) requires hasViscous {
		const ResultStatus status = CheckMagnitude(value);

		if (status == ResultStatus::ok) {
			viscousState.coefficient = Setters::ToNumber<Real>(value);
		}

		return status;
	}


	// Sets the band half-width, turns/s. A zero or negative width is invalidParameter; a NaN is invalidParameter too.
	template<typename F>
	requires Setters::SetterValue<F, Real>
	ResultStatus SetBand(F value) requires hasBand {
		if (!(value > F(0))) {
			return ResultStatus::invalidParameter;
		}

		if (!Setters::ValueFits<Real>(value)) {
			return ResultStatus::outOfRange;
		}

		// The positive test is repeated on the converted value: a positive value that the number type rounds to zero is a zero width.
		const Real width = Setters::ToNumber<Real>(value);

		if (!(Real(0) < width)) {
			return ResultStatus::invalidParameter;
		}

		bandState.width = width;

		return ResultStatus::ok;
	}


private:
	// The configured module's value, or zero when the configuration does not have the module: a zero viscous term, a zero Coulomb torque
	// and a zero band (the plain sign) leave the equation as the configuration means it.
	constexpr Real Coulomb() const {
		if constexpr (hasCoulomb) {
			return coulombState.torque;
		} else {
			return Real(0);
		}
	}


	constexpr Real Viscous() const {
		if constexpr (hasViscous) {
			return viscousState.coefficient;
		} else {
			return Real(0);
		}
	}


	constexpr Real Band() const {
		if constexpr (hasBand) {
			return bandState.width;
		} else {
			return Real(0);
		}
	}


	template<typename F>
	static constexpr ResultStatus CheckMagnitude(F value) {
		if (!(value >= F(0))) {
			return ResultStatus::invalidParameter;
		}

		if (!Setters::ValueFits<Real>(value)) {
			return ResultStatus::outOfRange;
		}

		return ResultStatus::ok;
	}
};


}
