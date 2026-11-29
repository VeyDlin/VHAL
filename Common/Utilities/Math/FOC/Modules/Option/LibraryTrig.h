#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <type_traits>


// The float sine and cosine of the C library (std::sin and std::cos of float). A float loop without this option takes the sine and
// cosine of Math/Trig.h, which call no library function. The option has no values of its own: the modulators and the current loop
// read that it is in the chain. It needs a float loop: a double loop always takes the library, and an IQ loop its table.
namespace FOC {


namespace Tag {


struct LibraryTrig;


}


template<typename Self>
struct LibraryTrigApi;


namespace Tag {


struct LibraryTrig : ModuleTag<Role::option, LibraryTrig> {
	template<typename Chain>
	static constexpr void Validate(const Chain&) {
		using T = typename Chain::ValueType;
		Require<"FOC: LibraryTrig needs a float loop">(std::is_same_v<T, float>);
	}


	template<typename Self>
	using Builder = LibraryTrigApi<Self>;
};


}


// The builder method of the option.
template<typename Self>
struct LibraryTrigApi {
	constexpr auto LibraryTrig() const {
		const Self& self = static_cast<const Self&>(*this);
		if constexpr (Self::template Has<Tag::LibraryTrig>) {
			Require<"FOC: LibraryTrig is given twice">(false);
			return self;
		} else {
			return self.template Add<Tag::LibraryTrig>(typename Tag::LibraryTrig::template Config<typename Self::ValueType>{});
		}
	}
};


}
