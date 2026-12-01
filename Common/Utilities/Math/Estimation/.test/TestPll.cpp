#include <Utilities/Math/Estimation/Pll/Pll.h>
#include <Utilities/Math/Turns.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>


// The bounds of this test are derived before the run.
//
// Loop: 50 Hz natural frequency, damping 0.707, rate 10 kHz. wn = 2 pi 50 = 314.159 rad/s, wn^2 = 98696.04, Ts = 1e-4 s, and
// c = wn Ts = 0.0314159. The stability rule of the loop holds: c < 2 zeta (1.414), c^2 - 4 zeta c + 4 > 0 and c^2 - 2 zeta c + 2 > 0
// (the derivation is on the block's page). The poles have modulus sqrt(a0) = 0.978, so 5000 ticks leave e^-111 of any transient.
//
// Ramp: the input 0.5 a t^2 with a = 1000 turns/s^2, taken as its fraction. The steady error is e = a / wn^2 = 0.01013212 turns, exact
// for this Euler scheme (the speed grows by a Ts per tick only when wn^2 e = a), and the steady speed is a k Ts + a Ts / 2 - 2 zeta wn e.
// Double bound: 1e-9 turns for the error and 1e-6 turns/s for the speed (the fraction is below 1, so the rounding is about 1e-16).
// Float bound: 1e-4 turns over 1000 ticks. A float in [0, 1) has a resolution of 2^-24 = 6e-8 turn, and the stable loop feeds a few
// such roundings per tick into the error, so the bound is about 1000 times the rounding.
//
// Constant speed: v = 1000 turns/s from the fraction 0.3, for 10^7 ticks, which is 10^6 turns. The loop has no steady error for a
// constant speed, so after the transient (50000 ticks, e^-111 at 5000 ticks, the transient is gone) the error is the float rounding:
// the bound is the short run's 1e-4 turns, and the angle is the fraction of the true angle to the same bound. The speed: the estimate
// is omega_k = v - (e_k+1 - e_k) / Ts - 2 zeta wn e_k, so with |e| <= 1e-4 turn the speed is within 2e-4 / Ts + 2 zeta wn 1e-4 =
// 2.0444 turns/s of v; the bound is 2.05 turns/s, and the test is the same bound for any run length. The angle must stay in [0, 1)
// at every tick: that is the property that a float angle over 10^6 turns keeps its resolution.
//
// Wrapped encoder: a ramp of 2 turns/s from 0.3 turns, measured as its fraction, from the estimate 0 with zero speed. The error
// is the short way round, and the transient (error 0.3 turns) decays by e^-111 in 5000 ticks.
// Double bound: 1e-6 turns after 5000 ticks.


namespace {


constexpr double twoPi = 6.283185307179586476925286766559;


}


int main() {
	// The stability predicate: the loop above is stable, and the loop at 3 kHz natural frequency is not (c = 1.885 > 2 zeta), nor is
	// the loop at 0.5 times the zeta-limit (c = 1.5 > 2 zeta), nor the undamped loop (zeta = 0, where c < 0 is needed).
	static_assert(Estimation::PllLoopStable(0.0314159, 0.707));
	static_assert(!Estimation::PllLoopStable(1.885, 0.707));
	static_assert(!Estimation::PllLoopStable(1.5, 0.707));
	static_assert(!Estimation::PllLoopStable(0.0314159, 0.0));
	VHAL_CHECK(Estimation::PllLoopStable(0.0314159, 0.707));
	VHAL_CHECK(!Estimation::PllLoopStable(1.885, 0.707));
	VHAL_CHECK(!Estimation::PllLoopStable(1.5, 0.707));
	VHAL_CHECK(!Estimation::PllLoopStable(0.0314159, 0.0));

	// The difference of two angles in turns, reduced to the half turn: whole turns of any count are removed.
	VHAL_CHECK_NEAR(Turns::WrapTurns(0.7), -0.3, 1e-12);
	VHAL_CHECK_NEAR(Turns::WrapTurns(-0.7), 0.3, 1e-12);
	VHAL_CHECK_NEAR(Turns::WrapTurns(0.25), 0.25, 1e-12);
	VHAL_CHECK_NEAR(Turns::WrapTurns(-0.25), -0.25, 1e-12);

	const double period = 1.0 / 10000.0;

	// The steady error of a ramp in speed, double: e = a / wn^2, and the steady speed.
	{
		using Filter = Estimation::Pll<+[] {
			return Estimation::PllBuilder<double>().Bandwidth(50.0, 0.707).FixedRate(10000);
		}>;

		Filter pll;
		const double acceleration = 1000.0;
		const double rateSquared = twoPi * 50.0 * twoPi * 50.0;

		for (int k = 0; k < 5000; ++k) {
			const double t = k * period;
			const double position = 0.5 * acceleration * t * t;
			pll.Update(position - std::floor(position));
		}

		const double steadyError = acceleration / rateSquared;
		const double steadySpeed = acceleration * 5000.0 * period + acceleration * period / 2.0 - 2.0 * 0.707 * std::sqrt(rateSquared) * steadyError;
		VHAL_CHECK_NEAR(pll.Error(), steadyError, 1e-9);
		VHAL_CHECK_NEAR(pll.Speed(), steadySpeed, 1e-6);
	}

	// The acceleration feedforward removes the steady error of the ramp, double.
	{
		using Filter = Estimation::Pll<+[] {
			return Estimation::PllBuilder<double>().Bandwidth(50.0, 0.707).FixedRate(10000).Feedforward();
		}>;

		Filter pll;
		const double acceleration = 1000.0;
		pll.SetFeedforward(acceleration);

		for (int k = 0; k < 5000; ++k) {
			const double t = k * period;
			const double position = 0.5 * acceleration * t * t;
			pll.Update(position - std::floor(position));
		}

		VHAL_CHECK_NEAR(pll.Error(), 0.0, 1e-9);
		VHAL_CHECK_NEAR(pll.Acceleration(), acceleration, 0.0);
	}

	// The steady error of the ramp in float, against the same closed form, after 1000 ticks.
	{
		using Filter = Estimation::Pll<+[] {
			return Estimation::PllBuilder<float>().Bandwidth(50.0f, 0.707f).FixedRate(10000);
		}>;

		Filter pll;

		for (int k = 0; k < 1000; ++k) {
			const double t = k * period;
			const double position = 0.5 * 1000.0 * t * t;
			pll.Update(static_cast<float>(position - std::floor(position)));
		}

		const double steadyError = 1000.0 / (twoPi * 50.0 * twoPi * 50.0);
		VHAL_CHECK_NEAR(pll.Error(), steadyError, 1e-4);
		VHAL_CHECK(pll.Angle() >= 0.0f && pll.Angle() < 1.0f);
	}

	// Constant speed for 10^6 turns in float: the angle is the fraction of the true angle, and it stays in [0, 1) at every tick.
	{
		using Filter = Estimation::Pll<+[] {
			return Estimation::PllBuilder<float>().Bandwidth(50.0f, 0.707f).FixedRate(10000);
		}>;

		// The estimate starts on the true speed: a loop of 50 Hz pulls in a speed offset of about its own bandwidth, so a start at zero
		// speed (an offset of 1000 turns/s) cycle-slips and never settles. That is the loop's acquisition range, not the wrap.
		Filter pll;
		const double speed = 1000.0;
		pll.Reset(0.3f, static_cast<float>(speed));
		const int ticks = 10000000;
		const int settled = 50000;
		double maxError = 0.0;
		double maxSpeedError = 0.0;
		bool inRange = true;

		for (int k = 0; k < ticks; ++k) {
			const double theta = 0.3 + speed * (k * period);
			const double thetaNext = 0.3 + speed * ((k + 1) * period);
			pll.Update(static_cast<float>(theta - std::floor(theta)));

			inRange = inRange && pll.Angle() >= 0.0f && pll.Angle() < 1.0f;
			if (k >= settled) {
				const double fractionNext = thetaNext - std::floor(thetaNext);
				const double angleError = std::abs(Turns::WrapTurns(static_cast<double>(pll.Angle()) - fractionNext));
				const double speedError = std::abs(static_cast<double>(pll.Speed()) - speed);
				maxError = angleError > maxError ? angleError : maxError;
				maxSpeedError = speedError > maxSpeedError ? speedError : maxSpeedError;
			}
		}

		VHAL_CHECK(inRange);
		VHAL_CHECK(maxError < 1e-4);
		VHAL_CHECK(maxSpeedError < 2.05);
	}

	// A wrapped encoder: the measured angle is the fraction of a ramp of 2 turns/s, so the error is wrapped to the short way round.
	{
		using Filter = Estimation::Pll<+[] {
			return Estimation::PllBuilder<double>().Bandwidth(50.0, 0.707).FixedRate(10000);
		}>;

		Filter pll;
		pll.Reset(0.0, 0.0);
		double maxError = 0.0;
		double maxSpeedError = 0.0;

		for (int k = 0; k < 20000; ++k) {
			const double theta = 0.3 + 2.0 * (k * period);
			const double measured = theta - std::floor(theta);
			pll.Update(measured);

			const double thetaNext = 0.3 + 2.0 * ((k + 1) * period);
			if (k >= 5000) {
				const double angleError = std::abs(Turns::WrapTurns(pll.Angle() - (thetaNext - std::floor(thetaNext))));
				const double speedError = std::abs(pll.Speed() - 2.0);
				maxError = angleError > maxError ? angleError : maxError;
				maxSpeedError = speedError > maxSpeedError ? speedError : maxSpeedError;
			}
		}

		VHAL_CHECK(maxError < 1e-6);
		VHAL_CHECK(maxSpeedError < 1e-6);
	}

	// A refused setting keeps the old value: a zero natural frequency, and a bandwidth whose loop is unstable at 10 kHz.
	{
		using Filter = Estimation::Pll<+[] {
			return Estimation::PllBuilder<double>().Bandwidth(50.0, 0.707).FixedRate(10000).Feedforward();
		}>;

		Filter pll;
		const double before = pll.NaturalRate();

		VHAL_CHECK_EQ(pll.SetBandwidth(0.0, 0.707), ResultStatus::invalidParameter);
		VHAL_CHECK_NEAR(pll.NaturalRate(), before, 0.0);
		VHAL_CHECK_EQ(pll.SetBandwidth(3000.0, 0.707), ResultStatus::invalidParameter);
		VHAL_CHECK_NEAR(pll.NaturalRate(), before, 0.0);
		VHAL_CHECK_NEAR(pll.Damping(), 0.707, 0.0);

		VHAL_CHECK_EQ(pll.SetBandwidth(500.0, 0.707), ResultStatus::ok);
		VHAL_CHECK_NEAR(pll.NaturalRate(), twoPi * 500.0, 1e-9);
	}

	// A value that does not fit the type is outOfRange, and a NaN too, as for the feedforward; the old bandwidth stays.
	{
		using Single = Estimation::Pll<+[] {
			return Estimation::PllBuilder<float>().Bandwidth(50.0f, 0.707f).FixedRate(10000);
		}>;

		Single pll;
		const float before = pll.NaturalRate();
		VHAL_CHECK_EQ(pll.SetBandwidth(1e300, 0.707), ResultStatus::outOfRange);
		VHAL_CHECK_EQ(pll.SetBandwidth(std::nan(""), 0.707), ResultStatus::outOfRange);
		VHAL_CHECK_NEAR(pll.NaturalRate(), before, 0.0);
	}

	// A reset angle of any finite value is wrapped into [0, 1) turns by its whole-turn part: 2.5 gives 0.5, -1.5 gives 0.5 and -0.25 gives
	// 0.75 (the truncating conversion takes the whole turns, and a negative fraction gains one turn). Derived before the run: these are
	// exact in double. A float of 1e9 turns is a whole number of turns, so it wraps to 0, which is in [0, 1). A NaN or an infinite angle
	// or speed is refused with outOfRange, and the old state stays.
	{
		using Filter = Estimation::Pll<+[] {
			return Estimation::PllBuilder<double>().Bandwidth(50.0, 0.707).FixedRate(10000);
		}>;

		Filter pll;
		VHAL_CHECK_EQ(pll.Reset(0.25, 0.0), ResultStatus::ok);
		VHAL_CHECK_NEAR(pll.Angle(), 0.25, 0.0);
		VHAL_CHECK_EQ(pll.Reset(2.5, 0.0), ResultStatus::ok);
		VHAL_CHECK_NEAR(pll.Angle(), 0.5, 0.0);
		VHAL_CHECK_EQ(pll.Reset(-1.5, 2.0), ResultStatus::ok);
		VHAL_CHECK_NEAR(pll.Angle(), 0.5, 0.0);
		VHAL_CHECK_NEAR(pll.Speed(), 2.0, 0.0);
		VHAL_CHECK_EQ(pll.Reset(-0.25, 0.0), ResultStatus::ok);
		VHAL_CHECK_NEAR(pll.Angle(), 0.75, 0.0);
		VHAL_CHECK_EQ(pll.Reset(1.5, 0.0), ResultStatus::ok);
		VHAL_CHECK_NEAR(pll.Angle(), 0.5, 0.0);

		VHAL_CHECK_EQ(pll.Reset(std::nan(""), 0.0), ResultStatus::outOfRange);
		VHAL_CHECK_NEAR(pll.Angle(), 0.5, 0.0);
		VHAL_CHECK_EQ(pll.Reset(0.25, std::nan("")), ResultStatus::outOfRange);
		VHAL_CHECK_NEAR(pll.Angle(), 0.5, 0.0);
		VHAL_CHECK_EQ(pll.Reset(std::numeric_limits<double>::infinity(), 0.0), ResultStatus::outOfRange);
		VHAL_CHECK_NEAR(pll.Angle(), 0.5, 0.0);
	}

	// Float: a large whole-turn angle wraps into [0, 1), and a fraction of a large float keeps its resolution where the float has one.
	{
		using Single = Estimation::Pll<+[] {
			return Estimation::PllBuilder<float>().Bandwidth(50.0f, 0.707f).FixedRate(10000);
		}>;

		Single pll;
		VHAL_CHECK_EQ(pll.Reset(1e9f, 0.0f), ResultStatus::ok);
		VHAL_CHECK(pll.Angle() >= 0.0f && pll.Angle() < 1.0f);
		VHAL_CHECK_EQ(pll.Reset(-3.75f, 0.0f), ResultStatus::ok);
		VHAL_CHECK_NEAR(pll.Angle(), 0.25f, 0.0f);
		VHAL_CHECK_EQ(pll.Reset(std::numeric_limits<float>::quiet_NaN(), 0.0f), ResultStatus::outOfRange);
		VHAL_CHECK_NEAR(pll.Angle(), 0.25f, 0.0f);
	}

	// A feedforward value that is not a number is refused and the old value is kept.
	{
		using Filter = Estimation::Pll<+[] {
			return Estimation::PllBuilder<double>().Bandwidth(50.0, 0.707).FixedRate(10000).Feedforward();
		}>;

		Filter pll;
		VHAL_CHECK_EQ(pll.SetFeedforward(5.0), ResultStatus::ok);
		VHAL_CHECK_EQ(pll.SetFeedforward(std::nan("")), ResultStatus::outOfRange);
		VHAL_CHECK_NEAR(pll.Acceleration(), 5.0, 0.0);
	}

	return VhalCheck::Finish("TestPll");
}
