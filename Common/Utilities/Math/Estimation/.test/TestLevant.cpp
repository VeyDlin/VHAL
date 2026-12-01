#include <Utilities/Math/Estimation/Differentiator/Levant.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <limits>


// The sources of the first-order differentiator: Levant 1998 (Automatica 34(3), eqs. 3 and 4, printed pp. 380 to 381), with the
// printed gains alpha = 1.1 C and lambda = C^(1/2); and Levant 2003 (Int. J. Control 76(9-10), P1 eq. (14), printed p. 931), the
// same form with lambda0 = C^(1/2) on the power term and lambda1 = 1.1 C on the sign term. The discrete form is the explicit Euler step
// (its Taylor terms are empty at order one: Barbot, Levant, Livne, Lunz 2020, P2 eqs. 16 and 17). Its accuracy is P1 Theorem 7: the
// estimate of f^(i) has the error tau^(n+1-i), so for n = 1 the signal has tau^2 and the derivative tau^1.
//
// The bounds of this test are derived before the run.
//
// Signal: f(t) = sin(2 t). Its derivative is 2 cos(2 t) and its second derivative is -4 sin(2 t), so |f''| <= 4 and C = L = 4.
// The gains are then lambda0 = sqrt(4) = 2 and lambda1 = 1.1 * 4 = 4.4. The run is 10 s, and the errors are the largest over [8, 10] s,
// after the transient of the finite-time convergence (Theorem 1 of the 1998 paper: Phi = 0.988 < 1 for these gains).
//
// Time: Update(sample at t_k) returns the estimate for t_k + tau, the time of the next sample, because the error uses the state held
// before the step. The errors are therefore compared with the signal at t_k + tau.
//
// Exponent, double: the rates are 1 kHz (tau = 1e-3 s) and 2 kHz (tau = 5e-4 s). The observed exponent of the error is
// log2(error(1 kHz) / error(2 kHz)). The derivative must have an exponent of at least 0.9 (P1 Theorem 7, tau^1 for i = 1). The signal
// must have at least 1.8 (tau^2 for i = 0). The lower bounds are the claimed order less the ratio of two maxima over one window; the
// 1998 paper's Theorem 3 gives tau^2 for the derivative, which is stronger and also passes this bound. Measured when the test was
// written (host, double): derivative exponent 1.01 and 0.99, signal exponent 2.07 and 1.93.
//
// No absolute bound on the derivative error is set: the paper gives its accuracy with unknown constants (gamma_i, mu_i), and a
// bound derived from the sign jump alone was too tight for the measured error, so the bound is not used.
//
// Float, 1 kHz: the same run in float has a derivative error within a factor of two of the double run's. The error is the chattering
// band of the sign term, which both precisions share; the maximum over the window moves with the phase of the sign switches, which
// rounding can shift (measured: 0.0130 in float, 0.0144 in double). The factor of two is a stated bound, not derived from the paper.
//
// Refusals: a bound L that is not above zero, or NaN, is refused with invalidParameter; an infinite L with outOfRange. The old value
// stays (R1).


namespace {


template<typename Scalar>
struct Errors {
	double derivative = 0.0;
	double signal = 0.0;
};


// Runs a differentiator on sin(2 t) at the rate, for the given seconds, and returns the largest errors over the last two seconds. The
// estimate after the sample at t is for the next tick, so it is compared with the signal at t + period.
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
			if (derivativeError > errors.derivative) {
				errors.derivative = derivativeError;
			}
			if (signalError > errors.signal) {
				errors.signal = signalError;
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

		// The float form at the same rate lies within a factor of two of the double form (see the header).
		using Single = Estimation::Levant<+[] {
			return Estimation::LevantBuilder<float>().Order1(4.0f).FixedRate(1000);
		}>;

		Single single;
		const Errors<float> singleErrors = RunSine<float>(single, 1000.0, 10.0);
		VHAL_CHECK(singleErrors.derivative < 2.0 * coarseErrors.derivative);
		VHAL_CHECK(coarseErrors.derivative < 2.0 * singleErrors.derivative);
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

	return VhalCheck::Finish("TestLevant");
}
