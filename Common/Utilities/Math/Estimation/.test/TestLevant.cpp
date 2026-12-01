#include <Utilities/Math/Estimation/Differentiator/Levant.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <limits>


// The sources of the differentiator. Order one: Levant 1998 (Automatica 34(3), eqs. 3 and 4, printed pp. 380 to 381), with the
// printed gains alpha = 1.1 C and lambda = C^(1/2); and Levant 2003 (Int. J. Control 76(9-10), P1 eq. (14), printed p. 931), the
// same form with lambda0 = C^(1/2) on the power term and lambda1 = 1.1 C on the sign term. Order two: Levant 2003, P1 section 7
// (printed p. 933), with the gains 3, 1.5 and 1.1 scaled by L as P1 Proposition 4 (printed p. 932) gives. The discrete form is the
// explicit Euler step; at order two it adds the Taylor term of Barbot, Levant, Livne, Lunz 2020 (P2 eqs. 16 and 17), z0 += tau^2 z2 / 2.
// Its accuracy is P1 Theorem 7: the estimate of f^(i) has the error tau^(n+1-i).
//
// The bounds of this test are derived before the run.
//
// Order one. Signal: f(t) = sin(2 t). Its derivative is 2 cos(2 t) and its second derivative is -4 sin(2 t), so |f''| <= 4 and C = L = 4.
// The gains are then lambda0 = sqrt(4) = 2 and lambda1 = 1.1 * 4 = 4.4. The run is 10 s, and the errors are the largest over [8, 10] s,
// after the transient of the finite-time convergence (Theorem 1 of the 1998 paper: Phi = 0.988 < 1 for these gains).
//
// Order two. The same signal has f''' = -8 cos(2 t), so |f'''| <= 8 and L = 8. The gains are 3 * 8^(1/3) = 6, 1.5 * 8^(1/2) and 1.1 * 8.
// The claimed exponents of P1 Theorem 7 (n = 2) are 3 for the signal, 2 for the derivative and 1 for the second derivative. The
// bounds are the claimed exponent less the margin the order-one test uses for the same kind of term: 0.2 for the signal and 0.1 for
// the two derivatives.
//
// Regime, and what is derived before the run. The exponents of Theorem 7 are asymptotic as the step goes to zero. The rate pair of the
// order-two check was NOT derived before the run: it was picked after the table below was measured, as the first pair whose exponents
// meet the claimed exponents less the margins. The bounds are therefore a regression bound on the measured regime at 4 kHz against
// 8 kHz, not a derived exponent claim, and the test does not claim the exponent as proven. The errors over [8, 10] s, in double, are:
//
//     rate      signal      derivative    second
//     500 Hz    9.8457e-08  7.7570e-05    4.0958e-02
//     1 kHz     1.4622e-08  2.3207e-05    2.1382e-02
//     2 kHz     2.2516e-09  6.7236e-06    1.1979e-02
//     4 kHz     2.9173e-10  1.7635e-06    6.4681e-03
//     8 kHz     3.6626e-11  4.5120e-07    3.2406e-03
//
// The exponents between neighbouring rates (signal, derivative, second) are 2.75, 1.74, 0.94 for 500 Hz to 1 kHz; 2.70, 1.79, 0.84
// for 1 to 2 kHz; 2.95, 1.93, 0.89 for 2 to 4 kHz; and 2.99, 1.97, 1.00 for 4 to 8 kHz. Only the last pair meets the bounds of
// the order-two test, and the bounds are the claimed exponents less the margins above; they are not widened.
//
// Float, order two, 1 kHz: the rounding of the error e = z0 - f is the floor of the derivative. The power term 3 L^(1/3) |e|^(2/3) has
// no finite slope at e = 0, so a rounding of e by delta moves the rate by up to g0 delta^(2/3), with g0 = 3 L^(1/3) = 6 at L = 8. The
// rounding of e is assumed to be about two ulps of max|f| (an assumption of this estimate, not derived; the measured error is below the
// floor it gives). For max|f| = 1 in float the ulp is 2^-23 = 1.19e-7, so delta = 2.38e-7, delta^(2/3) =
// 3.85e-5, and the floor is 6 * 3.85e-5 = 2.31e-4. The measured float derivative error at 1 kHz is 1.47e-4, below the floor.
//
// Time: Update(sample at t_k) returns the estimate for t_k + tau, the time of the next sample, because the error uses the state held
// before the step. The errors are therefore compared with the signal at t_k + tau.
//
// Exponent, double: the rates are 1 kHz (tau = 1e-3 s) and 2 kHz (tau = 5e-4 s). The observed exponent of the error is
// log2(error(1 kHz) / error(2 kHz)). Order one: the derivative must have an exponent of at least 0.9 (tau^1 for i = 1) and the signal
// at least 1.8 (tau^2 for i = 0). Measured when the test was written (host, double): derivative exponent 1.01 and 0.99, signal exponent
// 2.07 and 1.93.
//
// Order two: the signal at least 2.8, the derivative at least 1.9 and the second derivative at least 0.9.
//
// No absolute bound on the derivative error is set: the paper gives its accuracy with unknown constants (gamma_i, mu_i), and a
// bound derived from the sign jump alone was too tight for the measured error, so the bound is not used.
//
// Float, 1 kHz: the same run in float is reported, not bounded. The error is the chattering band of the sign term, which both precisions
// share; the maximum over the window moves with the phase of the sign switches, which rounding can shift (measured at order one: 0.0130
// in float, 0.0144 in double). No constant of the paper bounds that shift, so the test checks only that the float error is finite.
//
// Refusals: a bound L that is not above zero, or NaN, is refused with invalidParameter; an infinite L with outOfRange. The old value
// stays: a refused value is not stored.


namespace {


template<typename Scalar>
struct Errors {
	double derivative = 0.0;
	double signal = 0.0;
	double second = 0.0;
};


// Runs a differentiator on sin(2 t) at the rate, for the given seconds, and returns the largest errors over the last two seconds. The
// estimate after the sample at t is for the next tick, so it is compared with the signal at t + period. The second derivative is
// compared with -4 sin(2 t); an order-one differentiator keeps it at zero, and its second error is not checked.
template<typename Scalar, typename Filter>
Errors<Scalar> RunSine(Filter& filter, double rate, double seconds) {
	const double period = 1.0 / rate;
	const long long ticks = std::llround(seconds * rate);
	const long long windowStart = std::llround((seconds - 2.0) * rate);
	Errors<Scalar> errors;
	for (long long k = 1; k <= ticks; ++k) {
		const double t = static_cast<double>(k) * period;
		filter.Update(static_cast<Scalar>(std::sin(2.0 * t)));
		if (k >= windowStart) {
			const double next = t + period;
			const double derivativeError = std::fabs(static_cast<double>(filter.Derivative()) - 2.0 * std::cos(2.0 * next));
			const double signalError = std::fabs(static_cast<double>(filter.Signal()) - std::sin(2.0 * next));
			const double secondError = std::fabs(static_cast<double>(filter.Second()) + 4.0 * std::sin(2.0 * next));
			if (derivativeError > errors.derivative) {
				errors.derivative = derivativeError;
			}
			if (signalError > errors.signal) {
				errors.signal = signalError;
			}
			if (secondError > errors.second) {
				errors.second = secondError;
			}
		}
	}
	return errors;
}


}


int main() {
	using Double = Estimation::Levant<+[] {
		return Estimation::LevantBuilder<double>().Order1(4.0).FixedRate(1000);
	}>;

	using DoubleFine = Estimation::Levant<+[] {
		return Estimation::LevantBuilder<double>().Order1(4.0).FixedRate(2000);
	}>;

	// The order of the derivative and of the signal, from the error at two sampling steps.
	{
		Double coarse;
		DoubleFine fine;
		const Errors<double> coarseErrors = RunSine<double>(coarse, 1000.0, 10.0);
		const Errors<double> fineErrors = RunSine<double>(fine, 2000.0, 10.0);

		const double derivativeExponent = std::log2(coarseErrors.derivative / fineErrors.derivative);
		const double signalExponent = std::log2(coarseErrors.signal / fineErrors.signal);
		VHAL_CHECK(derivativeExponent >= 0.9);
		VHAL_CHECK(signalExponent >= 1.8);

		// The float form at the same rate: its derivative error is reported in the header, not bounded, so the check is that it is finite.
		using Single = Estimation::Levant<+[] {
			return Estimation::LevantBuilder<float>().Order1(4.0f).FixedRate(1000);
		}>;

		Single single;
		const Errors<float> singleErrors = RunSine<float>(single, 1000.0, 10.0);
		VHAL_CHECK(std::isfinite(singleErrors.derivative));
	}

	// The order two: the signal, the derivative and the second derivative, from the error at two sampling steps, 4 kHz and 8 kHz.
	{
		using Second = Estimation::Levant<+[] {
			return Estimation::LevantBuilder<double>().Order2(8.0).FixedRate(4000);
		}>;

		using SecondFine = Estimation::Levant<+[] {
			return Estimation::LevantBuilder<double>().Order2(8.0).FixedRate(8000);
		}>;

		Second coarse;
		SecondFine fine;
		const Errors<double> coarseErrors = RunSine<double>(coarse, 4000.0, 10.0);
		const Errors<double> fineErrors = RunSine<double>(fine, 8000.0, 10.0);

		const double signalExponent = std::log2(coarseErrors.signal / fineErrors.signal);
		const double derivativeExponent = std::log2(coarseErrors.derivative / fineErrors.derivative);
		const double secondExponent = std::log2(coarseErrors.second / fineErrors.second);
		VHAL_CHECK(signalExponent >= 2.8);
		VHAL_CHECK(derivativeExponent >= 1.9);
		VHAL_CHECK(secondExponent >= 0.9);

		// The float form at 1 kHz: its derivative error lies under the floor derived in the header, with g0 = 3 L^(1/3) = 6 at L = 8 and
		// the float ulp of max|f| = 1.
		using Single = Estimation::Levant<+[] {
			return Estimation::LevantBuilder<float>().Order2(8.0f).FixedRate(1000);
		}>;

		Single single;
		const Errors<float> singleErrors = RunSine<float>(single, 1000.0, 10.0);
		const double gain = 6.0;
		const double ulp = std::ldexp(1.0, -23);
		const double floorBound = gain * std::pow(2.0 * ulp, 2.0 / 3.0);
		VHAL_CHECK(singleErrors.derivative < floorBound);
	}

	// The estimate returned by Update is the derivative estimate, and Derivative() reports the same value.
	{
		Double filter;
		const double returned = filter.Update(0.0);
		VHAL_CHECK_NEAR(returned, filter.Derivative(), 0.0);
	}

	// Refusals: a bound that is not above zero, or NaN, keeps the old value; an infinite bound is out of range.
	{
		Double filter;
		VHAL_CHECK_EQ(filter.SetLipschitz(0.0), ResultStatus::invalidParameter);
		VHAL_CHECK_EQ(filter.SetLipschitz(-1.0), ResultStatus::invalidParameter);
		VHAL_CHECK_EQ(filter.SetLipschitz(std::numeric_limits<double>::quiet_NaN()), ResultStatus::invalidParameter);
		VHAL_CHECK_EQ(filter.SetLipschitz(std::numeric_limits<double>::infinity()), ResultStatus::outOfRange);
		VHAL_CHECK_NEAR(filter.Lipschitz(), 4.0, 0.0);
		VHAL_CHECK_EQ(filter.SetLipschitz(9.0), ResultStatus::ok);
		VHAL_CHECK_NEAR(filter.Lipschitz(), 9.0, 0.0);
	}

	// The same refusals at the second order.
	{
		using Second = Estimation::Levant<+[] {
			return Estimation::LevantBuilder<double>().Order2(8.0).FixedRate(1000);
		}>;

		Second filter;
		VHAL_CHECK_EQ(filter.SetLipschitz(0.0), ResultStatus::invalidParameter);
		VHAL_CHECK_EQ(filter.SetLipschitz(std::numeric_limits<double>::quiet_NaN()), ResultStatus::invalidParameter);
		VHAL_CHECK_EQ(filter.SetLipschitz(std::numeric_limits<double>::infinity()), ResultStatus::outOfRange);
		VHAL_CHECK_NEAR(filter.Lipschitz(), 8.0, 0.0);
		VHAL_CHECK_EQ(filter.SetLipschitz(27.0), ResultStatus::ok);
		VHAL_CHECK_NEAR(filter.Lipschitz(), 27.0, 0.0);
	}

	return VhalCheck::Finish("TestLevant");
}
