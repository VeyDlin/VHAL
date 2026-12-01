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
// Bounds. Each tick is forward Euler of the continuous closed loop (the plant and the observer are stepped with the tick's h and the
// applied input of the tick), so the closed loop is the linear recurrence x_{k+1} = x_k + h F(x_k) and its fixed point is exact. The
// run-end error is therefore the discrete transient alone; the Euler truncation shows only as the difference between the discrete
// transient a^K and the continuous exp(-wc t). The derived run-end bounds, with a = 1 - h wc and double arithmetic, are:
//   second order (K = 4000): |y - r + a^K (1 + K h wc / a)| <= h^2 K a^(K-2) S, S = sum_j a^(-j) |kp e1_j + kd e2_j + e3_j|;
//   first order (K = 3000):  |y - r + a^K| <= h a^(K-1) S1, S1 = sum_j a^(-j) |kp e1_j + e2_j|;
// the observer errors e_j follow their own Euler recurrence, independent of u (see SecondOrderObserverSum and
// FirstOrderObserverSum). The sums are computed by that recurrence in the test, and the bounds use the computed values. The
// thresholds 885 and 89 are regression markers, not derived bounds: they sit about 0.07 and 0.8 percent above the values the recurrence
// gives (884.4 and 88.4), and they flag a change of the recurrence or of the observer gains. A sum above a threshold is a finding to
// explain, and the threshold is not raised to pass. The transients are 4.14e-8 and 2.95e-7, and the forcing bounds 7.0e-9 and 2.6e-8, so the total bounds are
// 4.8e-8 and 3.2e-7, below the double tolerance 1e-6. The float results are limited by the float rounding: the measured run-end error is
// about 3e-6 to 6e-6, and the float tolerance follows from the rounding model: each tick adds at most one float epsilon of error at a
// state scale of 1, so the longest run (4000 ticks) accumulates at most 4000 eps, about 4.8e-4.
//
// Reference: the bandwidth parameterisation of Gao (2003) for the observer (characteristic (s + wo)^3 second order, (s + wo)^2 first
// order) and the closed loop (s + wc)^2 and (s + wc). Coefficients are derived in the Adrc.h header from the characteristic polynomials.


namespace {


template<typename T>
constexpr T Tolerance() {
	if constexpr (std::is_same_v<T, float>) {
		return T(4000) * std::numeric_limits<T>::epsilon();
	} else {
		return T(1e-6);
	}
}


// Second order plant y'' = f + b0 u with a constant total disturbance f = 2 and b0 = 1. Reference 1, so the initial error is 1. The closed
// loop is (s + wc)^2 with wc = 5, and the transient after t is (1 + wc t) exp(-wc t) of the initial error. The run length is the smallest
// whole number of seconds at which that transient is below the double tolerance 1e-6: at 3 s it is 16 exp(-15), about 4.9e-6, and at
// 4 s it is 21 exp(-20), about 4.3e-8. The run is 4 s, 4000 ticks. The output is then the reference (no offset, the observer cancels f
// through z3), and z3 holds f.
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

	for (std::size_t tick = 0; tick < 4000; tick++) {
		const T u = loop.Resolve(y);
		const T yDotNext = yDot + h * (disturbance + u);
		y = y + h * yDot;
		yDot = yDotNext;
	}

	VHAL_CHECK_NEAR(y, reference, Tolerance<T>());
	VHAL_CHECK_NEAR(loop.Disturbance(), disturbance, Tolerance<T>());
}


// First order plant y' = f + b0 u with f = 0.5 and b0 = 2. Reference 1, so the initial error is 1 and the closed loop is (s + wc) with
// wc = 5: the transient after t is exp(-5 t). The run length is the smallest whole number of seconds at which it is below 1e-6: at 2 s
// it is exp(-10), about 4.5e-5, and at 3 s it is exp(-15), about 3.1e-7. The run is 3 s, 3000 ticks. The observer's second state is f,
// and it holds f.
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

	for (std::size_t tick = 0; tick < 3000; tick++) {
		const T u = loop.Resolve(y);
		y = y + h * (disturbance + T(2) * u);
	}

	VHAL_CHECK_NEAR(y, reference, Tolerance<T>());
	VHAL_CHECK_NEAR(loop.Disturbance(), disturbance, Tolerance<T>());
}


// The observer error sums of the run-end bounds, evaluated by plain loops in double.
//
// Second order. The observer error is e_j = (e1, e2, e3) = (z1 - y, z2 - yDot, z3 - f), with the plant y' = yDot, yDot' = f + b0 u and
// the observer of Adrc.h (beta1 = 3 wo, beta2 = 3 wo^2, beta3 = wo^3). The input b0 u cancels in the differences, so the
// recurrence is the Euler step of the three errors with the tick h:
//   e1' = e1 + h (e2 - beta1 e1),   e2' = e2 + h (e3 - beta2 e1),   e3' = e3 - h beta3 e1.
// The initial condition is e_0 = (0, 0, -f): the observer and the plant start at zero, so e1 = e2 = 0 and z3 = 0 gives e3 = -f.
// With a = 1 - h wc, the sum is S = sum_j a^(-j) |kp e1_j + kd e2_j + e3_j|, kp = wc^2 and kd = 2 wc (the law's gains).
double SecondOrderObserverSum(double h, double wc, double wo, double f) {
	const double a = 1.0 - h * wc;
	const double kp = wc * wc;
	const double kd = 2.0 * wc;
	const double beta1 = 3.0 * wo;
	const double beta2 = 3.0 * wo * wo;
	const double beta3 = wo * wo * wo;

	double e1 = 0.0;
	double e2 = 0.0;
	double e3 = -f;
	double weight = 1.0;
	double sum = 0.0;
	for (std::size_t j = 0; j < 20000; j++) {
		sum += std::abs(kp * e1 + kd * e2 + e3) * weight;

		const double next1 = e1 + h * (e2 - beta1 * e1);
		const double next2 = e2 + h * (e3 - beta2 * e1);
		const double next3 = e3 - h * beta3 * e1;
		e1 = next1;
		e2 = next2;
		e3 = next3;
		weight /= a;
	}
	return sum;
}


// First order. The observer error is e_j = (e1, e2) = (z1 - y, z2 - f), with the plant y' = f + b0 u and the observer of Adrc.h
// (beta1 = 2 wo, beta2 = wo^2; the input b0 u cancels). The recurrence is
//   e1' = e1 + h (e2 - beta1 e1),   e2' = e2 - h beta2 e1,
// with the initial condition e_0 = (0, -f) (z1 = z2 = 0 and y = 0). With a = 1 - h wc, S1 = sum_j a^(-j) |kp e1_j + e2_j|, kp = wc.
double FirstOrderObserverSum(double h, double wc, double wo, double f) {
	const double a = 1.0 - h * wc;
	const double kp = wc;
	const double beta1 = 2.0 * wo;
	const double beta2 = wo * wo;

	double e1 = 0.0;
	double e2 = -f;
	double weight = 1.0;
	double sum = 0.0;
	for (std::size_t j = 0; j < 20000; j++) {
		sum += std::abs(kp * e1 + e2) * weight;

		const double next1 = e1 + h * (e2 - beta1 * e1);
		const double next2 = e2 - h * beta2 * e1;
		e1 = next1;
		e2 = next2;
		weight /= a;
	}
	return sum;
}


// The run-end transient of CheckSecondOrderTracksWithDisturbance against its derived closed form (see the header). The discrete
// closed loop is p_K = -a^K (1 + K h wc / a) + F, with p = y - r and F the observer's forcing, |F| <= h^2 K a^(K-2) S, where S is the
// observer sum above. The check is in double only: at float the run-end error is the rounding of the type, larger than the bound.
void CheckSecondOrderRunEndIsEulerTransient() {
	using Loop = Control::Adrc<+[] {
		return Control::AdrcBuilder<double>()
			.SecondOrder()
			.InputGain(1.0)
			.Bandwidths(5.0, 20.0)
			.FixedRate(1000);
	}>;

	const double h = 1.0 / 1000.0;
	const double wc = 5.0;
	const double a = 1.0 - h * wc;
	const double disturbance = 2.0;
	const double reference = 1.0;
	const double wo = 20.0;
	const std::size_t ticks = 4000;

	Loop loop;
	loop.SetReference(reference);

	double y = 0.0;
	double yDot = 0.0;
	for (std::size_t tick = 0; tick < ticks; tick++) {
		const double u = loop.Resolve(y);
		const double yDotNext = yDot + h * (disturbance + u);
		y = y + h * yDot;
		yDot = yDotNext;
	}

	const double k = static_cast<double>(ticks);
	const double transient = std::pow(a, k) * (1.0 + k * h * wc / a);
	const double observerSum = SecondOrderObserverSum(h, wc, wo, disturbance);
	VHAL_CHECK(observerSum < 885.0);
	const double forcing = h * h * k * std::pow(a, k - 2.0) * observerSum;
	VHAL_CHECK(std::abs((y - reference) + transient) <= forcing);
}


// The run-end transient of CheckFirstOrderTracksWithDisturbance: p_K = -a^K + F with |F| <= h a^(K-1) S1, where S1 is the first-order
// observer sum above (double only, as above).
void CheckFirstOrderRunEndIsEulerTransient() {
	using Loop = Control::Adrc<+[] {
		return Control::AdrcBuilder<double>()
			.FirstOrder()
			.InputGain(2.0)
			.Bandwidths(5.0, 20.0)
			.FixedRate(1000);
	}>;

	const double h = 1.0 / 1000.0;
	const double wc = 5.0;
	const double a = 1.0 - h * wc;
	const double disturbance = 0.5;
	const double reference = 1.0;
	const double wo = 20.0;
	const std::size_t ticks = 3000;

	Loop loop;
	loop.SetReference(reference);

	double y = 0.0;
	for (std::size_t tick = 0; tick < ticks; tick++) {
		const double u = loop.Resolve(y);
		y = y + h * (disturbance + 2.0 * u);
	}

	const double k = static_cast<double>(ticks);
	const double transient = std::pow(a, k);
	const double observerSum = FirstOrderObserverSum(h, wc, wo, disturbance);
	VHAL_CHECK(observerSum < 89.0);
	const double forcing = h * std::pow(a, k - 1.0) * observerSum;
	VHAL_CHECK(std::abs((y - reference) + transient) <= forcing);
}


// The applied input of the saturated loop: the command is 25 at the first tick (kp = 5 times the error 10, over b0 = 2), so the first
// applied value is the upper limit exactly. Every later applied value is inside [-1, 1]: the clamp is an exact comparison, so the
// invariant is checked with no tolerance.
// Observer only. The plant is y' = f + b0 u with a constant f = 0.5 and b0 = 2, integrated with the tick's Euler step, and the block's
// applied input enters the plant (the error does not depend on it). The observer is first order with wo = 20 and h = 1e-3, so
// wo h = 0.02 and lambda = 1 - wo h = 0.98. Let e = z1 - y and eps = z2 - f. The plant and the observer give the Euler recurrence
//   e' = e + h (eps - 2 wo e),   eps' = eps - h wo^2 e,
// that is x' = (I + hA) x with A = [[-2 wo, 1], [-wo^2, 0]] (the characteristic polynomial is (s + wo)^2). Let M = A + wo I. Then
// M^2 = 0, so I + hA = lambda I + h M and, with t = n h after n ticks,
//   x_n = lambda^(n-1) (lambda x_0 + t M x_0),       eps_n = lambda^(n-1) (lambda eps_0 + t wo (eps_0 - wo e_0)).
// Since lambda is in (0, 1), lambda^(n-1) <= exp(-wo (n-1) h) = exp(wo h) exp(-wo t). Hence the envelope, for every n >= 1,
//   |eps_n| <= exp(wo h) exp(-wo t) (lambda |eps_0| + wo t |eps_0 - wo e_0|).
// The initial state is e_0 = -y0 = -0.3 and eps_0 = -f = -0.5 (z1 and z2 start at zero). The envelope is the exp(-wo t) decay of the
// observer, with the Euler step's lambda in place of exp(-wo h); it is an upper bound, so the check adds no tolerance beyond the rounding
// of the number type, and a wrong beta fails it (a halved beta2 gives a slow root near -5.9 instead of -20). The run is 500 ticks, 0.5 s.
template<typename T>
void CheckObserverErrorEnvelope() {
	using Loop = Control::Adrc<+[] {
		return Control::AdrcBuilder<T>()
			.FirstOrder()
			.InputGain(T(2))
			.Bandwidths(T(5), T(20))
			.FixedRate(1000);
	}>;

	const T h = T(1) / T(1000);
	const T wo = T(20);
	const T disturbance = T(0.5);
	const T y0 = T(0.3);
	const T lambda = T(1) - wo * h;
	const T growth = std::exp(wo * h);
	const T errorInitial = -y0;
	const T estimateInitial = -disturbance;
	const T lead = lambda * std::abs(estimateInitial);
	const T slope = std::abs(estimateInitial - wo * errorInitial);

	Loop loop;
	T y = y0;

	for (std::size_t tick = 1; tick <= 500; tick++) {
		const T u = loop.Resolve(y);
		y = y + h * (disturbance + T(2) * u);

		const T t = T(tick) * h;
		const T envelope = growth * std::exp(-wo * t) * (lead + wo * t * slope);
		VHAL_CHECK(std::abs(loop.Disturbance() - disturbance) <= envelope);
	}
}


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


// The first-order clamp holds the estimate z2 (the disturbance of y' = f + b0 u) in [-0.5, 0.5]. The plant has f = 2 and b0 = 2, and the
// unclamped estimate rises to 2, so it passes 0.5 at some tick; the clamped estimate is held at exactly 0.5 there and never leaves
// [-0.5, 0.5]. The run is 3 s, as in CheckFirstOrderTracksWithDisturbance.
template<typename T>
void CheckFirstOrderDisturbanceClamp() {
	using Loop = Control::Adrc<+[] {
		return Control::AdrcBuilder<T>()
			.FirstOrder()
			.InputGain(T(2))
			.Bandwidths(T(5), T(20))
			.DisturbanceClamp(T(0.5))
			.FixedRate(1000);
	}>;

	const T h = T(1) / T(1000);
	const T disturbance = T(2);
	Loop loop;
	loop.SetReference(T(1));

	T y = 0;
	T largest = 0;
	for (std::size_t tick = 0; tick < 3000; tick++) {
		const T u = loop.Resolve(y);
		VHAL_CHECK(loop.Disturbance() <= T(0.5));
		VHAL_CHECK(loop.Disturbance() >= T(-0.5));
		if (loop.Disturbance() > largest) {
			largest = loop.Disturbance();
		}
		y = y + h * (disturbance + T(2) * u);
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
	// The reciprocal 1 / b0 must fit too: b0 = 0.5 / max has the reciprocal 2 max, beyond the type. The old gain stays.
	VHAL_CHECK(refused.SetInputGain(T(0.5) / std::numeric_limits<T>::max()) == ResultStatus::outOfRange);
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


// The second order gain kp = wc^2 must fit the number type too. A wc whose square overflows is refused with outOfRange, and the old wc
// (5, so kp = 25) stays: with reference 1 and zero estimates the command is kp. The value 2 sqrt(max) fits the type, and its square is
// 4 max, which does not.
template<typename T>
void CheckSecondOrderBandwidthSquareRefused() {
	using Loop = Control::Adrc<+[] {
		return Control::AdrcBuilder<T>()
			.SecondOrder()
			.InputGain(T(1))
			.Bandwidths(T(5), T(20))
			.FixedRate(1000);
	}>;

	const T overflowingBandwidth = T(2) * std::sqrt(std::numeric_limits<T>::max());

	Loop loop;
	loop.SetReference(T(1));
	VHAL_CHECK(loop.SetControlBandwidth(overflowingBandwidth) == ResultStatus::outOfRange);
	VHAL_CHECK_NEAR(loop.Resolve(T(0)), T(25), Tolerance<T>());
}


// The observer is fed the applied input, after the output limits, and not the command. A first-order block with limits [-1, 1] and
// reference 10 and zero measurement saturates: the command is about 25 and the applied input is 1 on every tick. The observer's z2 is
// checked each tick against an independent recurrence fed with the applied input (the value Resolve returns), and a second recurrence
// fed with the command must end apart from it. The two observers share the measurement, so their errors differ only by the input and by
// the drift that it causes: the first tick moves c1 - z1 by 24 b0 h = 0.048, and from then on z2 - c2 = h wo^2 * sum_k (c1_k - z1_k), a sum
// over the ticks. The double probe of this recurrence gives z2 - c2 = 77.19 at the end of the 200 ticks (about 0.97 per tick for c1 - z1).
// The threshold 1e-2 is a regression marker far below that value: it flags that the command-fed observer and the applied-input observer
// have stopped separating, and it is not a derived bound.
template<typename T>
void CheckObserverFedAppliedInput() {
	using Loop = Control::Adrc<+[] {
		return Control::AdrcBuilder<T>()
			.FirstOrder()
			.InputGain(T(2))
			.Bandwidths(T(5), T(20))
			.OutputLimits(T(-1), T(1))
			.FixedRate(1000);
	}>;

	const T h = T(1) / T(1000);
	const T b0 = T(2);
	const T beta1 = T(2) * T(20);
	const T beta2 = T(20) * T(20);
	const T kp = T(5);
	const T reference = T(10);
	const T measurement = T(0);

	Loop loop;
	loop.SetReference(reference);
	T z1 = T(0);
	T z2 = T(0);
	T c1 = T(0);
	T c2 = T(0);
	for (int tick = 0; tick < 200; tick++) {
		const T commandFed = (kp * (reference - c1) - c2) / b0;
		const T command = (kp * (reference - z1) - z2) / b0;
		const T applied = loop.Resolve(measurement);
		VHAL_CHECK(applied == T(1));
		VHAL_CHECK(command > T(1));

		const T error = z1 - measurement;
		const T z1Next = z1 + h * (z2 + b0 * applied - beta1 * error);
		z2 = z2 + h * (-beta2 * error);
		z1 = z1Next;
		VHAL_CHECK_NEAR(loop.Disturbance(), z2, Tolerance<T>());

		const T commandError = c1 - measurement;
		const T c1Next = c1 + h * (c2 + b0 * commandFed - beta1 * commandError);
		c2 = c2 + h * (-beta2 * commandError);
		c1 = c1Next;
	}
	VHAL_CHECK(std::abs(z2 - c2) > T(1e-2));
}


// The input gain setter against the builder. The block built with InputGain(3) and the block built with InputGain(2) and then SetInputGain(3)
// are driven by the same plant (first order, f = 0.5, b0 = 3, reference 1). Each tick their commands must agree within the tolerance: the
// stored reciprocal of the setter's value is the value the builder stores, so the two blocks run the same operations. A zero or an
// infinity is refused and leaves the old gain. After 3 s the output is the reference (the transient is exp(-5 t), below 1e-6 at 3 s).
template<typename T>
void CheckInputGainSetterMatchesBuilder() {
	using Built = Control::Adrc<+[] {
		return Control::AdrcBuilder<T>()
			.FirstOrder()
			.InputGain(T(3))
			.Bandwidths(T(5), T(20))
			.FixedRate(1000);
	}>;
	using Set = Control::Adrc<+[] {
		return Control::AdrcBuilder<T>()
			.FirstOrder()
			.InputGain(T(2))
			.Bandwidths(T(5), T(20))
			.FixedRate(1000);
	}>;

	const T h = T(1) / T(1000);
	const T disturbance = T(0.5);
	const T plantGain = T(3);
	const T reference = T(1);

	Built built;
	Set set;
	built.SetReference(reference);
	set.SetReference(reference);
	VHAL_CHECK(set.SetInputGain(std::numeric_limits<T>::infinity()) == ResultStatus::invalidParameter);
	VHAL_CHECK(set.SetInputGain(T(0)) == ResultStatus::invalidParameter);
	VHAL_CHECK(set.SetInputGain(plantGain) == ResultStatus::ok);

	T y = 0;

	for (std::size_t tick = 0; tick < 3000; tick++) {
		const T uBuilt = built.Resolve(y);
		const T uSet = set.Resolve(y);

		VHAL_CHECK_NEAR(uSet, uBuilt, Tolerance<T>());
		y = y + h * (disturbance + plantGain * uBuilt);
	}

	VHAL_CHECK_NEAR(y, reference, Tolerance<T>());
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
	CheckSecondOrderRunEndIsEulerTransient();
	CheckFirstOrderRunEndIsEulerTransient();
	CheckObserverErrorEnvelope<float>();
	CheckObserverErrorEnvelope<double>();
	CheckOutputLimitsHold<float>();
	CheckOutputLimitsHold<double>();
	CheckOutputRateLimit<float>();
	CheckOutputRateLimit<double>();
	CheckDisturbanceClamp<float>();
	CheckDisturbanceClamp<double>();
	CheckFirstOrderDisturbanceClamp<float>();
	CheckFirstOrderDisturbanceClamp<double>();
	CheckLimitSetters<float>();
	CheckLimitSetters<double>();
	CheckRateSetters<float>();
	CheckRateSetters<double>();
	CheckObserverBandwidthSetter<float>();
	CheckObserverBandwidthSetter<double>();
	CheckControlAndGainSetters<float>();
	CheckControlAndGainSetters<double>();
	CheckSecondOrderBandwidthSquareRefused<float>();
	CheckSecondOrderBandwidthSquareRefused<double>();
	CheckInputGainSetterMatchesBuilder<float>();
	CheckInputGainSetterMatchesBuilder<double>();
	CheckObserverFedAppliedInput<float>();
	CheckObserverFedAppliedInput<double>();
	CheckResetAfterNaN<float>();
	CheckResetAfterNaN<double>();

	return VhalCheck::Finish("TestAdrc");
}
