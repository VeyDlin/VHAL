#pragma once
#include <VHAL.h>
#include <cmath>
#include <algorithm>


// Space vector PWM duty cycles from the alpha and beta voltages. T is float or IQ<Q>.
// Range: the alpha and beta inputs are per-unit values. The intermediate sums reach about 2.4 times an input, so IQ<Q>
// needs inputs below 2^(30 - Q) in magnitude (16384 at Q16, 64 at Q24) for the sums to hold.
template<typename T = float>
class SpaceVectorGenerator {
private:
	struct {
		T alpha; // reference alpha-axis phase voltage
		T beta;  // reference beta-axis phase voltage
	} in;


public:
	struct Out {
		T phaseA = 0; // reference phase-a switching function
		T phaseB = 0; // reference phase-b switching function
		T phaseC = 0; // reference phase-c switching function
	} out;


	SpaceVectorGenerator& Set(T alpha, T beta) {
		in.alpha = alpha;
		in.beta = beta;

		return *this;
	}


	SpaceVectorGenerator& Resolve() {
		constexpr T SQRT3_D2 = T(0.8660254037844386); // sqrt(3) / 2

		T tmp1 = in.beta;
		T tmp2 = (in.beta * T(0.5)) + (SQRT3_D2 * in.alpha);
		T tmp3 = tmp2 - tmp1;

		// sector determination
		uint8 sector = 3;
		sector = tmp2 > 0 ? sector - 1 : sector;
		sector = tmp3 > 0 ? sector - 1 : sector;
		sector = tmp1 < 0 ? 7 - sector : sector;

		switch (sector) {
			case 1:
			case 4:
				out.phaseA = tmp2;
				out.phaseB = tmp1 - tmp3;
				out.phaseC = -tmp2;
			break;

			case 2:
			case 5:
				out.phaseA = tmp3 + tmp2;
				out.phaseB = tmp1;
				out.phaseC = -tmp1;
			break;

			default:
				out.phaseA = tmp3;
				out.phaseB = -tmp3;
				out.phaseC = -(tmp1 + tmp2);
			break;
		}

		return *this;
	}


	SpaceVectorGenerator& ResolveCommonMode() {
		using std::max;
		using std::min;
		constexpr T SQRT3_D2 = T(0.8660254037844386); // sqrt(3) / 2

		T Va = in.alpha; // Inv Clarke
		T Vb = -(in.alpha * T(0.5)) + (SQRT3_D2 * in.beta);
		T Vc = -(in.alpha * T(0.5)) - (SQRT3_D2 * in.beta);

		T Vmax = max(max(Va, Vb), Vc);
		T Vmin = min(min(Va, Vb), Vc);

		T Vcommon = (Vmax + Vmin) * T(0.5);

		out.phaseA = Va - Vcommon;
		out.phaseB = Vb - Vcommon;
		out.phaseC = Vc - Vcommon;

		return *this;
	}


	// Discontinuous PWM, the 60-degree clamp (Holtz, "Pulsewidth modulation for electronic power conversion", Proc. IEEE 1994).
	// The phases are those of ResolveCommonMode. The phase of the larger magnitude is clamped to its rail, +1 or -1 in the output
	// range of ResolveCommonMode, and the other two phases are shifted by the same offset. The clamp is chosen by the sign of
	// Vmax + Vmin: a positive sum clamps the maximum, a negative sum clamps the minimum.
	// Output range: the outputs are in [-1, 1] for an input amplitude up to 2 / sqrt3, the linear limit (the spread of the three
	// phases is then at most 2). Beyond the limit an output leaves [-1, 1], and the duty built from it is outside [0, 1].
	SpaceVectorGenerator& ResolveDiscontinuousPwmMode() {
		using std::max;
		using std::min;
		constexpr T SQRT3_D2 = T(0.8660254037844386); // sqrt(3) / 2

		T Va = in.alpha;
		T Vb = -(in.alpha * T(0.5)) + (SQRT3_D2 * in.beta);
		T Vc = -(in.alpha * T(0.5)) - (SQRT3_D2 * in.beta);

		T Vmax = max(max(Va, Vb), Vc);
		T Vmin = min(min(Va, Vb), Vc);

		T shift = (Vmax + Vmin) < T(0) ? Vmin + T(1) : Vmax - T(1);

		out.phaseA = Va - shift;
		out.phaseB = Vb - shift;
		out.phaseC = Vc - shift;

		return *this;
	}


	Out Get() {
		return out;
	}
};
