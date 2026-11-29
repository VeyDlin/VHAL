#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/FOC/Modules/Option/Decoupling.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/SquareRoot.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstdint>
#include <numbers>
#include <type_traits>


// Field weakening: the d-axis current reference is limited so that the stationary voltage stays inside the voltage limit at the
// electrical speed of the tick. With no resistance, the voltage vector is (Ld id + psi, Lq iq) times w, and its magnitude is at most
// the limit L (per unit of the bus):
//   w^2 ((Ld id + psi)^2 + (Lq iq)^2) <= (L Vbus)^2,   that is,   (Ld id + psi)^2 + (Lq iq)^2 <= (L Vbus / w)^2.
// The Decoupling option holds the coefficients of the same motor per unit of the bus and per turn of a tick (crossQd = 2 pi fs Ld /
// Vbus, crossPsi = 2 pi fs psi / Vbus, crossD = 2 pi fs Lq / Vbus), so with the electrical speed s of the tick (turns) the limit is
//   (crossQd id + crossPsi)^2 + (crossD iq)^2 <= M^2,   M = L / |s|.
// The constants and the speed come from the Decoupling option (the loop reads the speed from the previous angle it keeps for the
// decoupling); the voltage limit is this module's own run-time value. FieldWeakening needs Decoupling and CurrentLoop.
//
// The tick (FieldWeakeningLimit) computes the bounds: the q reference is limited to +-M / crossD, which keeps the radicand of the id
// bound non-negative (so there is no NaN when the id bound would be imaginary), and the d reference is limited to
//   id in [centre - R / crossQd, centre + R / crossQd],   centre = -crossPsi / crossQd,   R = sqrt(M^2 - (crossD iq)^2).
// The limited references are used for this tick only (CurrentLoop applies FieldWeakeningApply to its own copies): the references the
// caller set, or the speed loop wrote, are not changed. VoltageLimited() reports whether the limit acted on the last tick.
//
// At zero speed the limit does not apply. A bound that leaves the range of the number type (M or M^2 does not fit) is not binding: it is
// skipped, and never saturated. The builder refuses a coefficient whose reciprocal, or whose centre plus the largest half width, is
// beyond the range (FieldWeakening's own check), so the products of the tick fit.
namespace FOC {


namespace Tag {


struct CurrentLoop;
struct FieldWeakening;
struct SpaceVector;


}


template<typename Self>
struct FieldWeakeningApi;


template<typename Self, typename T>
struct FieldWeakeningRuntime;


// The constants of the limit, from the Decoupling coefficients: the reciprocals and the centre of the id bound.
template<RealType T>
struct FieldWeakeningConstants {
	T crossD = T(0);
	T crossQd = T(0);
	T invD = T(0);
	T invQd = T(0);
	T centre = T(0);
};


// The bounds of one tick: the q limit iqLimit (when iqBound), and the d range [idLow, idHigh] (when idBound).
template<RealType T>
struct FieldWeakeningBounds {
	T iqLimit = T(0);
	T idLow = T(0);
	T idHigh = T(0);
	bool iqBound = false;
	bool idBound = false;
};


// The constants of the limit from the Decoupling coefficients (crossD, crossQd, crossPsi).
template<RealType T>
constexpr FieldWeakeningConstants<T> MakeFieldWeakeningConstants(T crossD, T crossQd, T crossPsi) {
	FieldWeakeningConstants<T> constants;
	constants.crossD = crossD;
	constants.crossQd = crossQd;
	constants.invD = T(1) / crossD;
	constants.invQd = T(1) / crossQd;
	constants.centre = -RealProduct<T>(crossPsi, constants.invQd);
	return constants;
}


// The bounds of the tick for the limit (per unit), the electrical speed (turns per tick) and the q reference iq. A zero speed gives no
// bounds. The radius M = limit / |speed| is formed with a wide division for an IQ, and a radius whose square is beyond the range does
// not bind (the bound is left off, not saturated).
template<RealType T>
constexpr FieldWeakeningBounds<T> FieldWeakeningLimit(const FieldWeakeningConstants<T>& constants, T limit, T speed, T iq) {
	FieldWeakeningBounds<T> bounds;
	if (speed == T(0)) {
		return bounds;
	}
	T magnitudeSpeed = speed < T(0) ? -speed : speed;
	T radius = T(0);
	if constexpr (IQType<T>) {
		int64 raw = T::WideDivide(static_cast<int64>(limit.raw), magnitudeSpeed);
		if (raw > static_cast<int64>(INT32_MAX)) {
			return bounds;
		}
		radius = T::FromRaw(static_cast<int32>(raw));
	} else {
		radius = limit / magnitudeSpeed;
	}
	double radiusValue = RealValue(radius);
	if (!(radiusValue * radiusValue <= NumberRange<T>::maxAbs)) {
		return bounds;
	}

	T iqLimit = RealProduct<T>(radius, constants.invD);
	bounds.iqBound = true;
	bounds.iqLimit = iqLimit;
	T clampedIq = iq;
	if (clampedIq > iqLimit) {
		clampedIq = iqLimit;
	}
	if (clampedIq < -iqLimit) {
		clampedIq = -iqLimit;
	}

	T coupledIq = RealProduct<T>(constants.crossD, clampedIq);
	T radicand = T(0);
	if constexpr (IQType<T>) {
		radicand = T::FromWide(radius.WideMultiply(radius) - coupledIq.WideMultiply(coupledIq));
	} else {
		radicand = (radius * radius) - (coupledIq * coupledIq);
	}
	if (radicand < T(0)) {
		radicand = T(0);
	}
	T root = T(0);
	if constexpr (IQType<T>) {
		root = sqrt(radicand);
	} else {
		root = SquareRoot(radicand);
	}
	T halfWidth = RealProduct<T>(root, constants.invQd);
	bounds.idBound = true;
	bounds.idLow = constants.centre - halfWidth;
	bounds.idHigh = constants.centre + halfWidth;
	return bounds;
}


// Applies the bounds to the references of the tick: the q reference to +-iqLimit, then the d reference to [idLow, idHigh] (the bounds
// were formed with the clamped q). Returns true when a bound acted.
template<RealType T>
constexpr bool FieldWeakeningApply(const FieldWeakeningBounds<T>& bounds, T& id, T& iq) {
	bool limited = false;
	if (bounds.iqBound) {
		if (iq > bounds.iqLimit) {
			iq = bounds.iqLimit;
			limited = true;
		}
		if (iq < -bounds.iqLimit) {
			iq = -bounds.iqLimit;
			limited = true;
		}
	}
	if (bounds.idBound) {
		if (id > bounds.idHigh) {
			id = bounds.idHigh;
			limited = true;
		}
		if (id < bounds.idLow) {
			id = bounds.idLow;
			limited = true;
		}
	}
	return limited;
}


namespace Tag {


struct FieldWeakening : ModuleTag<Role::loops, FieldWeakening> {
	// The run-time values: the voltage limit (per unit of the bus, its initial value is the linear limit of the modulator), the constants,
	// the bounds of the tick and whether a bound acted on the last tick.
	template<RealType T, typename Chain>
	struct Data {
		T limit = T(0);
		FieldWeakeningConstants<T> constants;
		FieldWeakeningBounds<T> bounds;
		bool limited = false;
	};


	template<typename Self>
	using Builder = FieldWeakeningApi<Self>;


	template<typename Self, typename T>
	using Runtime = FieldWeakeningRuntime<Self, T>;


	template<typename Chain>
	static constexpr void Validate(const Chain& chain) {
		Require<"FOC: FieldWeakening needs CurrentLoop">(Chain::template Has<CurrentLoop>);
		Require<"FOC: FieldWeakening needs Decoupling">(Chain::template Has<Decoupling>);
		if constexpr (Chain::template Has<Decoupling>) {
			using T = typename Chain::ValueType;
			const Decoupling::template Config<T>& coupling = chain;
			FieldWeakeningConstants<T> constants = MakeFieldWeakeningConstants<T>(coupling.crossD, coupling.crossQd, coupling.crossPsi);
			double maxAbs = NumberRange<T>::maxAbs;
			double invD = RealValue(constants.invD);
			double invQd = RealValue(constants.invQd);
			double centre = RealValue(constants.centre);
			double magnitudeCentre = centre < 0.0 ? -centre : centre;
			// The reciprocals and the half width (at most sqrt(maxAbs) / invQd) fit, and so does the sum with the centre.
			bool fits = invD * invD <= maxAbs && invQd * invQd <= maxAbs && magnitudeCentre <= maxAbs
				&& invQd * invQd * maxAbs <= (maxAbs - magnitudeCentre) * (maxAbs - magnitudeCentre);
			Require<"FOC: FieldWeakening's coefficient is beyond the range of the number type">(fits);
		}
	}


	template<typename Chain, typename Bus>
	static constexpr void Init(const Chain& chain, Bus& bus) {
		using T = typename Chain::ValueType;
		const Decoupling::template Config<T>& coupling = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<FieldWeakening>(bus);
		data.constants = MakeFieldWeakeningConstants<T>(coupling.crossD, coupling.crossQd, coupling.crossPsi);
		data.limit = InitialLimit<T, Chain>();
	}


	// The electrical speed of the tick, from the previous angle that CurrentLoop keeps for the decoupling, and the bounds of the tick.
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain&, LoopState<typename Chain::ValueType>& state, Bus& bus) {
		using T = typename Chain::ValueType;
		Data<T, Chain>& data = LoopAccess::template DataOf<FieldWeakening>(bus);
		typename Chain::template Found<Tag::CurrentLoop>::template Data<T, Chain>& current =
			LoopAccess::template DataOf<typename Chain::template Found<Tag::CurrentLoop>>(bus);
		T speed = WrapTurns<T>(state.theta - current.previous);
		data.limited = false;
		data.bounds = FieldWeakeningLimit<T>(data.constants, data.limit, speed, current.iqReference);
	}


	template<typename Bus>
	static constexpr void Reset(Bus& bus) {
		using T = typename Bus::ValueType;
		Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<FieldWeakening>(bus);
		data.limit = InitialLimit<T, typename Bus::Config>();
		data.bounds = FieldWeakeningBounds<T>();
		data.limited = false;
	}


	// The linear limit of the modulator: 1/sqrt3 for the space vector, 1/2 for the sine PWM.
	template<RealType T, typename Chain>
	static constexpr T InitialLimit() {
		if constexpr (Chain::template Has<SpaceVector>) {
			return RoundOnce<T>(std::numbers::inv_sqrt3);
		} else {
			return RoundOnce<T>(0.5);
		}
	}
};


}


// The builder method of the field weakening. Its constants come from the Decoupling option of the loop.
template<typename Self>
struct FieldWeakeningApi {
	constexpr auto FieldWeakening() const {
		using T = typename Self::ValueType;
		const Self& self = static_cast<const Self&>(*this);
		if constexpr (Self::template Has<Tag::FieldWeakening>) {
			Require<"FOC: FieldWeakening is given twice">(false);
			return self;
		} else {
			return self.template Add<Tag::FieldWeakening>(typename Tag::FieldWeakening::template Config<T>{});
		}
	}
};


// The run-time methods: the voltage limit, and the readout of the last tick.
template<typename Self, typename T>
struct FieldWeakeningRuntime {
	// The voltage limit per unit of the bus. A negative or NaN value is invalidParameter, and one that does not fit the number type is
	// outOfRange; either keeps the previous limit. Zero is a valid limit (the d current is then held at the centre of the bound).
	template<typename F>
	requires PID::SetterValue<F, T>
	ResultStatus SetVoltageLimit(F perUnit) {
		Self& self = static_cast<Self&>(*this);
		typename Tag::FieldWeakening::template Data<T, typename Self::Config>& data =
			LoopAccess::template DataOf<Tag::FieldWeakening>(self);
		double value = RealValue<F>(perUnit);
		if (!(value >= 0.0)) {
			return ResultStatus::invalidParameter;
		}
		if (!PID::ValueFits<T>(perUnit)) {
			return ResultStatus::outOfRange;
		}
		data.limit = PID::ToNumber<T>(perUnit);
		return ResultStatus::ok;
	}


	// True when a bound acted on the last tick (the q reference or the d reference was limited).
	bool VoltageLimited() const {
		const Self& self = static_cast<const Self&>(*this);
		return LoopAccess::template ConstDataOf<Tag::FieldWeakening>(self).limited;
	}
};


}
