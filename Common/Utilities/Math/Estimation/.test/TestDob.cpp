#include <Utilities/Math/Estimation/Disturbance/Dob.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Math/Simulation/Mechanics/Loads.h>
#include <Utilities/Math/Simulation/Mechanics/Rotor.h>
#include <Utilities/Math/Simulation/Motors/TorqueSource.h>
#include <Utilities/Math/Simulation/Plant.h>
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

	// Closed loop on the rotor. The plant is a Rotor (J = 1e-3 kg m^2, viscous b = 0.1 N m s/rad) driven by a TorqueSource at 0 N m,
	// and it starts at rest, the state the observer starts from. The observer's nominal model is the rotor's own: a = b / J = 100 1/s
	// and the input gain 1 / J = 1000. The rotor equation J w' = Te - tau - b w is y' = -a y + b (u + d) with u = Te and d = -tau, so
	// the observer's estimate is -tau. At the start of the first period the load steps from 0 to tau = 0.2 N m, so d steps to D = -0.2.
	// The speed then goes to -2 rad/s with the time constant 1 / a.
	//
	// Envelope, derived before the run. Over period j, the rotor's exact relation gives the observer's input
	//
	//     w_j = (mean of d over the period) + (a / b) (y_{j-1} - ybar_j),  ybar_j the mean of y over the period.
	//
	// The mean of d is D after the step. The mismatch epsilon_j = (a / b) (y_{j-1} - ybar_j) satisfies |y(t) - y_{j-1}| <= Ts max|y'| on
	// the period. After the step y' = -a (y + 2) with y(0) = 0, so |y'| <= a * 2 = b |tau| = 200 and |epsilon_j| <= a Ts |tau| = 2e-3.
	// The filter is a convex combination with weights r and 1 - r, so its error is at most the largest |epsilon_j|. The filter of D has
	// the closed form D (1 - r^j), and the first block bounds it against the continuous reference. The envelope is
	//
	//     |E_j - D (1 - exp(-(j-1) c))| <= |D| exp(-j c) max(exp(c), exp(j c^2 / 2)) + a Ts |tau|,   c = Ts / tq = 0.1,
	//
	// for j = 1 to 3000. The speed settles with |y'| <= 200 exp(-100 t), so at t = 0.3 s (3000 periods) the mismatch is below 1e-15, and
	// the estimate equals D to 1e-9.
	{
		using Loop = Simulation::Plant<+[] {
			return Simulation::PlantBuilder<double>()
				.Add<Simulation::Rotor>()
					.Inertia(1.0e-3)
					.Viscous(0.1)
				.Add<Simulation::TorqueSource>()
					.Command(0.0)
				.Add<Simulation::ConstantLoad>()
					.Torque(0.0)
				.Substeps(20);
		}>;

		using Observer = Estimation::Dob<+[] {
			return Estimation::DobBuilder<double>().Nominal(100.0, 1000.0).QFilter(0.001).FixedRate(10000);
		}>;

		const double period = 1.0e-4;
		const double load = 0.2;
		const double disturbance = -load;
		const double c = period / 0.001;
		const double mismatch = 100.0 * period * load;

		Loop plant;
		Observer dob;
		double estimate = 0.0;
		for (int j = 1; j <= 3000; ++j) {
			if (j == 1) {
				plant.Get<Simulation::ConstantLoad>().SetTorque(load);
			}
			plant.Advance(period);
			estimate = dob.Update(plant.Get<Simulation::Rotor>().Speed(), plant.Get<Simulation::TorqueSource>().Command());
			const double continuous = disturbance * (1.0 - std::exp(-(j - 1) * c));
			const double bound = std::abs(disturbance) * std::exp(-j * c) * std::fmax(std::exp(c), std::exp(j * c * c / 2.0)) + mismatch;
			VHAL_CHECK(std::abs(estimate - continuous) <= bound);
		}

		VHAL_CHECK_NEAR(estimate, disturbance, 1e-9);
	}

	// A small time constant in float: the coefficient add = c / (1 + c) is exact to the rounding of c, so the estimate of a unit
	// disturbance is c / (1 + c) to a relative 1e-4. Derived before the run: c = 1e-5, the float rounding of c is 6e-8 relative and the
	// disturbance of the input is within 1e-7 of 1; the form 1 - keep would be off by the rounding of 1 + c, about 6e-8 absolute, which
	// is 0.6 percent of add, and the bound excludes that.
	{
		using Observer = Estimation::Dob<+[] {
			return Estimation::DobBuilder<float>().Nominal(1.0f, 1.0f).QFilter(10.0f).FixedRate(10000);
		}>;

		Observer observer;
		observer.Update(0.0f, 0.0f);
		const float estimate = observer.Update(1e-4f, 0.0f);
		const double exact = 1e-5 / (1.0 + 1e-5);
		VHAL_CHECK(std::abs(static_cast<double>(estimate) - exact) < 1e-4 * exact);
	}

	// A tick whose disturbance overflows in float (an output step of 2e35 at 10 kHz) is skipped: the observer returns the held estimate,
	// the last finite one, and keeps its state and its previous sample. The reference observer sees the same sequence without the overflow
	// tick. Derived before the run: the overflow tick returns the reference's second estimate, and the tick after it equals the
	// reference's third estimate, exactly, because the state and the previous sample are the same in both.
	{
		using Observer = Estimation::Dob<+[] {
			return Estimation::DobBuilder<float>().Nominal(1.0f, 1.0f).QFilter(10.0f).FixedRate(10000);
		}>;

		Observer observer;
		Observer reference;
		observer.Update(0.0f, 0.0f);
		reference.Update(0.0f, 0.0f);
		const float held = observer.Update(1e-4f, 0.0f);
		const float referenceSecond = reference.Update(1e-4f, 0.0f);
		VHAL_CHECK_NEAR(held, referenceSecond, 0.0f);
		VHAL_CHECK(held != 0.0f);

		const float skipped = observer.Update(2e35f, 0.0f);
		VHAL_CHECK(std::isfinite(skipped));
		VHAL_CHECK_NEAR(skipped, held, 0.0f);

		const float continued = observer.Update(0.0f, 0.0f);
		const float referenceThird = reference.Update(0.0f, 0.0f);
		VHAL_CHECK(std::isfinite(continued));
		VHAL_CHECK_NEAR(continued, referenceThird, 0.0f);
	}

	// A skipped first tick returns zero, the held estimate of a fresh observer, and Reset clears the held estimate with the state.
	{
		using Observer = Estimation::Dob<+[] {
			return Estimation::DobBuilder<float>().Nominal(1.0f, 1.0f).QFilter(10.0f).FixedRate(10000);
		}>;

		Observer observer;
		VHAL_CHECK_NEAR(observer.Update(2e35f, 0.0f), 0.0f, 0.0f);
		observer.Update(0.0f, 0.0f);
		observer.Update(1e-4f, 0.0f);
		observer.Reset();
		VHAL_CHECK_NEAR(observer.Update(2e35f, 0.0f), 0.0f, 0.0f);
	}

	// A tick whose command is not a finite number is skipped like a non-finite disturbance: a NaN command stored as the previous sample would
	// make every later disturbance NaN, and the observer would hold for good. The reference sees the same sequence without the NaN tick.
	{
		using Observer = Estimation::Dob<+[] {
			return Estimation::DobBuilder<float>().Nominal(1.0f, 1.0f).QFilter(10.0f).FixedRate(10000);
		}>;

		Observer observer;
		Observer reference;
		observer.Update(0.0f, 0.0f);
		reference.Update(0.0f, 0.0f);
		const float skipped = observer.Update(1e-4f, std::nanf(""));
		VHAL_CHECK(std::isfinite(skipped));
		VHAL_CHECK_NEAR(skipped, 0.0f, 0.0f);

		const float second = observer.Update(2e-4f, 0.0f);
		const float referenceSecond = reference.Update(2e-4f, 0.0f);
		VHAL_CHECK(std::isfinite(second));
		VHAL_CHECK_NEAR(second, referenceSecond, 0.0f);

		const float third = observer.Update(3e-4f, 0.0f);
		const float referenceThird = reference.Update(3e-4f, 0.0f);
		VHAL_CHECK(std::isfinite(third));
		VHAL_CHECK_NEAR(third, referenceThird, 0.0f);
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

		// A denormal input gain is finite and not zero, but its reciprocal overflows, so the estimate would be infinite: it is refused.
		VHAL_CHECK_EQ(dob.SetNominal(10.0, 1e-310), ResultStatus::outOfRange);
		VHAL_CHECK_NEAR(dob.Gain(), 10.0, 0.0);
		VHAL_CHECK_NEAR(dob.InputGain(), 100.0, 0.0);

		VHAL_CHECK_EQ(dob.SetQTimeConstant(0.002), ResultStatus::ok);
		VHAL_CHECK_NEAR(dob.TimeConstant(), 0.002, 0.0);
		VHAL_CHECK_EQ(dob.SetNominal(20.0, 100.0), ResultStatus::ok);
		VHAL_CHECK_NEAR(dob.Gain(), 20.0, 0.0);
	}

	return VhalCheck::Finish("TestDob");
}
