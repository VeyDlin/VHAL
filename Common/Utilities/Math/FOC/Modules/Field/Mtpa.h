#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/FOC/Modules/Field/FieldWeakening.h>
#include <Utilities/Math/FOC/Modules/Option/Decoupling.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/IQMath/IQSqrt.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Math/SquareRoot.h>
#include <cstdint>
#include <limits>
#include <type_traits>


// Maximum torque per ampere (Mtpa) of an interior machine: the d-axis current reference that gives the least current for the torque
// of the q-axis reference, applied before the current PI of CurrentLoop, each tick. The stationary torque of the dq model is
//   T = 1.5 p (psi iq + (Ld - Lq) id iq)
// (Krause, Wasynczuk, Sudhoff and Pekarek, Analysis of Electric Machinery and Drive Systems). The least current on a constant-torque
// curve is where the curve is tangent to the current circle id^2 + iq^2 = const. With k = Lq - Ld, the tangency gives
//   k id^2 - psi id - k iq^2 = 0,
// and the root that is the MTPA point is
//   id = (psi - sqrt(psi^2 + 4 k^2 iq^2)) / (2 k).
// With c = psi / (2 k), a current in amperes, this is id = c - sgn(k) sqrt(c^2 + iq^2). For Lq > Ld (k > 0) the reference is
// c - sqrt(c^2 + iq^2); for Lq < Ld (k < 0) it is c + sqrt(c^2 + iq^2). At iq = 0 the reference is 0 when psi > 0 (c then has the sign
// of k), and 2c when psi < 0. The same locus is given by Morimoto et al. (IEEE Industry Applications Society annual meeting, 1994).
//
// The constants. Mtpa(psi, Ld, Lq) gives the loop its own copy of c, in henries and weber. With the Decoupling option, Mtpa() takes no
// arguments and c comes from the Decoupling coefficients: crossD, crossQd and crossPsi share the scale 2 pi fs / Vbus, so
// c = crossPsi / (2 (crossD - crossQd)) is psi / (2 (Lq - Ld)), and the two options describe one motor by construction. Ld = Lq has no
// interior-machine locus, and Mtpa refuses it.
// The reference of CurrentLoop's d axis is replaced by this value each tick, so SetCurrentReference's id is not used with Mtpa.
//
// Units and range. c and the q reference are in amperes. For an IQ loop the radicand c^2 + iq^2 is formed exactly in integers at the
// scale 2Q (each square of a raw value below 2^31 is at most 2^62, so the sum fits uint64), its root is the digit-by-digit integer root
// of IQSqrt.h, and the id is c - sgn(k) root. When that id leaves the range of the number type, it is held at the limit of the range
// and MtpaLimited() reports it for the last tick. A float id is held the same way when it is infinite.
namespace FOC {


namespace Tag {


struct Alignment;
struct CurrentLoop;


}


template<typename Self>
struct MtpaApi;


template<typename Self, typename T>
struct MtpaRuntime;


// The MTPA d reference of one tick: the value, held at the range limit when the formula leaves the range, and whether it was held.
template<RealType T>
struct MtpaResult {
	T id = T(0);
	bool limited = false;
};


// The d reference for the constant current c (c, from the build), the sign of the root (subtract for Lq > Ld) and the q reference iq.
template<RealType T>
constexpr MtpaResult<T> MtpaCurrent(T current, bool subtract, T iq) {
	MtpaResult<T> result;
	if constexpr (IQType<T>) {
		const int64 currentRaw = static_cast<int64>(current.raw);
		const int64 iqRaw = static_cast<int64>(iq.raw);
		const uint64 radicand = static_cast<uint64>(currentRaw * currentRaw) + static_cast<uint64>(iqRaw * iqRaw);
		const int64 root = static_cast<int64>(IQDetail::RoundedSquareRoot(radicand));
		const int64 id = subtract ? currentRaw - root : currentRaw + root;
		if (id > static_cast<int64>(IQDetail::maxRaw)) {
			result.id = T::FromRaw(IQDetail::maxRaw);
			result.limited = true;
		} else if (id < static_cast<int64>(IQDetail::minRaw)) {
			result.id = T::FromRaw(IQDetail::minRaw);
			result.limited = true;
		} else {
			result.id = T::FromRaw(static_cast<int32>(id));
		}
	} else {
		constexpr T largest = std::numeric_limits<T>::max();
		const T radicand = (current * current) + (iq * iq);
		const T root = SquareRoot(radicand);
		const T id = subtract ? current - root : current + root;
		if (id > largest) {
			result.id = largest;
			result.limited = true;
		} else if (id < -largest) {
			result.id = -largest;
			result.limited = true;
		} else {
			result.id = id;
		}
	}
	return result;
}


// The constant c = crossPsi / (2 (crossD - crossQd)) from the Decoupling coefficients. A zero difference gives 0; the builder refuses it.
template<RealType T>
constexpr T MtpaConstantFromDecoupling(T crossD, T crossQd, T crossPsi) {
	const T difference = crossD - crossQd;
	if (difference == T(0)) {
		return T(0);
	}
	if constexpr (IQType<T>) {
		// WideDivide gives crossPsi / difference at the scale Q, which is twice c: its half, rounded half away from zero.
		const int64 twice = T::WideDivide(static_cast<int64>(crossPsi.raw), difference);
		const int64 half = (twice + (twice < 0 ? -1 : 1)) / 2;
		return T::FromWide(half);
	} else {
		return crossPsi / (T(2) * difference);
	}
}


namespace Tag {


struct Mtpa : ModuleTag<Role::loops, Mtpa> {
	// The build-time values: the current constant c and the sign of the root (true for Lq > Ld), and whether the constants were given in
	// the call (Mtpa(psi, Ld, Lq)) rather than taken from Decoupling (Mtpa()).
	template<RealType T>
	struct Config {
		T current = T(0);
		bool subtract = false;
		bool explicitConstants = false;
	};


	// The run-time values: c, the sign, and whether the last tick held the d reference at the range limit.
	template<RealType T, typename Chain>
	struct Data {
		T current = T(0);
		bool subtract = false;
		bool limited = false;
	};


	template<typename Self>
	using Builder = MtpaApi<Self>;


	template<typename Self, typename T>
	using Runtime = MtpaRuntime<Self, T>;


	template<typename Chain>
	static constexpr void Validate(const Chain& chain) {
		using T = typename Chain::ValueType;
		Require<"FOC: Mtpa needs CurrentLoop">(Chain::template Has<CurrentLoop>);
		Require<"FOC: Mtpa is not given with Alignment">(!Chain::template Has<Alignment>);
		const Config<T>& config = chain;
		if constexpr (Chain::template Has<Decoupling>) {
			Require<"FOC: Mtpa takes its constants from Decoupling">(!config.explicitConstants);
			const Decoupling::template Config<T>& coupling = chain;
			Require<"FOC: Mtpa needs Ld and Lq to differ">(coupling.crossD != coupling.crossQd);
			const T current = MtpaConstantFromDecoupling<T>(coupling.crossD, coupling.crossQd, coupling.crossPsi);
			const double value = RealValue(current);
			const double magnitude = value < 0.0 ? -value : value;
			Require<"FOC: Mtpa's current constant is beyond the range of the number type">(2.0 * magnitude <= NumberRange<T>::maxAbs);
		} else {
			Require<"FOC: Mtpa with no arguments needs Decoupling">(config.explicitConstants);
		}
	}


	template<typename Chain, typename Bus>
	static constexpr void Init(const Chain& chain, Bus& bus) {
		using T = typename Chain::ValueType;
		const Config<T>& config = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<Mtpa>(bus);
		if constexpr (Chain::template Has<Decoupling>) {
			const Decoupling::template Config<T>& coupling = chain;
			data.current = MtpaConstantFromDecoupling<T>(coupling.crossD, coupling.crossQd, coupling.crossPsi);
			data.subtract = coupling.crossD > coupling.crossQd;
		} else {
			data.current = config.current;
			data.subtract = config.subtract;
		}
	}


	// The d reference of the tick, from the q reference that the speed loop or the caller set. The q reference is first limited by the
	// field weakening bound of the tick (when that option is given and runs before this step), so the d reference follows the q reference
	// the tick applies.
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain&, LoopState<typename Chain::ValueType>&, Bus& bus) {
		using T = typename Chain::ValueType;
		const Data<T, Chain>& data = LoopAccess::template DataOf<Mtpa>(bus);
		typename Chain::template Found<Tag::CurrentLoop>::template Data<T, Chain>& current =
			LoopAccess::template DataOf<typename Chain::template Found<Tag::CurrentLoop>>(bus);
		T iq = current.iqReference;
		if constexpr (Chain::template Has<Tag::FieldWeakening>) {
			const typename Chain::template Found<Tag::FieldWeakening>::template Data<T, Chain>& weakening =
				LoopAccess::template ConstDataOf<typename Chain::template Found<Tag::FieldWeakening>>(bus);
			FieldWeakeningClampQ<T>(weakening.bounds, iq);
		}
		MtpaResult<T> result = MtpaCurrent<T>(data.current, data.subtract, iq);
		current.idReference = result.id;
		LoopAccess::template DataOf<Mtpa>(bus).limited = result.limited;
	}


	// The readout of the tick is cleared, and the constant stays.
	template<typename Bus>
	static constexpr void Reset(Bus& bus) {
		using T = typename Bus::ValueType;
		Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<Mtpa>(bus);
		data.limited = false;
	}


	// A stopped or non-finite tick does not run the step, so its readout is cleared.
	template<typename Bus>
	static constexpr void Halt(Bus& bus) {
		using T = typename Bus::ValueType;
		Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<Mtpa>(bus);
		data.limited = false;
	}
};


}


// The builder methods of the Mtpa option. Mtpa(psi, ld, lq) gives the constants, in weber and henries, rounded once; Mtpa() takes them
// from the Decoupling option of the loop (checked on the finished builder).
template<typename Self>
struct MtpaApi {
	constexpr auto Mtpa(double psi, double ld, double lq) const {
		using T = typename Self::ValueType;
		const Self& self = static_cast<const Self&>(*this);
		Require<"FOC: Mtpa needs positive inductances">(ld > 0.0 && lq > 0.0);
		Require<"FOC: Mtpa needs Ld and Lq to differ">(ld != lq);
		double denominator = lq - ld;
		double constant = psi / (2.0 * denominator);
		double magnitude = constant < 0.0 ? -constant : constant;
		Require<"FOC: Mtpa's current constant is beyond the range of the number type">(2.0 * magnitude <= NumberRange<T>::maxAbs);
		if constexpr (Self::template Has<Tag::Mtpa>) {
			Require<"FOC: Mtpa is given twice">(false);
			return self;
		} else {
			typename Tag::Mtpa::template Config<T> value;
			value.current = RoundOnce<T>(constant);
			value.subtract = lq > ld;
			value.explicitConstants = true;
			return self.template Add<Tag::Mtpa>(value);
		}
	}


	constexpr auto Mtpa() const {
		using T = typename Self::ValueType;
		const Self& self = static_cast<const Self&>(*this);
		if constexpr (Self::template Has<Tag::Mtpa>) {
			Require<"FOC: Mtpa is given twice">(false);
			return self;
		} else {
			typename Tag::Mtpa::template Config<T> value;
			return self.template Add<Tag::Mtpa>(value);
		}
	}
};


// The run-time readout of the MTPA option.
template<typename Self, typename T>
struct MtpaRuntime {
	// True when the last tick held the d reference at the range limit of the number type.
	bool MtpaLimited() const {
		const Self& self = static_cast<const Self&>(*this);
		return LoopAccess::template ConstDataOf<Tag::Mtpa>(self).limited;
	}
};


}
