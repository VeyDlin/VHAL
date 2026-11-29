#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/FOC/Modules/Modulation/StationaryVoltage.h>
#include <Utilities/Math/FOC/SpaceVectorGenerator.h>
#include <Utilities/Math/IQMath/IQ.h>


// Space vector modulator in the common-mode form of SpaceVectorGenerator::ResolveCommonMode. The stationary voltages of (vd, vq)
// at theta give the phase voltages; the common mode (the mean of the largest and the smallest phase) is removed, and each duty is
// 0.5 + phase. The command is per unit of the bus, as for SinePwm, and the modulation is linear up to an amplitude of 1/sqrt(3)
// (the phase at its peak, 0.866 of the amplitude, reaches the rail of the duty). Beyond it the loop clamps the duties to [0, 1].
// The modulator is the one of the chain: SinePwm and SpaceVector are not both given (FOC: one modulator).
namespace FOC {


namespace Tag {


struct SpaceVector;
struct FastTrig;


}


template<typename Self>
struct SpaceVectorApi;


namespace Tag {


struct SpaceVector : ModuleTag<Role::modulation, SpaceVector> {
	template<typename Self>
	using Builder = SpaceVectorApi<Self>;


	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain&, LoopState<typename Chain::ValueType>& state, Bus&) {
		using T = typename Chain::ValueType;
		constexpr bool fastTrigged = Chain::template Has<FastTrig>;
		T alpha = T(0);
		T beta = T(0);
		StationaryVoltage<T, fastTrigged>(state.vd, state.vq, state.theta, alpha, beta);

		SpaceVectorGenerator<T> generator;
		generator.Set(alpha, beta).ResolveCommonMode();
		typename SpaceVectorGenerator<T>::Out phases = generator.Get();

		state.duty[0] = T(0.5) + phases.phaseA;
		state.duty[1] = T(0.5) + phases.phaseB;
		state.duty[2] = T(0.5) + phases.phaseC;
	}
};


}


// The builder method of the space vector modulator.
template<typename Self>
struct SpaceVectorApi {
	constexpr auto SpaceVector() const {
		const Self& self = static_cast<const Self&>(*this);
		if constexpr (Self::template Has<Tag::SpaceVector>) {
			Require<"FOC: SpaceVector is given twice">(false);
			return self;
		} else {
			return self.template Add<Tag::SpaceVector>(typename Tag::SpaceVector::template Config<typename Self::ValueType>{});
		}
	}
};


}
