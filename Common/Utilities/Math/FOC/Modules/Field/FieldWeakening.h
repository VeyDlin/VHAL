#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/FOC/MeasuredAngle.h>
#include <Utilities/Math/FOC/Modules/Option/Decoupling.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/IQMath/IQSqrt.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/SquareRoot.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstdint>
#include <limits>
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
// At zero speed the limit does not apply, and neither does the first tick after build, Reset or Start, which has no previous angle. A
// bound whose value leaves the range of the number type is left off and never saturated; the q bound and the d bound are checked on
// their own, so the other one still applies. The builder refuses a coefficient whose reciprocal is beyond the range (FieldWeakening's own
// check): the tick forms the products of the reciprocals as raw values. The centre is not limited: an IQ tick forms it wide, so a centre
// beyond the range leaves the d bound off.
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


// The centre of the id bound, -crossPsi / crossQd. An IQ keeps it as a wide value at the raw scale, since it can be beyond the range of the
// number type; the bound is then left off. A float holds the centre itself.
template<RealType T>
using FieldWeakeningCentre = std::conditional_t<IQType<T>, int64, T>;


// The constants of the limit, from the Decoupling coefficients: the reciprocals and the centre of the id bound.
template<RealType T>
struct FieldWeakeningConstants {
	T crossD = T(0);
	T crossQd = T(0);
	T invD = T(0);
	T invQd = T(0);
	FieldWeakeningCentre<T> centre{};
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


// The centre from the coefficient crossPsi and the reciprocal of crossQd, rounded once: the product of two raw values for an IQ.
template<RealType T>
constexpr FieldWeakeningCentre<T> FieldWeakeningCentreOf(T crossPsi, T inverseQd) {
	if constexpr (IQType<T>) {
		return -crossPsi.WideMultiply(inverseQd);
	} else {
		return -(crossPsi * inverseQd);
	}
}


// The constants of the limit from the Decoupling coefficients (crossD, crossQd, crossPsi).
template<RealType T>
constexpr FieldWeakeningConstants<T> MakeFieldWeakeningConstants(T crossD, T crossQd, T crossPsi) {
	FieldWeakeningConstants<T> constants;
	constants.crossD = crossD;
	constants.crossQd = crossQd;
	constants.invD = T(1) / crossD;
	constants.invQd = T(1) / crossQd;
	constants.centre = FieldWeakeningCentreOf<T>(crossPsi, constants.invQd);
	return constants;
}


// The IQ bounds of the tick, in integers, and no radius M = limit / |speed| is formed in int32. The speed is at most 1/2 turn (WrapTurns),
// so the raw speed is below 2^(Q - 1). The q bound is M / crossD = limit invD / |speed|, one quotient of a product of two raw values. The
// d bound is centre -+ R / crossQd with R = sqrt(M^2 - (crossD iq)^2) = sqrt(limit^2 - P^2) / |speed|, where P = |speed| crossD iq. The
// root is the digit-by-digit root of IQSqrt.h on the uint64 difference of the two squares, and the half width is root invQd / |speed|.
// Each quotient is taken only for a bound whose value can be in the range, and a bound whose value leaves the range is left off.
template<RealType T>
constexpr FieldWeakeningBounds<T> FieldWeakeningLimitIq(const FieldWeakeningConstants<T>& constants, T limit, T magnitudeSpeed, T iq) {
	FieldWeakeningBounds<T> bounds;
	const int64 limitRaw = static_cast<int64>(limit.raw);
	const int64 speedRaw = static_cast<int64>(magnitudeSpeed.raw);
	const int64 invD = static_cast<int64>(constants.invD.raw);
	const int64 invQd = static_cast<int64>(constants.invQd.raw);
	// A quotient is taken only when its value can be in the range: a numerator of 2^31 times the divisor or more is beyond it.
	constexpr int64 rangeLimit = int64(IQDetail::maxRaw) + 1;

	const int64 qNumerator = limitRaw * invD;
	if (qNumerator < rangeLimit * speedRaw) {
		const int64 iqRaw = (qNumerator + speedRaw / 2) / speedRaw;
		if (iqRaw <= static_cast<int64>(IQDetail::maxRaw)) {
			bounds.iqBound = true;
			bounds.iqLimit = T::FromRaw(static_cast<int32>(iqRaw));
		}
	}

	T clampedIq = iq;
	if (bounds.iqBound) {
		if (clampedIq > bounds.iqLimit) {
			clampedIq = bounds.iqLimit;
		}
		if (clampedIq < -bounds.iqLimit) {
			clampedIq = -bounds.iqLimit;
		}
	}
	// P = |speed| |crossD iq| at the scale Q. The speed is at most 1/2 turn (WrapTurns), so the product of the raw values is below 2^61.
	// A P at or above the limit leaves no radicand, and the d bound is then the centre alone.
	const int64 coupled = constants.crossD.WideMultiply(clampedIq);
	const int64 magnitudeCoupled = coupled < 0 ? -coupled : coupled;
	const int64 product = (magnitudeCoupled * speedRaw + (int64(1) << (T::q - 1))) >> T::q;
	int64 root = 0;
	if (product < limitRaw) {
		const uint64 radicand = static_cast<uint64>(limitRaw * limitRaw) - static_cast<uint64>(product * product);
		root = static_cast<int64>(IQDetail::RoundedSquareRoot(radicand));
	}
	// The half width root invQd / speed. It is formed only when it is below 2^31: a larger one leaves the range on one side of the centre.
	const int64 halfNumerator = root * invQd;
	if (halfNumerator >= rangeLimit * speedRaw) {
		return bounds;
	}
	const int64 halfWidth = (halfNumerator + speedRaw / 2) / speedRaw;
	const int64 centre = constants.centre;
	const int64 low = centre - halfWidth;
	const int64 high = centre + halfWidth;
	if (low < static_cast<int64>(IQDetail::minRaw) || high > static_cast<int64>(IQDetail::maxRaw)) {
		return bounds;
	}
	bounds.idBound = true;
	bounds.idLow = T::FromRaw(static_cast<int32>(low));
	bounds.idHigh = T::FromRaw(static_cast<int32>(high));
	return bounds;
}


// The float bounds of the tick. A value whose square or sum leaves the range (an infinity, or a NaN from one) leaves its bound off.
template<RealType T>
constexpr FieldWeakeningBounds<T> FieldWeakeningLimitReal(const FieldWeakeningConstants<T>& constants, T limit, T magnitudeSpeed, T iq) {
	FieldWeakeningBounds<T> bounds;
	constexpr T largest = std::numeric_limits<T>::max();
	const T radius = limit / magnitudeSpeed;
	const T iqLimit = radius * constants.invD;
	if (iqLimit <= largest) {
		bounds.iqBound = true;
		bounds.iqLimit = iqLimit;
	}
	if (!(radius <= largest)) {
		return bounds;
	}

	T clampedIq = iq;
	if (bounds.iqBound) {
		if (clampedIq > bounds.iqLimit) {
			clampedIq = bounds.iqLimit;
		}
		if (clampedIq < -bounds.iqLimit) {
			clampedIq = -bounds.iqLimit;
		}
	}
	const T coupledIq = constants.crossD * clampedIq;
	T radicand = (radius * radius) - (coupledIq * coupledIq);
	if (!(radicand <= largest)) {
		return bounds;
	}
	if (radicand < T(0)) {
		radicand = T(0);
	}
	const T halfWidth = SquareRoot(radicand) * constants.invQd;
	const T low = constants.centre - halfWidth;
	const T high = constants.centre + halfWidth;
	if (!(low >= -largest && high <= largest)) {
		return bounds;
	}
	bounds.idBound = true;
	bounds.idLow = low;
	bounds.idHigh = high;
	return bounds;
}


// The bounds of the tick for the limit (per unit), the electrical speed (turns per tick) and the q reference iq. A zero speed gives no
// bounds. The radius M = limit / |speed| is the one quotient of the tick. The two bounds are checked on their own: a bound whose
// value leaves the range of the number type is left off, and the other one still applies.
template<RealType T>
constexpr FieldWeakeningBounds<T> FieldWeakeningLimit(const FieldWeakeningConstants<T>& constants, T limit, T speed, T iq) {
	FieldWeakeningBounds<T> bounds;
	if (speed == T(0)) {
		return bounds;
	}
	T magnitudeSpeed = speed < T(0) ? -speed : speed;
	if constexpr (IQType<T>) {
		return FieldWeakeningLimitIq<T>(constants, limit, magnitudeSpeed, iq);
	} else {
		return FieldWeakeningLimitReal<T>(constants, limit, magnitudeSpeed, iq);
	}
}


// Clamps the q reference to the q bound of the tick. Returns true when it acted.
template<RealType T>
constexpr bool FieldWeakeningClampQ(const FieldWeakeningBounds<T>& bounds, T& iq) {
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
	return limited;
}


// Applies the bounds to the references of the tick: the q reference to +-iqLimit, then the d reference to [idLow, idHigh] (the bounds
// were formed with the clamped q). Returns true when a bound acted.
template<RealType T>
constexpr bool FieldWeakeningApply(const FieldWeakeningBounds<T>& bounds, T& id, T& iq) {
	bool limited = FieldWeakeningClampQ<T>(bounds, iq);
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
			// Each reciprocal is a stored value of T, so it must be in the range: the tick forms its products as raw values. The centre is
			// not checked, since the tick forms it wide and leaves a bound off that is beyond the range.
			double maxAbs = NumberRange<T>::maxAbs;
			double invD = 1.0 / RealValue(coupling.crossD);
			double invQd = 1.0 / RealValue(coupling.crossQd);
			Require<"FOC: FieldWeakening's coefficient is beyond the range of the number type">(invD <= maxAbs && invQd <= maxAbs);
		}
	}


	template<typename Chain, typename Bus>
	static constexpr void Init(const Chain& chain, Bus& bus) {
		using T = typename Chain::ValueType;
		const Decoupling::template Config<T>& coupling = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<FieldWeakening>(bus);
		// The reciprocals come from the Decoupling builder, so the start-up copies them and does not divide.
		data.constants.crossD = coupling.crossD;
		data.constants.crossQd = coupling.crossQd;
		data.constants.invD = coupling.inverseD;
		data.constants.invQd = coupling.inverseQd;
		data.constants.centre = FieldWeakeningCentreOf<T>(coupling.crossPsi, coupling.inverseQd);
		data.limit = InitialLimit<T, Chain>();
	}


	// The electrical speed of the tick, from the previous angle that CurrentLoop keeps for the decoupling, and the bounds of the tick.
	// The first tick after build, Reset or Start has no previous angle, so its speed is zero and no bound applies.
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain&, LoopState<typename Chain::ValueType>& state, Bus& bus) {
		using T = typename Chain::ValueType;
		Data<T, Chain>& data = LoopAccess::template DataOf<FieldWeakening>(bus);
		typename Chain::template Found<Tag::CurrentLoop>::template Data<T, Chain>& current =
			LoopAccess::template DataOf<typename Chain::template Found<Tag::CurrentLoop>>(bus);
		T speed = current.primed ? WrapTurns<T>(MeasuredAngle<Chain>(state, bus) - current.previous) : T(0);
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


	// A stopped or non-finite tick does not run the step, so its readout is cleared.
	template<typename Bus>
	static constexpr void Halt(Bus& bus) {
		using T = typename Bus::ValueType;
		Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<FieldWeakening>(bus);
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
	// The voltage limit per unit of the bus. A negative or NaN value is invalidParameter. A value that does not fit the number type, or
	// that is above the linear range of the modulator (1/2 for the sine PWM, 1/sqrt3 for the space vector), is outOfRange; either keeps
	// the previous limit. Zero is a valid limit (the d current is then held at the centre of the bound).
	template<typename F>
	requires PID::SetterValue<F, T>
	ResultStatus SetVoltageLimit(F perUnit) {
		Self& self = static_cast<Self&>(*this);
		typename Tag::FieldWeakening::template Data<T, typename Self::Config>& data =
			LoopAccess::template DataOf<Tag::FieldWeakening>(self);
		if (!(perUnit >= F(0))) {
			return ResultStatus::invalidParameter;
		}
		if (!PID::ValueFits<T>(perUnit)) {
			return ResultStatus::outOfRange;
		}
		const T candidate = PID::ToNumber<T>(perUnit);
		const T linear = Tag::FieldWeakening::template InitialLimit<T, typename Self::Config>();
		if (candidate > linear) {
			return ResultStatus::outOfRange;
		}
		data.limit = candidate;
		return ResultStatus::ok;
	}


	// True when a bound acted on the last tick (the q reference or the d reference was limited).
	bool VoltageLimited() const {
		const Self& self = static_cast<const Self&>(*this);
		return LoopAccess::template ConstDataOf<Tag::FieldWeakening>(self).limited;
	}
};


}
