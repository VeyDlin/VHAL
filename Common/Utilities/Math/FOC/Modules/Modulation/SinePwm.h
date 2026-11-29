#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/IQMath/FastTrig.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/IQMath/IQTrig.h>
#include <cmath>


// Centred sine PWM. The voltage vector (vd, vq) at the electrical angle theta gives the stationary voltages
// alpha = vd cos theta - vq sin theta and beta = vd sin theta + vq cos theta (the inverse Park transformation), and the phase
// voltages a = alpha, b = -alpha/2 + sqrt3/2 beta, c = -alpha/2 - sqrt3/2 beta (the inverse Clarke transformation). Each duty is
// 0.5 + phase: the command is per unit of the bus, and the modulation is linear for a phase amplitude up to 1/2 of the bus, beyond
// which the duty is clamped to [0, 1] by the loop (Holtz, "Pulsewidth modulation for electronic power conversion", Proc. IEEE 1994).
// The sine and cosine of an IQ angle are the binary-phase tables of IQTrig.h; a float angle uses the library, or FastSin and
// FastCos with the FastTrig option.
namespace FOC {


namespace Tag {


struct SinePwm;
struct FastTrig;


}


template<typename Self>
struct SinePwmApi;


namespace Tag {


struct SinePwm : ModuleTag<Role::modulation, SinePwm> {
	// Sine and cosine of an angle in turns. The float path reads FastTrig from the chain at compile time; IQ uses its table.
	template<RealType T, bool FastTrigged>
	static T Sine(T turns) {
		if constexpr (IQType<T>) {
			return SinPhase<T::q, T::lutSize>(static_cast<uint32>(turns.raw) << (32 - T::q));
		} else if constexpr (FastTrigged) {
			return static_cast<T>(FastSin(static_cast<float>(turns) * 6.28318530717958647692f));
		} else {
			return static_cast<T>(std::sin(turns * static_cast<T>(6.28318530717958647692)));
		}
	}


	template<RealType T, bool FastTrigged>
	static T Cosine(T turns) {
		if constexpr (IQType<T>) {
			return CosPhase<T::q, T::lutSize>(static_cast<uint32>(turns.raw) << (32 - T::q));
		} else if constexpr (FastTrigged) {
			return static_cast<T>(FastCos(static_cast<float>(turns) * 6.28318530717958647692f));
		} else {
			return static_cast<T>(std::cos(turns * static_cast<T>(6.28318530717958647692)));
		}
	}


	template<typename Self>
	using Builder = SinePwmApi<Self>;


	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain&, LoopState<typename Chain::ValueType>& state, Bus&) {
		using T = typename Chain::ValueType;
		constexpr bool fastTrigged = Chain::template Has<FastTrig>;
		T sinTheta = Sine<T, fastTrigged>(state.theta);
		T cosTheta = Cosine<T, fastTrigged>(state.theta);
		T alpha = (state.vd * cosTheta) - (state.vq * sinTheta);
		T beta = (state.vd * sinTheta) + (state.vq * cosTheta);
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
