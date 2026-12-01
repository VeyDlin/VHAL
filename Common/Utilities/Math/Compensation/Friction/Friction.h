#pragma once
#include <Utilities/Math/Compensation/Friction/Builder.h>
#include <Utilities/Math/Models/Friction.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>


namespace Compensation {


// The static friction compensation: the torque of the friction equation that a controller feeds forward to cancel the friction of a
// shaft. The equation and its smoothed sign are in Models/Friction.h, shared with the plant's rotor. The configuration is a captureless
// lambda that returns a FrictionBuilder (see Builder.h). The rules of the configuration are checked here, on the finished builder, so
// each message names this class.
//
// Compensate takes the speed in turns per second, the unit of the loop, and returns a torque in N m. The setters exist for the modules
// the configuration has: SetCoulomb, SetViscous and SetBand. A refused value returns ResultStatus and keeps the old value (R1).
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

	static_assert(hasCoulomb || hasViscous, "Friction: give Coulomb or Viscous");
	static_assert(!hasCoulomb || !(config.CoulombValue() < Real(0)), "Friction: Coulomb must not be negative");
	static_assert(!hasViscous || !(config.ViscousValue() < Real(0)), "Friction: Viscous must not be negative");
	static_assert(!hasBand || hasCoulomb, "Friction: Band needs Coulomb or Stribeck");
	static_assert(!hasBand || Real(0) < config.BandValue(), "Friction: Band must be positive");

	static constexpr Real radiansPerTurn = static_cast<Real>(6.283185307179586476925286766559);

	Real coulombTorque = config.CoulombValue();
	Real viscousCoefficient = config.ViscousValue();
	Real bandWidth = config.BandValue();


public:
	constexpr Friction() = default;


	// The friction torque to feed forward, N m, at a speed in turns per second.
	constexpr Real Compensate(Real speedTurns) const {
		const Real speed = speedTurns * radiansPerTurn;

		return Models::StaticTorque<Real>(viscousCoefficient, coulombTorque, speed, bandWidth);
	}


	// Sets the Coulomb torque, N m. A negative or NaN value is invalidParameter; a value above the number type's range is outOfRange.
	ResultStatus SetCoulomb(Real torque) requires hasCoulomb {
		const ResultStatus status = CheckMagnitude(torque);

		if (status == ResultStatus::ok) {
			coulombTorque = torque;
		}

		return status;
	}


	// Sets the viscous coefficient, N m s/rad. The refusals are those of SetCoulomb.
	ResultStatus SetViscous(Real coefficient) requires hasViscous {
		const ResultStatus status = CheckMagnitude(coefficient);

		if (status == ResultStatus::ok) {
			viscousCoefficient = coefficient;
		}

		return status;
	}


	// Sets the band half-width, rad/s. A zero or negative width is invalidParameter; a NaN is invalidParameter too.
	ResultStatus SetBand(Real width) requires hasBand {
		if (!(width > Real(0))) {
			return ResultStatus::invalidParameter;
		}

		if (width > static_cast<Real>(NumberRange<Real>::maxAbs)) {
			return ResultStatus::outOfRange;
		}

		bandWidth = width;

		return ResultStatus::ok;
	}


private:
	static constexpr ResultStatus CheckMagnitude(Real value) {
		if (!(value >= Real(0))) {
			return ResultStatus::invalidParameter;
		}

		if (value > static_cast<Real>(NumberRange<Real>::maxAbs)) {
			return ResultStatus::outOfRange;
		}

		return ResultStatus::ok;
	}
};


}
