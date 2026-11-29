#pragma once
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/IQMath/IQTrig.h>
#include <Utilities/Math/Trig.h>
#include <cmath>
#include <numbers>


// Sine and cosine of an angle in turns, the one place where the number type picks the implementation: an IQ takes the binary-phase
// table of IQTrig.h (the raw value shifted to the 32-bit phase, no multiply); a float takes the sine and cosine of Trig.h, or the
// library when LibraryTrig is set; a double takes the library. The constant 2 pi is std::numbers::pi times two, in the number type.
namespace FOC {
namespace TurnTrig {


template<RealType T>
constexpr T TwoPi() {
	return T(2 * std::numbers::pi);
}


// The binary phase of an IQ turn value: 2^32 is one turn, so the raw value shifts to the top bits.
template<RealType T>
constexpr uint32 Phase(T turns) {
	return static_cast<uint32>(turns.raw) << (32 - T::q);
}


template<RealType T, bool LibraryTrig = false>
inline T Sin(T turns) {
	if constexpr (IQType<T>) {
		return SinPhase<T::q, T::lutSize>(Phase(turns));
	} else if constexpr (std::is_same_v<T, float> && !LibraryTrig) {
		return static_cast<T>(::Sin<float>(static_cast<float>(turns) * static_cast<float>(TwoPi<double>())));
	} else {
		return static_cast<T>(std::sin(turns * TwoPi<T>()));
	}
}


template<RealType T, bool LibraryTrig = false>
inline T Cos(T turns) {
	if constexpr (IQType<T>) {
		return CosPhase<T::q, T::lutSize>(Phase(turns));
	} else if constexpr (std::is_same_v<T, float> && !LibraryTrig) {
		return static_cast<T>(::Cos<float>(static_cast<float>(turns) * static_cast<float>(TwoPi<double>())));
	} else {
		return static_cast<T>(std::cos(turns * TwoPi<T>()));
	}
}


}
}
