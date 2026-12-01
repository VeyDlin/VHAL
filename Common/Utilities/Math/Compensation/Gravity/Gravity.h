#pragma once
#include <Utilities/Math/Compensation/Gravity/Builder.h>
#include <Utilities/Math/Models/Constants.h>
#include <Utilities/Math/Setters.h>
#include <Utilities/Math/Trig.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <concepts>
#include <numbers>
#include <type_traits>


namespace Compensation {


// The gravity compensation of one link: the torque that gravity applies about the joint, which a controller feeds forward to hold
// the link. The derivation, from first principles: a point mass m at the distance l from the joint is pulled down by its weight m g.
// With the angle theta of the link measured from the horizontal, phi = 2 pi theta, the horizontal distance of the mass from the joint
// is l cos(phi), so the moment of the weight about the joint is
//
//   tau_g(theta) = m g l cos(2 pi theta)
//
// the torque in N m, with m in kg, l in m, g = 9.80665 m/s^2 (the standard acceleration due to gravity: the 3rd CGPM (1901),
// declaration 2, item 3, 980.665 cm/s^2). The angle is in turns, the unit of the loop, and the cosine is that of
// Trig.h at 2 pi times the turns. An offset, when configured, is a constant torque added to tau_g.
//
// The configuration is a captureless lambda that returns a GravityBuilder (see Builder.h). The rules of the configuration are checked
// here, on the finished builder, so each message names this class.
template<auto Make>
requires GravityBuilderType<decltype(Make())>
class Gravity {
public:
	using Real = typename decltype(Make())::Real;


private:
	static constexpr decltype(Make()) config = Make();
	static constexpr bool hasLink = config.HasLink();
	static constexpr bool hasOffset = config.HasOffset();

	static_assert(hasLink, "Gravity: give a Link");
	static_assert(Real(0) < config.MassValue(), "Gravity: the link mass must be positive");
	static_assert(Real(0) < config.LengthValue(), "Gravity: the link length must be positive");

	static constexpr Real standardGravity = Models::StandardGravity<Real>();
	static constexpr Real radiansPerTurn = Real(2) * std::numbers::pi_v<Real>;
	static constexpr Real moment = config.MassValue() * standardGravity * config.LengthValue();
	static constexpr Real offset = hasOffset ? config.OffsetValue() : static_cast<Real>(0);

	struct Empty {
	};

	struct OffsetState {
		Real torque = offset;
	};

	[[no_unique_address]] std::conditional_t<hasOffset, OffsetState, Empty> offsetState{};


public:
	constexpr Gravity() = default;


	// The torque to feed forward, N m, at an angle in turns from the horizontal.
	Real Torque(Real angleTurns) const {
		const Real torque = moment * Cos<Real>(angleTurns * radiansPerTurn);

		if constexpr (hasOffset) {
			return torque + offsetState.torque;
		}
		else {
			return torque;
		}
	}


	// Sets the offset torque, N m, at run time. A NaN is invalidParameter; a value that does not fit the number type, an infinite one
	// included, is outOfRange. The old offset stays on a refusal.
	template<typename F>
	requires(hasOffset && Setters::SetterValue<F, Real>)
	ResultStatus SetOffset(F torque) {
		if (std::isnan(torque)) {
			return ResultStatus::invalidParameter;
		}

		if (!Setters::ValueFits<Real>(torque)) {
			return ResultStatus::outOfRange;
		}

		offsetState.torque = Setters::ToNumber<Real>(torque);
		return ResultStatus::ok;
	}
};


}
