#include <Utilities/Math/Control/Adrc/Adrc.h>
#include <Utilities/Math/Control/Adrc/AdrcBuilder.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <cstddef>
#include <limits>
#include <type_traits>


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


// The applied input of the saturated loop: the command is 25 at the first tick (kp = 5 times the error 10, over b0 = 2), so the first
// applied value is the upper limit exactly. Every later applied value is inside [-1, 1]: the clamp is an exact comparison, so the
// invariant is checked with no tolerance.
template<typename T>
void CheckOutputLimitsHold() {
	using Loop = Control::Adrc<+[] {
		return Control::AdrcBuilder<T>()
			.FirstOrder()
			.InputGain(T(2))
			.Bandwidths(T(5), T(20))
			.OutputLimits(T(-1), T(1))
			.FixedRate(1000);
	}>;

	const T h = T(1) / T(1000);
	const T disturbance = T(0.5);
	Loop loop;
	loop.SetReference(T(10));

	T y = 0;
	for (std::size_t tick = 0; tick < 4000; tick++) {
		const T u = loop.Resolve(y);
		if (tick == 0) {
			VHAL_CHECK(u == T(1));
		}
		VHAL_CHECK(u <= T(1));
		VHAL_CHECK(u >= T(-1));
		y = y + h * (disturbance + T(2) * u);
	}
}


// The rate limit: 100 per second at 1 kHz is 0.1 per tick. The command is about 25 for the first ticks (the estimate of y stays near
// 0), so each applied value is the previous one plus 0.1: 0.1, 0.2, ..., 0.5. Each is the sum of at most five steps of 0.1 in the type,
// so the rounding error is below five unit roundoffs of the largest value (0.5): 3e-7 for float, bounded by 1e-6, and 1e-14 for double.
template<typename T>
constexpr T RateTolerance() {
	if constexpr (std::is_same_v<T, float>) {
		return T(1e-6);
	} else {
		return T(1e-12);
	}
}


template<typename T>
void CheckOutputRateLimit() {
	using Loop = Control::Adrc<+[] {
		return Control::AdrcBuilder<T>()
			.FirstOrder()
			.InputGain(T(2))
			.Bandwidths(T(5), T(20))
			.OutputRateLimit(T(100))
			.FixedRate(1000);
	}>;

	Loop loop;
	loop.SetReference(T(10));
	for (std::size_t tick = 1; tick <= 5; tick++) {
		const T u = loop.Resolve(T(0));
		VHAL_CHECK_NEAR(u, T(0.1) * T(tick), RateTolerance<T>());
	}
}


// The disturbance clamp: the second-order estimate z3 is held in [-0.5, 0.5]. The unclamped run of CheckSecondOrderTracksWithDisturbance
// starts at 0 and ends at the disturbance 2, so its estimate passes 0.5 at some tick. Up to that tick the clamped loop follows the same
// trajectory, and at that tick it holds exactly 0.5. So the largest estimate over the run is 0.5, and no estimate exceeds it.
template<typename T>
void CheckDisturbanceClamp() {
	using Loop = Control::Adrc<+[] {
		return Control::AdrcBuilder<T>()
			.SecondOrder()
			.InputGain(T(1))
			.Bandwidths(T(5), T(20))
			.DisturbanceClamp(T(0.5))
			.FixedRate(1000);
	}>;

	const T h = T(1) / T(1000);
	const T disturbance = T(2);
	Loop loop;
	loop.SetReference(T(1));

	T y = 0;
	T yDot = 0;
	T largest = 0;
	for (std::size_t tick = 0; tick < 6000; tick++) {
		const T u = loop.Resolve(y);
		VHAL_CHECK(loop.Disturbance() <= T(0.5));
		VHAL_CHECK(loop.Disturbance() >= T(-0.5));
		if (loop.Disturbance() > largest) {
			largest = loop.Disturbance();
		}
		const T yDotNext = yDot + h * (disturbance + u);
		y = y + h * yDot;
		yDot = yDotNext;
	}

	VHAL_CHECK(largest == T(0.5));
}


// The setters refuse a value with ResultStatus and keep the old one: an inverted or NaN limit, a rate that is not positive, and a
// negative clamp. The old limits then clamp the first command, 25, to 1 (the upper limit), and a valid new pair of limits applies.
template<typename T>
void CheckLimitSetters() {
	using Loop = Control::Adrc<+[] {
		return Control::AdrcBuilder<T>()
			.FirstOrder()
			.InputGain(T(2))
			.Bandwidths(T(5), T(20))
			.OutputLimits(T(-1), T(1))
			.FixedRate(1000);
	}>;

	Loop loop;
	loop.SetReference(T(10));
	VHAL_CHECK(loop.SetOutputLimits(T(1), T(-1)) == ResultStatus::invalidParameter);
	VHAL_CHECK(loop.SetOutputLimits(std::numeric_limits<T>::quiet_NaN(), T(1)) == ResultStatus::invalidParameter);
	VHAL_CHECK_NEAR(loop.Resolve(T(0)), T(1), Tolerance<T>());

	VHAL_CHECK(loop.SetOutputLimits(T(-0.5), T(0.5)) == ResultStatus::ok);
	VHAL_CHECK_NEAR(loop.Resolve(T(0)), T(0.5), Tolerance<T>());
}


template<typename T>
void CheckRateSetters() {
	using Loop = Control::Adrc<+[] {
		return Control::AdrcBuilder<T>()
			.FirstOrder()
			.InputGain(T(2))
			.Bandwidths(T(5), T(20))
			.OutputRateLimit(T(100))
			.DisturbanceClamp(T(0.5))
			.FixedRate(1000);
	}>;

	Loop loop;
	loop.SetReference(T(10));
	VHAL_CHECK(loop.SetRateLimit(T(0)) == ResultStatus::invalidParameter);
	VHAL_CHECK(loop.SetRateLimit(T(-5)) == ResultStatus::invalidParameter);
	VHAL_CHECK(loop.SetDisturbanceLimit(T(-0.5)) == ResultStatus::invalidParameter);
	VHAL_CHECK(loop.SetRateLimit(T(200)) == ResultStatus::ok);
	VHAL_CHECK_NEAR(loop.Resolve(T(0)), T(0.2), RateTolerance<T>());
}


// The observer bandwidth setter. The Euler step of the observer is stable for h wo < 2, so wo = 2000 at 1 kHz (h wo = 2) is refused, and
// 1999 is accepted. The setter's effect is observed on the second command after a unit measurement with reference 0: the first tick
// sets z1 = 2 h wo (z1 = 0 before, e = -1) and z2 = h wo^2 (z2 = 0 before, beta2 = wo^2), so the second command is
// (wc (0 - z1) - z2) / b0 = (-5 * 2 h wo - h wo^2) / 2. With wo = 100 and h = 1e-3: (-5 * 0.2 - 10) / 2 = -5.5.
template<typename T>
void CheckObserverBandwidthSetter() {
	using Loop = Control::Adrc<+[] {
		return Control::AdrcBuilder<T>()
			.FirstOrder()
			.InputGain(T(2))
			.Bandwidths(T(5), T(20))
			.FixedRate(1000);
	}>;

	Loop refused;
	VHAL_CHECK(refused.SetObserverBandwidth(T(0)) == ResultStatus::invalidParameter);
	VHAL_CHECK(refused.SetObserverBandwidth(T(-3)) == ResultStatus::invalidParameter);
	VHAL_CHECK(refused.SetObserverBandwidth(std::numeric_limits<T>::quiet_NaN()) == ResultStatus::invalidParameter);
	VHAL_CHECK(refused.SetObserverBandwidth(T(2000)) == ResultStatus::invalidParameter);
	VHAL_CHECK(refused.SetObserverBandwidth(T(3000)) == ResultStatus::invalidParameter);

	Loop edge;
	VHAL_CHECK(edge.SetObserverBandwidth(T(1999)) == ResultStatus::ok);

	Loop loop;
	VHAL_CHECK(loop.SetObserverBandwidth(T(100)) == ResultStatus::ok);
	VHAL_CHECK_NEAR(loop.Resolve(T(1)), T(0), Tolerance<T>());
	VHAL_CHECK_NEAR(loop.Resolve(T(1)), T(-5.5), Tolerance<T>());
}


// The control bandwidth and the input gain setters. With reference 10 and a first estimate z1 = 0, the first command is
// wc * 10 / b0. With wc = 5 and b0 = 2 it is 25 (the builder's value); with wc = 10 it is 50, and with b0 = 4 it is 12.5.
template<typename T>
void CheckControlAndGainSetters() {
	using Loop = Control::Adrc<+[] {
		return Control::AdrcBuilder<T>()
			.FirstOrder()
			.InputGain(T(2))
			.Bandwidths(T(5), T(20))
			.FixedRate(1000);
	}>;

	Loop refused;
	refused.SetReference(T(10));
	VHAL_CHECK(refused.SetControlBandwidth(T(0)) == ResultStatus::invalidParameter);
	VHAL_CHECK(refused.SetControlBandwidth(T(-1)) == ResultStatus::invalidParameter);
	VHAL_CHECK(refused.SetControlBandwidth(std::numeric_limits<T>::infinity()) == ResultStatus::invalidParameter);
	VHAL_CHECK(refused.SetInputGain(T(0)) == ResultStatus::invalidParameter);
	VHAL_CHECK(refused.SetInputGain(std::numeric_limits<T>::quiet_NaN()) == ResultStatus::invalidParameter);
	VHAL_CHECK_NEAR(refused.Resolve(T(0)), T(25), Tolerance<T>());

	Loop control;
	control.SetReference(T(10));
	VHAL_CHECK(control.SetControlBandwidth(T(10)) == ResultStatus::ok);
	VHAL_CHECK_NEAR(control.Resolve(T(0)), T(50), Tolerance<T>());

	Loop gain;
	gain.SetReference(T(10));
	VHAL_CHECK(gain.SetInputGain(T(4)) == ResultStatus::ok);
	VHAL_CHECK_NEAR(gain.Resolve(T(0)), T(12.5), Tolerance<T>());
}


// A NaN measurement makes the observer state NaN, and no later tick clears it. Reset returns the observer state and the rate state to
// zero and keeps the reference: the first command after Reset is again 25 (wc 5 times 10 over b0 2), and the rate state starts again at
// zero, so the first applied value is 0.1.
template<typename T>
void CheckResetAfterNaN() {
	using Plain = Control::Adrc<+[] {
		return Control::AdrcBuilder<T>()
			.FirstOrder()
			.InputGain(T(2))
			.Bandwidths(T(5), T(20))
			.FixedRate(1000);
	}>;

	Plain plain;
	plain.SetReference(T(10));
	VHAL_CHECK_NEAR(plain.Resolve(std::numeric_limits<T>::quiet_NaN()), T(25), Tolerance<T>());
	VHAL_CHECK(std::isnan(plain.Resolve(T(0))));
	plain.Reset();
	VHAL_CHECK_NEAR(plain.Resolve(T(0)), T(25), Tolerance<T>());

	using Rated = Control::Adrc<+[] {
		return Control::AdrcBuilder<T>()
			.FirstOrder()
			.InputGain(T(2))
			.Bandwidths(T(5), T(20))
			.OutputRateLimit(T(100))
			.FixedRate(1000);
	}>;

	Rated rated;
	rated.SetReference(T(10));
	VHAL_CHECK_NEAR(rated.Resolve(T(0)), T(0.1), RateTolerance<T>());
	VHAL_CHECK_NEAR(rated.Resolve(T(0)), T(0.2), RateTolerance<T>());
	rated.Reset();
	VHAL_CHECK_NEAR(rated.Resolve(T(0)), T(0.1), RateTolerance<T>());
}


}


int main() {
	CheckSecondOrderTracksWithDisturbance<float>();
	CheckSecondOrderTracksWithDisturbance<double>();
	CheckFirstOrderTracksWithDisturbance<float>();
	CheckFirstOrderTracksWithDisturbance<double>();
	CheckOutputLimitsHold<float>();
	CheckOutputLimitsHold<double>();
	CheckOutputRateLimit<float>();
	CheckOutputRateLimit<double>();
	CheckDisturbanceClamp<float>();
	CheckDisturbanceClamp<double>();
	CheckLimitSetters<float>();
	CheckLimitSetters<double>();
	CheckRateSetters<float>();
	CheckRateSetters<double>();
	CheckObserverBandwidthSetter<float>();
	CheckObserverBandwidthSetter<double>();
	CheckControlAndGainSetters<float>();
	CheckControlAndGainSetters<double>();
	CheckResetAfterNaN<float>();
	CheckResetAfterNaN<double>();

	return VhalCheck::Finish("TestAdrc");
}
