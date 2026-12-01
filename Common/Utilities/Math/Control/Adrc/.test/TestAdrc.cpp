#include <Utilities/Math/Control/Adrc/Adrc.h>
#include <Utilities/Math/Control/Adrc/AdrcBuilder.h>
#include <VhalCheck.h>
#include <cstddef>


// Host tests of the ADRC core: the linear extended state observer (ESO) and the proportional-derivative law, first and second order,
// with no optional modules. Each plant is integrated in the test with the same Euler step as the controller's tick.
//
// Bounds. Closed loop: the observer's error decays as exp(-wo t); the second-order run is 3 s at 1 kHz with wo = 20 1/s, so the
// observer's error at the end is about exp(-60), far below the tolerance. The tolerance of the checks is then the Euler truncation of
// the plant and the observer at h = 1e-3, which is of order h times the gains. This is an estimate of the truncation, not a derived
// bound: the checks use 1e-3 for float and 1e-6 for double. A derived bound is open until the per-tick error recurrence is written out.
//
// Reference: the bandwidth parameterisation of Gao (2003) for the observer (characteristic (s + wo)^3 second order, (s + wo)^2 first
// order) and the closed loop (s + wc)^2 and (s + wc). Coefficients are derived in the Adrc.h header from the characteristic polynomials.


namespace {


template<typename T>
constexpr T Tolerance() {
	if constexpr (std::is_same_v<T, float>) {
		return T(1e-3);
	} else {
		return T(1e-6);
	}
}


// Second order plant y'' = f + b0 u with a constant total disturbance f = 2 and b0 = 1. Reference 1. The closed loop is (s + wc)^2, so
// the transient after t is (1 + wc t) exp(-wc t) of the initial error, which is 31 exp(-30), about 3e-12, at 6 s with wc = 5. The run
// is 6 s: the first run used 3 s, whose transient (16 exp(-15), about 5e-6) is above the double tolerance, and that run was refused.
// The output is then the reference (no offset, the observer cancels f through z3), and z3 holds f.
template<typename T>
void CheckSecondOrderTracksWithDisturbance() {
	using Loop = Control::Adrc<+[] {
		return Control::AdrcBuilder<T>()
			.SecondOrder()
			.InputGain(T(1))
			.Bandwidths(T(5), T(20))
			.FixedRate(1000);
	}>;

	const T h = T(1) / T(1000);
	const T disturbance = T(2);
	const T reference = T(1);
	Loop loop;
	loop.SetReference(reference);

	T y = 0;
	T yDot = 0;

	for (std::size_t tick = 0; tick < 6000; tick++) {
		const T u = loop.Resolve(y);
		const T yDotNext = yDot + h * (disturbance + u);
		y = y + h * yDot;
		yDot = yDotNext;
	}

	VHAL_CHECK_NEAR(y, reference, Tolerance<T>());
	VHAL_CHECK_NEAR(loop.Disturbance(), disturbance, Tolerance<T>());
}


// First order plant y' = f + b0 u with f = 0.5 and b0 = 2. Reference 1, wc = 5 gives exp(-5 t). The run is 4 s, where the error is
// exp(-20), about 2e-9: a 2 s run (exp(-10), about 4.5e-5) is above the double tolerance, as the second-order run's first length was.
// The observer's second state is f, and it holds f.
template<typename T>
void CheckFirstOrderTracksWithDisturbance() {
	using Loop = Control::Adrc<+[] {
		return Control::AdrcBuilder<T>()
			.FirstOrder()
			.InputGain(T(2))
			.Bandwidths(T(5), T(20))
			.FixedRate(1000);
	}>;

	const T h = T(1) / T(1000);
	const T disturbance = T(0.5);
	const T reference = T(1);
	Loop loop;
	loop.SetReference(reference);

	T y = 0;

	for (std::size_t tick = 0; tick < 4000; tick++) {
		const T u = loop.Resolve(y);
		y = y + h * (disturbance + T(2) * u);
	}

	VHAL_CHECK_NEAR(y, reference, Tolerance<T>());
	VHAL_CHECK_NEAR(loop.Disturbance(), disturbance, Tolerance<T>());
}


}


int main() {
	CheckSecondOrderTracksWithDisturbance<float>();
	CheckSecondOrderTracksWithDisturbance<double>();
	CheckFirstOrderTracksWithDisturbance<float>();
	CheckFirstOrderTracksWithDisturbance<double>();

	return VhalCheck::Finish("TestAdrc");
}
