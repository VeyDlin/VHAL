#pragma once
#include <Utilities/Math/Control/Adrc/AdrcBuilder.h>
#include <cstddef>
#include <type_traits>


// Active disturbance rejection control, the core: a linear extended state observer (ESO) and a proportional law (first order) or a
// proportional-derivative law (second order), with no optional modules.
//
// Plant: y' = f + b0 u (first order) or y'' = f + b0 u (second order), with f the total disturbance and b0 the input gain.
//
// Observer, bandwidth form (Gao 2003), with the observer bandwidth wo. The error is e = z1 - y, and the characteristic polynomial of the
// error is (s + wo)^2 (first order) or (s + wo)^3 (second order). Matching the coefficients gives the gains:
//   first order:  beta1 = 2 wo, beta2 = wo^2;  z1' = z2 + b0 u - beta1 e,  z2' = -beta2 e.
//   second order: beta1 = 3 wo, beta2 = 3 wo^2, beta3 = wo^3;
//                 z1' = z2 - beta1 e,  z2' = z3 + b0 u - beta2 e,  z3' = -beta3 e.
// z1 estimates y, z2 estimates y' (second order) or f (first order), and z3 estimates f (second order).
//
// Control law, with the closed loop of the nominal plant (y' or y'' equal to the law) at the characteristic polynomial (s + wc)^n:
//   first order:  u = (kp (v - z1) - z2) / b0,                kp = wc.
//   second order: u = (kp (v - z1) - kd z2 - z3) / b0,        kp = wc^2, kd = 2 wc.
// The derivative of the reference is taken as zero in this core; the tracking differentiator adds it later.
//
// Discrete form: one tick of length h = 1 / f is a forward Euler step of the observer and the plant's model, with the observer's
// update using the input u that the tick applies and the error of the measurement the tick reads. The law uses the estimates that the
// tick starts with, so the update has no algebraic loop.
namespace Control {


struct AdrcNoState {
};


template<auto (*Make)()>
class Adrc {
public:
	using Config = decltype(Make());
	using Type = typename Config::ValueType;


	template<typename Tag>
	static constexpr bool Has = Config::template Has<Tag>;


	static constexpr bool isSecondOrder = Has<AdrcTag::SecondOrder>;


private:
	static_assert(Has<AdrcTag::FirstOrder> != Has<AdrcTag::SecondOrder>, "ADRC: choose FirstOrder or SecondOrder");
	static_assert(Has<AdrcTag::InputGain>, "ADRC: choose the input gain with InputGain(b0)");
	static_assert(Has<AdrcTag::Bandwidths>, "ADRC: choose the bandwidths with Bandwidths(wc, wo)");
	static_assert(Has<AdrcTag::FixedRate>, "ADRC: choose the tick rate with FixedRate(hz)");


	static constexpr AdrcSettings<Type> settings = Make().settings;
	static_assert(settings.inputGain != Type(0), "ADRC: InputGain must not be zero");
	static_assert(settings.controlBandwidth > Type(0) && settings.observerBandwidth > Type(0), "ADRC: the bandwidths must be positive");
	static_assert(settings.frequency > 0, "ADRC: the tick rate must be positive");


	static constexpr Type b0 = settings.inputGain;
	static constexpr Type wc = settings.controlBandwidth;
	static constexpr Type wo = settings.observerBandwidth;
	static constexpr Type h = Type(1) / Type(settings.frequency);

	static constexpr Type beta1 = isSecondOrder ? Type(3) * wo : Type(2) * wo;
	static constexpr Type beta2 = isSecondOrder ? Type(3) * wo * wo : wo * wo;
	static constexpr Type beta3 = wo * wo * wo;
	static constexpr Type kp = isSecondOrder ? wc * wc : wc;
	static constexpr Type kd = Type(2) * wc;


	Type z1{};
	Type z2{};
	[[no_unique_address]] std::conditional_t<isSecondOrder, Type, AdrcNoState> z3{};
	Type reference{};


public:
	// The reference v of the next ticks.
	constexpr void SetReference(Type value) {
		reference = value;
	}


	// One tick: the input u from the estimates, then the observer's update with that input and the measurement y. Returns u.
	constexpr Type Resolve(Type measurement) {
		const Type error = z1 - measurement;

		if constexpr (isSecondOrder) {
			const Type u = (kp * (reference - z1) - kd * z2 - z3) / b0;
			const Type z1Next = z1 + h * (z2 - beta1 * error);
			const Type z2Next = z2 + h * (z3 + b0 * u - beta2 * error);

			z3 = z3 + h * (-beta3 * error);
			z1 = z1Next;
			z2 = z2Next;

			return u;
		} else {
			const Type u = (kp * (reference - z1) - z2) / b0;
			const Type z1Next = z1 + h * (z2 + b0 * u - beta1 * error);

			z2 = z2 + h * (-beta2 * error);
			z1 = z1Next;

			return u;
		}
	}


	// The disturbance estimate: z3 (second order) or z2 (first order).
	constexpr Type Disturbance() const {
		if constexpr (isSecondOrder) {
			return z3;
		} else {
			return z2;
		}
	}
};


}
