#pragma once
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <cstdint>


// The speed of the shaft, measured from the electrical angle of the ticks. Each tick adds the wrapped change of the angle to the sum of
// the current period; the period ends after `ratio` ticks, and the sum is then the speed in turns per period. The period is the sampling
// period of the speed controller, so the speed in turns per second is the sum times that rate.
//
// The first tick only sets the previous angle, so a period never counts a jump from the power-on angle. The measure is not a module (it
// has no tag and no role): it is a plain type beside the other shared helpers of the loop, and the speed modules (SpeedState.h) hold one.
namespace FOC {


template<RealType T>
struct SpeedMeasure {
	T speed = T(0);
	T accumulated = T(0);
	T previous = T(0);
	uint32 counter = 0;
	bool primed = false;


	// One tick. Returns true when the period has ended: the speed is then the sum of the period.
	bool Measure(T theta, uint32 ratio) {
		if (!primed) {
			previous = theta;
			primed = true;
			return false;
		}
		accumulated += WrapTurns<T>(theta - previous);
		previous = theta;
		counter++;
		if (counter < ratio) {
			return false;
		}
		speed = accumulated;
		accumulated = T(0);
		counter = 0;
		return true;
	}


	// The angle memory is dropped: the next tick only sets the previous angle, and the period in progress is dropped with it. The speed
	// of the last period is kept.
	constexpr void Restart() {
		accumulated = T(0);
		counter = 0;
		primed = false;
	}


	// The measurement back to its reset values.
	constexpr void Reset() {
		speed = T(0);
		accumulated = T(0);
		previous = T(0);
		counter = 0;
		primed = false;
	}
};


}
