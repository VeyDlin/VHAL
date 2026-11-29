#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/FOC/ParkRotation.h>
#include <Utilities/Math/Trig.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/IQMath/IQTrig.h>
#include <cmath>


// Centred sine PWM. The voltage vector (vd, vq) at the electrical angle theta gives the stationary voltages
// alpha = vd cos theta - vq sin theta and beta = vd sin theta + vq cos theta (the inverse Park transformation), and the phase
// voltages a = alpha, b = -alpha/2 + sqrt3/2 beta, c = -alpha/2 - sqrt3/2 beta (the inverse Clarke transformation). Each duty is
// 0.5 + phase: the command is per unit of the bus, and the modulation is linear for a phase amplitude up to 1/2 of the bus, beyond
// which the duty is clamped to [0, 1] by the loop (Holtz, "Pulsewidth modulation for electronic power conversion", Proc. IEEE 1994).
// The sine and cosine of an IQ angle are the binary-phase tables of IQTrig.h; a float angle uses the sine and cosine of Trig.h, or the
// library with the LibraryTrig option.
namespace FOC {


namespace Tag {


struct SinePwm;
struct LibraryTrig;


}


template<typename Self>
struct SinePwmApi;


namespace Tag {


struct SinePwm : ModuleTag<Role::modulation, SinePwm> {
	template<typename Self>
	using Builder = SinePwmApi<Self>;


	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain&, LoopState<typename Chain::ValueType>& state, Bus&) {
		using T = typename Chain::ValueType;
		constexpr bool libraryTrig = Chain::template Has<LibraryTrig>;
		T alpha = T(0);
		T beta = T(0);
		InversePark<T, libraryTrig>(state.vd, state.vq, state.theta, alpha, beta);
		T halfAlpha = alpha * T(0.5);
		T sqrt3Half = T(0.8660254037844386);

		state.duty[0] = T(0.5) + alpha;
		state.duty[1] = T(0.5) - halfAlpha + (sqrt3Half * beta);
		state.duty[2] = T(0.5) - halfAlpha - (sqrt3Half * beta);
	}
};


}


// The builder method of the modulator.
template<typename Self>
struct SinePwmApi {
	constexpr auto SinePwm() const {
		const Self& self = static_cast<const Self&>(*this);
		if constexpr (Self::template Has<Tag::SinePwm>) {
			Require<"FOC: SinePwm is given twice">(false);
			return self;
		} else {
			return self.template Add<Tag::SinePwm>(typename Tag::SinePwm::template Config<typename Self::ValueType>{});
		}
	}
};


}
