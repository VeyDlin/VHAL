#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Motion/RateKernel.h>
#include <VhalCheck.h>


// Host tests of the rate-limit kernel. The reference is the symmetric ramp that RampController::Ramper had before it called the
// kernel: its results must be the same bit for bit, for float and for IQ, over a grid of values. The asymmetric steps and the
// reach of the target are checked against the closed form.


namespace {


template<typename T>
T ReferenceRamper(T in, T out, T rampDelta) {
	T err = in - out;

	if (err > rampDelta) {
		return out + rampDelta;
	} else if (err < -rampDelta) {
		return out - rampDelta;
	}

	return in;
}


template<typename T>
void CheckSameAsReference(const T* samples, int count) {
	for (int i = 0; i < count; ++i) {
		for (int j = 0; j < count; ++j) {
			for (int k = 0; k < count; ++k) {
				T in = samples[i];
				T out = samples[j];
				T delta = samples[k];
				if (delta < T(0)) {
					continue;
				}
				bool same = Motion::MoveToward<T>(out, in, delta, delta) == ReferenceRamper<T>(in, out, delta);
				VHAL_CHECK(same);
				if (!same) {
					return;
				}
			}
		}
	}
}


void CheckFloatMatchesRamper() {
	const float samples[] = { -2.0f, -0.75f, -0.1f, 0.0f, 0.001f, 0.3f, 0.5f, 1.25f, 2.0f };
	CheckSameAsReference<float>(samples, 9);
}


void CheckIQMatchesRamper() {
	const IQ<16> samples[] = {
		IQ<16>::FromFloat(-2.0f),
		IQ<16>::FromFloat(-0.75f),
		IQ<16>::FromFloat(-0.1f),
		IQ<16>::FromFloat(0.0f),
		IQ<16>::FromFloat(0.001f),
		IQ<16>::FromFloat(0.3f),
		IQ<16>::FromFloat(0.5f),
		IQ<16>::FromFloat(1.25f),
		IQ<16>::FromFloat(1.9f),
	};
	CheckSameAsReference<IQ<16>>(samples, 9);
}


// Rising by 0.5 with a rise of 0.25 moves by exactly the rise; falling from the same point with a fall of 0.125 moves by the fall.
void CheckAsymmetricSteps() {
	float up = Motion::MoveToward<float>(0.0f, 0.5f, 0.25f, 0.125f);
	VHAL_CHECK_NEAR(up, 0.25, 0.0);

	float down = Motion::MoveToward<float>(0.5f, 0.0f, 0.25f, 0.125f);
	VHAL_CHECK_NEAR(down, 0.375, 0.0);
}


// A target within one step is reached in that step, in both directions.
void CheckInsideOneStep() {
	VHAL_CHECK_NEAR(Motion::MoveToward<float>(0.0f, 0.1f, 0.25f, 0.25f), 0.1f, 0.0);
	VHAL_CHECK_NEAR(Motion::MoveToward<float>(0.1f, 0.0f, 0.25f, 0.25f), 0.0f, 0.0);
}


void CheckNoStepWhenEqual() {
	VHAL_CHECK_NEAR(Motion::MoveToward<float>(0.7f, 0.7f, 0.25f, 0.25f), 0.7f, 0.0);
}


}


int main() {
	CheckFloatMatchesRamper();
	CheckIQMatchesRamper();
	CheckAsymmetricSteps();
	CheckInsideOneStep();
	CheckNoStepWhenEqual();

	return VhalCheck::Finish("Motion.TestMoveToward");
}
