#pragma once
#include <Utilities/Math/IQMath/IQ.h>


// The change of an angle in turns, wrapped into the half cycle [-1/2, 1/2]. A change of a cyclic signal is the difference of two
// samples, and the wrap gives the short way round the cycle.
namespace Turns {


// Wraps an angle change in turns: a value above 1/2 loses one turn, a value below -1/2 gains one, and the others are unchanged.
template<RealType T>
constexpr T WrapTurns(T turns) {
	if (turns > T(0.5)) {
		return turns - T(1);
	}
	if (turns < T(-0.5)) {
		return turns + T(1);
	}
	return turns;
}


}
