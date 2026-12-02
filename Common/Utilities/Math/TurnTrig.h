#pragma once
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/IQMath/IQTrig.h>
#include <Utilities/Math/Trig.h>
#include <cmath>
#include <concepts>
#include <numbers>
#include <type_traits>


// Sine and cosine of an angle in turns, and the angle of a point in turns, the one place where the number type picks the implementation:
// an IQ takes the binary-phase table of IQTrig.h (the raw value shifted to the 32-bit phase, no multiply); a float takes the sine, cosine
// and arctangent of Trig.h, or the library when LibraryTrig is set; a double takes the library. The constant 2 pi is std::numbers::pi
// times two, in the number type. The FOC blocks, the gravity compensation and the robotics kinematics share the functions, so no block
// keeps its own turn-to-radian conversion.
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


// The angle of the point (x, y) in turns: the two-argument arctangent of Trig.h divided by two pi, so a quarter turn is a right angle. A
// float takes the atan2 of Trig.h, a double takes the library.
template<std::floating_point T>
inline T Atan2(T y, T x) {
	return ::Atan2<T>(y, x) / TwoPi<T>();
}


}
