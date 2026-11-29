#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/IQMath/IQ.h>


// The float sine and cosine without the library (FastSin and FastCos of FastTrig.h). Without this option the modulator calls
// std::sin and std::cos, which pull the argument reduction of the library into the image (about 3.8 KB on Cortex-M4, see the
// wiki). The option only changes the float path: IQ has its own sine table, so the option is refused for IQ.
namespace FOC {


namespace Tag {


struct FastTrig;


}


// The builder method of the option.
template<typename Self>
struct FastTrigApi {
	constexpr auto FastTrig() const {
		const Self& self = static_cast<const Self&>(*this);
		Require<"FOC: FastTrig is given twice">(!Self::template Has<Tag::FastTrig>);
		Settings<typename Self::ValueType> next = self.settings;
		next.fastTrig = true;
		return self.template Add<Tag::FastTrig>(next);
	}
};


namespace Tag {


struct FastTrig : ModuleTag<Role::option, FastTrig> {
	template<typename Config>
	static constexpr void Validate(const Config&) {
		using T = typename Config::ValueType;
		Require<"FOC: FastTrig needs a float loop: double and IQ use the library sine">(std::is_same_v<T, float>);
	}


	template<typename Self>
	using Builder = FastTrigApi<Self>;
};


}


}
