#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/NumberRange.h>
#include <concepts>
#include <numbers>


// Cross-coupling compensation of the dq current loop (an option of CurrentLoop). With the electrical speed w (rad/s) from the angle
// difference of a tick, the decoupled voltages are vd = PI(id) - w Lq iq and vq = PI(iq) + w (Ld id + psi), the terms of the dq model
// (Krause, Wasynczuk, Sudhoff and Pekarek, Analysis of Electric Machinery and Drive Systems, the dq model of a permanent-magnet machine).
// The builder takes the inductances in henries, the flux linkage in Wb, the sample rate of the loop in hertz and the bus voltage in
// volts. The loop works per unit of the bus, so each coefficient is 2 pi fs L / Vbus, multiplied in CurrentLoop by the electrical
// angle difference per tick (turns). The option is given with CurrentLoop: without it the terms are not added.
namespace FOC {


namespace Tag {


struct Decoupling;
struct CurrentLoop;


}


template<typename Self>
struct DecouplingApi;


namespace Tag {


struct Decoupling : ModuleTag<Role::option, Decoupling> {
	// The per-tick coefficients, per unit of the bus: the d term is -crossD dTheta iq, the q term is dTheta (crossQd id + crossPsi).
	// The reciprocals of crossD and crossQd are for FieldWeakening, which divides by them, and mtpaCurrent is the constant of Mtpa():
	// crossPsi / (2 (crossD - crossQd)). All are computed here at build, rounded once, so the loop's start-up copies them.
	template<RealType T>
	struct Config {
		T crossD = T(0);
		T crossQd = T(0);
		T crossPsi = T(0);
		T inverseD = T(0);
		T inverseQd = T(0);
		T mtpaCurrent = T(0);
	};


	template<typename Self>
	using Builder = DecouplingApi<Self>;


	template<typename Chain>
	static constexpr void Validate(const Chain&) {
		Require<"FOC: Decoupling needs CurrentLoop">(Chain::template Has<CurrentLoop>);
	}
};


}


// The builder method of the decoupling option. The coefficients are computed in double and rounded to the number type once.
template<typename Self>
struct DecouplingApi {
	constexpr auto Decoupling(double ld, double lq, double psi, double sampleHz, double busVolts) const {
		using T = typename Self::ValueType;
		const Self& self = static_cast<const Self&>(*this);
		Require<"FOC: Decoupling needs positive inductances">(ld > 0.0 && lq > 0.0);
		Require<"FOC: Decoupling needs a positive sample rate and bus voltage">(sampleHz > 0.0 && busVolts > 0.0);
		constexpr double twoPi = 2.0 * std::numbers::pi;
		double crossD = twoPi * sampleHz * lq / busVolts;
		double crossQd = twoPi * sampleHz * ld / busVolts;
		double crossPsi = twoPi * sampleHz * psi / busVolts;
		Require<"FOC: Decoupling coefficient is beyond the range of the number type">(
			crossD <= NumberRange<T>::maxAbs && crossQd <= NumberRange<T>::maxAbs && crossPsi <= NumberRange<T>::maxAbs);
		if constexpr (Self::template Has<Tag::Decoupling>) {
			Require<"FOC: Decoupling is given twice">(false);
			return self;
		} else {
			typename Tag::Decoupling::template Config<T> value;
			value.crossD = RoundOnce<T>(crossD);
			value.crossQd = RoundOnce<T>(crossQd);
			value.crossPsi = RoundOnce<T>(crossPsi);
			value.inverseD = RoundOnce<T>(1.0 / crossD);
			value.inverseQd = RoundOnce<T>(1.0 / crossQd);
			// The three coefficients share the scale 2 pi fs / Vbus, which cancels in c = crossPsi / (2 (crossD - crossQd)) = psi / (2 (Lq - Ld)).
			// A zero difference (Ld = Lq) gives 0; Mtpa refuses that case.
			const double difference = crossD - crossQd;
			const double mtpaConstant = difference != 0.0 ? crossPsi / (2.0 * difference) : 0.0;
			value.mtpaCurrent = RoundOnce<T>(mtpaConstant);
			return self.template Add<Tag::Decoupling>(value);
		}
	}
};


}
