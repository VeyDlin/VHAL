#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/IQMath/IQ.h>


// The voltage torque path: the d-axis voltage is zero and the q-axis voltage is the command. The command is per unit of the
// bus, so the q voltage is the phase amplitude that the modulator turns into duties.
namespace FOC {


namespace Tag {


struct VoltageMode;


}


// The builder method of the voltage path.
template<typename Self>
struct VoltageModeApi {
	constexpr auto VoltageMode() const {
		const Self& self = static_cast<const Self&>(*this);
		Require<"FOC: VoltageMode is given twice">(!Self::template Has<Tag::VoltageMode>);
		return self.template Add<Tag::VoltageMode>(self.settings);
	}
};


namespace Tag {


struct VoltageMode : ModuleTag<Role::torque, VoltageMode> {
	template<RealType T, typename Storage>
	static constexpr void Step(const Settings<T>&, LoopState<T>& state, Storage&) {
		state.vd = T(0);
		state.vq = state.command;
	}


	template<typename Self>
	using Builder = VoltageModeApi<Self>;
};


}


}
