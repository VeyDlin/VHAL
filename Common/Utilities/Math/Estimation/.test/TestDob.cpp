#include <Utilities/Math/Estimation/Disturbance/Dob.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>


// The bounds of this test are derived before the run.
//
// Plant: the nominal model itself, y' = -a y + b (u + d), with a = 10 1/s, b = 100, a sampling period Ts = 1e-4 s (rate 10 kHz), the
// Q time constant tq = 1e-3 s, and the input u = 0 with a step of the load d = 2 at the first tick. The plant is advanced by the Euler
// step y_k+1 = y_k + Ts (-a y_k + b (u_k + d_k)), so the observer's difference is exact:
//
//     ((y_k - y_k-1) / Ts + a y_k-1) / b - u_k-1 = d_k-1.
//
// The observer computes w_k = d_k-1 (the estimate lags the load by one tick) and filters it with the backward Euler low-pass
// Q(z) = (1 - r) / (1 - r z^-1), where r = 1 / (1 + c) and c = Ts / tq = 0.1. With the initial state at rest the step response is
//
//     first order:   E_k = d (1 - r^k)
//     second order:  E_k = d (1 - r^k - (1 - r) k r^k)     (stage 1 is d (1 - r^k), stage 2 adds the recurrence)
//
// Double bound: 1e-10 for both forms, which is the rounding of 300 ticks in double (about 1e-13).
//
// Continuous reference: the continuous low-pass of a step applied at the first tick (time Ts) has the response d (1 - exp(-(k-1) c))
// at t = k Ts. With delta = c - ln(1 + c), r^k = exp(-k c) exp(k delta) and 0 <= delta <= c^2 / 2, so
//
//     |E_k - d (1 - exp(-(k-1) c))| = d exp(-k c) |exp(c) - exp(k delta)| <= d exp(-k c) max(exp(c), exp(k c^2 / 2)).
//
// The bound is checked at every tick from 1 to 300. At k = 100 (10 ms, 10 time constants) it is 1.5e-4 for d = 2.
//
// Float: the observer's difference of two float outputs, at most 20 (the steady output b d / a), is in error by about two units in the
// last place, 2 ulp(20) = 3.8e-6. Times the rate 1e4 and divided by b = 100 this is 3.8e-4 in the estimate, and the plant's own rounding
// adds about the same. The bound is 1e-3, against the double closed form.
//
// Steady state: after 3000 ticks r^3000 is about 1e-125, so the estimate is the load to 1e-9 in double, for both orders.
//
// Refusals: a time constant of zero or less is invalidParameter, NaN is outOfRange (as the PLL), and a time constant below the sampling
// period is outOfRange. A nominal input gain of zero is invalidParameter. A refused value keeps the old one.


int main() {
	const double period = 1.0 / 10000.0;
	const double tq = 0.001;
	const double c = period / tq;
	const double keep = 1.0 / (1.0 + c);
	const double load = 2.0;

	// First order, double: the closed form, and the continuous bound at every tick.
	{
		using Observer = Estimation::Dob<+[] {
			return Estimation::DobBuilder<double>().Nominal(10.0, 100.0).QFilter(0.001).FixedRate(10000);
		}>;

		Observer dob;
		double y = 0.0;
		for (int k = 0; k <= 300; ++k) {
			const double estimate = dob.Update(y, 0.0);
			const double expected = load * (1.0 - std::pow(keep, k));
			VHAL_CHECK_NEAR(estimate, expected, 1e-10);
			if (k >= 1) {
				const double continuous = load * (1.0 - std::exp(-(k - 1) * c));
				const double bound = load * std::exp(-k * c) * std::fmax(std::exp(c), std::exp(k * c * c / 2.0));
				VHAL_CHECK(std::abs(estimate - continuous) <= bound);
			}
			y = y + period * (-10.0 * y + 100.0 * load);
		}
	}

	// Second order, double: the closed form.
	{
		using Observer = Estimation::Dob<+[] {
			return Estimation::DobBuilder<double>().Nominal(10.0, 100.0).QFilter(0.001, 2).FixedRate(10000);
		}>;

		Observer dob;
		double y = 0.0;
		for (int k = 0; k <= 300; ++k) {
			const double estimate = dob.Update(y, 0.0);
			const double power = std::pow(keep, k);
			const double expected = load * (1.0 - power - (1.0 - keep) * k * power);
			VHAL_CHECK_NEAR(estimate, expected, 1e-10);
			y = y + period * (-10.0 * y + 100.0 * load);
		}
	}

	// Steady state, both orders: the estimate is the load.
	{
		using First = Estimation::Dob<+[] {
			return Estimation::DobBuilder<double>().Nominal(10.0, 100.0).QFilter(0.001).FixedRate(10000);
		}>;
		using Second = Estimation::Dob<+[] {
			return Estimation::DobBuilder<double>().Nominal(10.0, 100.0).QFilter(0.001, 2).FixedRate(10000);
		}>;

		First first;
		Second second;
		double y = 0.0;
		double estimateFirst = 0.0;
		double estimateSecond = 0.0;
		for (int k = 0; k < 3000; ++k) {
			estimateFirst = first.Update(y, 0.0);
			estimateSecond = second.Update(y, 0.0);
			y = y + period * (-10.0 * y + 100.0 * load);
		}
		VHAL_CHECK_NEAR(estimateFirst, load, 1e-9);
		VHAL_CHECK_NEAR(estimateSecond, load, 1e-9);
	}

	// First order, float: the closed form in double, within the float bound.
	{
		using Observer = Estimation::Dob<+[] {
			return Estimation::DobBuilder<float>().Nominal(10.0f, 100.0f).QFilter(0.001f).FixedRate(10000);
		}>;

		Observer dob;
		float y = 0.0f;
		for (int k = 0; k <= 300; ++k) {
			const float estimate = dob.Update(y, 0.0f);
			const double expected = load * (1.0 - std::pow(keep, k));
			VHAL_CHECK_NEAR(static_cast<double>(estimate), expected, 1e-3);
			y = y + static_cast<float>(period) * (-10.0f * y + 100.0f * static_cast<float>(load));
		}
	}

	// Refused settings keep the old values.
	{
		using Observer = Estimation::Dob<+[] {
			return Estimation::DobBuilder<double>().Nominal(10.0, 100.0).QFilter(0.001).FixedRate(10000);
		}>;

		Observer dob;
		VHAL_CHECK_EQ(dob.SetQTimeConstant(0.0), ResultStatus::invalidParameter);
		VHAL_CHECK_EQ(dob.SetQTimeConstant(-1.0), ResultStatus::invalidParameter);
		VHAL_CHECK_EQ(dob.SetQTimeConstant(std::nan("")), ResultStatus::outOfRange);
		VHAL_CHECK_EQ(dob.SetQTimeConstant(period / 2.0), ResultStatus::outOfRange);
		VHAL_CHECK_NEAR(dob.TimeConstant(), 0.001, 0.0);

		VHAL_CHECK_EQ(dob.SetNominal(10.0, 0.0), ResultStatus::invalidParameter);
		VHAL_CHECK_NEAR(dob.Gain(), 10.0, 0.0);
		VHAL_CHECK_NEAR(dob.InputGain(), 100.0, 0.0);

		VHAL_CHECK_EQ(dob.SetQTimeConstant(0.002), ResultStatus::ok);
		VHAL_CHECK_NEAR(dob.TimeConstant(), 0.002, 0.0);
		VHAL_CHECK_EQ(dob.SetNominal(20.0, 100.0), ResultStatus::ok);
		VHAL_CHECK_NEAR(dob.Gain(), 20.0, 0.0);
	}

	return VhalCheck::Finish("TestDob");
}
