#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Math/SquareRoot.h>
#include <type_traits>


// Maximum torque per ampere (Mtpa) of an interior machine: the d-axis current reference that gives the least current for the torque
// of the q-axis reference, applied before the current PI of CurrentLoop, each tick. The stationary torque of the dq model is
//   T = 1.5 p (psi iq + (Ld - Lq) id iq)
// (Krause, Wasynczuk, Sudhoff and Pekarek, Analysis of Electric Machinery and Drive Systems). The least current on a constant-torque
// curve is where the curve is tangent to the current circle id^2 + iq^2 = const. With k = Lq - Ld, the tangency gives
//   k id^2 - psi id - k iq^2 = 0,
// and the root that is the MTPA point is
//   id = (psi - sqrt(psi^2 + 4 k^2 iq^2)) / (2 k).
// With c = psi / (2 k), a current, this is id = c - sgn(k) sqrt(c^2 + iq^2): the builder computes c once, in double, and each tick
// takes one root. For Lq > Ld (k > 0) the reference is c - sqrt(c^2 + iq^2) (at iq = 0 it is 0); for Lq < Ld (k < 0) it is
// c + sqrt(c^2 + iq^2) (at iq = 0 it is 0 too, because c < 0). TestLoopField.cpp checks both signs against a scan of the torque on the
// current circle. The derivation is the check: the published forms of the same locus were not consulted for this page.
//
// The loop holds the constants of one motor: Mtpa(psi, Ld, Lq) gives its own copy, and a Decoupling option of the same loop must
// describe the same motor (the two are not checked against each other). Ld = Lq has no interior-machine locus, and Mtpa refuses it.
// The reference of CurrentLoop's d axis is replaced by this value each tick, so SetCurrentReference's id is not used with Mtpa.
//
// Range (IQ). c and the q reference are per unit of the loop's current, so c^2 + iq^2 and c + the root must fit the number type:
// the builder refuses |2c| beyond the range, and the tick outputs the zero vector (the Finite check) when c^2 + iq^2 or 2|c| + |iq|
// leave the range. The radicand is formed in the wide form (WideMultiply), so the square of c is not rounded before the sum.
namespace FOC {


namespace Tag {


struct Alignment;
struct CurrentLoop;


}


template<typename Self>
struct MtpaApi;


// The square root of c^2 + iq^2: the IQ root of the wide radicand for an IQ, and SquareRoot for a float or double.
template<RealType T>
constexpr T MtpaRoot(T current, T iq) {
	if constexpr (IQType<T>) {
		T radicand = T::FromWide(current.WideMultiply(current) + iq.WideMultiply(iq));
		return sqrt(radicand);
	} else {
		return SquareRoot((current * current) + (iq * iq));
	}
}


// The MTPA d-axis current for the constant current (c, from the builder) and the q reference iq. subtract is true for Lq > Ld.
template<RealType T>
constexpr T MtpaCurrent(T current, bool subtract, T iq) {
	T root = MtpaRoot<T>(current, iq);
	if (subtract) {
		return current - root;
	}
	return current + root;
}


namespace Tag {


struct Mtpa : ModuleTag<Role::loops, Mtpa> {
	// The build-time values: the current constant c = psi / (2 (Lq - Ld)), and the sign of the root (true for Lq > Ld).
	template<RealType T>
	struct Config {
		T current = T(0);
		bool subtract = false;
	};


	// The run-time copy of the constants, so the tick (and Finite) read them from the loop.
	template<RealType T, typename Chain>
	struct Data {
		T current = T(0);
		bool subtract = false;
	};


	template<typename Self>
	using Builder = MtpaApi<Self>;


	template<typename Chain>
	static constexpr void Validate(const Chain&) {
		Require<"FOC: Mtpa needs CurrentLoop">(Chain::template Has<CurrentLoop>);
		Require<"FOC: Mtpa is not given with Alignment">(!Chain::template Has<Alignment>);
	}


	template<typename Chain, typename Bus>
	static constexpr void Init(const Chain& chain, Bus& bus) {
		using T = typename Chain::ValueType;
		const Config<T>& config = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<Mtpa>(bus);
		data.current = config.current;
		data.subtract = config.subtract;
	}


	// The d-axis reference of the tick, from the q reference that the speed loop or the caller set.
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain&, LoopState<typename Chain::ValueType>&, Bus& bus) {
		using T = typename Chain::ValueType;
		const Data<T, Chain>& data = LoopAccess::template DataOf<Mtpa>(bus);
		typename Chain::template Found<Tag::CurrentLoop>::template Data<T, Chain>& current =
			LoopAccess::template DataOf<typename Chain::template Found<Tag::CurrentLoop>>(bus);
		current.idReference = MtpaCurrent<T>(data.current, data.subtract, current.iqReference);
	}


	// A tick whose radicand c^2 + iq^2, or the difference 2|c| + |iq| that bounds the result, is beyond the range of the number type
	// outputs the zero vector. A NaN fails both comparisons.
	template<typename Bus>
	static constexpr bool Finite(Bus& bus) {
		using T = typename Bus::ValueType;
		const Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<Mtpa>(bus);
		const typename Bus::Config::template Found<Tag::CurrentLoop>::template Data<T, typename Bus::Config>& current =
			LoopAccess::template DataOf<typename Bus::Config::template Found<Tag::CurrentLoop>>(bus);
		double c = RealValue(data.current);
		double iq = RealValue(current.iqReference);
		double magnitudeC = c < 0.0 ? -c : c;
		double magnitudeIq = iq < 0.0 ? -iq : iq;
		return (c * c + iq * iq <= NumberRange<T>::maxAbs) && (2.0 * magnitudeC + magnitudeIq <= NumberRange<T>::maxAbs);
	}
};


}


// The builder method of the Mtpa option. The motor constants are doubles, given in henries and weber, and rounded once.
template<typename Self>
struct MtpaApi {
	constexpr auto Mtpa(double psi, double ld, double lq) const {
		using T = typename Self::ValueType;
		const Self& self = static_cast<const Self&>(*this);
		Require<"FOC: Mtpa needs positive inductances">(ld > 0.0 && lq > 0.0);
		Require<"FOC: Mtpa needs Ld and Lq to differ">(ld != lq);
		double denominator = lq - ld;
		double constant = denominator != 0.0 ? psi / (2.0 * denominator) : 0.0;
		double magnitude = constant < 0.0 ? -constant : constant;
		Require<"FOC: Mtpa's current constant is beyond the range of the number type">(2.0 * magnitude <= NumberRange<T>::maxAbs);
		if constexpr (Self::template Has<Tag::Mtpa>) {
			Require<"FOC: Mtpa is given twice">(false);
			return self;
		} else {
			typename Tag::Mtpa::template Config<T> value;
			value.current = RoundOnce<T>(constant);
			value.subtract = lq > ld;
			return self.template Add<Tag::Mtpa>(value);
		}
	}
};


}
