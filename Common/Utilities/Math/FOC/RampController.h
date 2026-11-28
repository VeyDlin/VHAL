#pragma once
#include <VHAL.h>
#include <Utilities/Math/Motion/RateKernel.h>
#include <algorithm>
#include <cmath>


// Moves a position toward a target by one resolution step every delayMax calls. T is float or IQ<Q>.
// Range: the position, target and resolution are per-unit values below 2^(31 - Q) in magnitude.
// The default resolution is 2^-15. For IQ<Q> it is 2^(Q - 15) LSB: it rounds to 0 LSB at Q13 and below, so the ramp would
// not move, and it is 2 LSB at Q16, where the step is coarse. Choose a resolution of at least a few LSB of T.
template<typename T = float>
class RampController {
private:
	T targetPosition = 0;
	uint32 delayCount = 0;


public:
    struct {
    	uint32 delayMax = 5;
    	T amplitudeMin = -1;
    	T amplitudeMax = 1;
		T resolution = T(1.0 / 32768.0);
    } parameters;


	struct Out {
		T position = 0;
		bool equalFlag = false;
	} out;


	RampController() { }

	RampController(uint32 delayMax, T amplitudeMin, T amplitudeMax, T resolution, int32 startPosition = 0) {
		parameters.delayMax = delayMax;
		parameters.amplitudeMin = amplitudeMin;
		parameters.amplitudeMax = amplitudeMax;
		parameters.resolution = resolution;
		out.position = startPosition;
	}


	RampController& Reset(int32 startPosition = 0) {
		out.position = startPosition;
		out.equalFlag = false;
		return *this;
	}


	RampController& SetTargetPosition(T target) {
		targetPosition = target;
		return *this;
	}

	RampController& SetReferencePosition(T position) {
		out.position = position;
		return *this;
	}



	RampController& Resolve() {
		T dlt = targetPosition - out.position;

		using std::abs;
		if (abs(dlt) >= parameters.resolution) {
			delayCount++;

			if (delayCount >= parameters.delayMax) {
				if (targetPosition >= out.position) {
					out.position += parameters.resolution;
				} else {
					out.position -= parameters.resolution;
				}

				using std::min;
				using std::max;
				out.position = min(max(out.position , parameters.amplitudeMin), parameters.amplitudeMax);

				delayCount = 0;
			}
		} else {
			out.equalFlag = true;
			out.position = targetPosition;
		}

		return *this;
	}


	Out Get() {
		return out;
	}

	T GetTargetPosition() {
		return targetPosition;
	}



	// Slew programmable ramper: moves out toward in by at most rampDelta. The step is the rate limiter's kernel.
	static inline T Ramper(T in, T out, T rampDelta) {
		return Motion::MoveToward<T>(out, in, rampDelta, rampDelta);
	}
};
