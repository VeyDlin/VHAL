#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <cmath>
#include <concepts>


// The voltage torque path: the d-axis voltage is zero and the q-axis voltage is the command. The command is per unit of the
// bus voltage: the q voltage is the phase amplitude that the modulator turns into duties (the sine PWM is linear to 0.5 of the bus).
namespace FOC {


namespace Tag {


struct VoltageMode;


}


template<typename Self>
struct VoltageModeApi;


template<typename Self, typename T>
struct VoltageModeRuntime;


namespace Tag {


struct VoltageMode : ModuleTag<Role::torque, VoltageMode> {
	// The run-time values: the command, per unit of the bus.
	template<RealType T, typename Chain>
	struct Data {
		T command = T(0);
	};


	template<typename Self>
	using Builder = VoltageModeApi<Self>;


	template<typename Self, typename T>
	using Runtime = VoltageModeRuntime<Self, T>;


	// The d-axis voltage is zero and the q-axis voltage is the command.
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain&, LoopState<typename Chain::ValueType>& state, Bus& bus) {
		using T = typename Chain::ValueType;
		Data<T, Chain>& data = LoopAccess::template DataOf<VoltageMode>(bus);
		state.vd = T(0);
		state.vq = data.command;
	}


	template<typename Bus>
	static constexpr void Reset(Bus& bus) {
		using T = typename Bus::ValueType;
		LoopAccess::template DataOf<VoltageMode>(bus).command = T(0);
	}


	// A command that is NaN or infinite gives the zero vector (float and double; IQ has no such value).
	template<typename Bus>
	static constexpr bool Finite(Bus& bus) {
		using T = typename Bus::ValueType;
		if constexpr (IQType<T>) {
			return true;
		} else {
			return std::isfinite(LoopAccess::template DataOf<VoltageMode>(bus).command);
		}
	}
};


}


// The builder method of the voltage path.
template<typename Self>
struct VoltageModeApi {
	constexpr auto VoltageMode() const {
		const Self& self = static_cast<const Self&>(*this);
		if constexpr (Self::template Has<Tag::VoltageMode>) {
			Require<"FOC: VoltageMode is given twice">(false);
			return self;
		} else {
			return self.template Add<Tag::VoltageMode>(typename Tag::VoltageMode::template Config<typename Self::ValueType>{});
		}
	}
};


// The run-time setter of the torque command, per unit of the bus. A NaN or infinity makes that tick the zero vector.
template<typename Self, typename T>
struct VoltageModeRuntime {
	Self& SetCommand(T command) {
		Self& self = static_cast<Self&>(*this);
		LoopAccess::template DataOf<Tag::VoltageMode>(self).command = command;
		return self;
	}
};


}
