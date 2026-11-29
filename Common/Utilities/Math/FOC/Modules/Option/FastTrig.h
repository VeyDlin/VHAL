#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <type_traits>


// The float sine and cosine without the library (FastSin and FastCos of FastTrig.h). Without this option the modulator calls
// std::sin and std::cos, which pull the argument reduction of the library into the image. The option has no values of its own: the
// modulator reads that it is in the chain. It needs a float loop, because FastSin rounds to float.
namespace FOC {


namespace Tag {


struct FastTrig;


}


template<typename Self>
struct FastTrigApi;


namespace Tag {


struct FastTrig : ModuleTag<Role::option, FastTrig> {
	template<typename Chain>
	static constexpr void Validate(const Chain&) {
		using T = typename Chain::ValueType;
		Require<"FOC: FastTrig needs a float loop: double and IQ use the library sine">(std::is_same_v<T, float>);
	}


	template<typename Self>
	using Builder = FastTrigApi<Self>;
};


}


// The builder method of the option.
template<typename Self>
struct FastTrigApi {
	constexpr auto FastTrig() const {
		const Self& self = static_cast<const Self&>(*this);
		if constexpr (Self::template Has<Tag::FastTrig>) {
			Require<"FOC: FastTrig is given twice">(false);
			return self;
		} else {
			return self.template Add<Tag::FastTrig>(typename Tag::FastTrig::template Config<typename Self::ValueType>{});
		}
	}
};


}
