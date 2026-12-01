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


// Wraps an angle in turns into [0, 1): a value in [-1, 2) loses or gains one whole turn. A value that rounds to 1 after the addition of
// a turn is 0, so the result is never 1.
template<RealType T>
constexpr T WrapUnit(T turns) {
	if (turns < T(0)) {
		turns += T(1);
	} else if (turns >= T(1)) {
		turns -= T(1);
	}
	return turns >= T(1) ? T(0) : turns;
}


}
