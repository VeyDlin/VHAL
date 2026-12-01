#include <Utilities/Math/Estimation/Pll/Pll.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>


// The bounds of this test are derived before the run.
//
// Loop: 50 Hz natural frequency, damping 0.707, rate 10 kHz. wn = 2 pi 50 = 314.159 rad/s, wn^2 = 98696.04, Ts = 1e-4 s, and
// c = wn Ts = 0.0314159. The stability of the Euler error recurrence (the Jury conditions of lambda^2 + a1 lambda + a0) holds:
// a0 = 1 - 2 zeta c + c^2 = 0.956587 lies in (-1, 1), and |a1| = 2 - 2 zeta c = 1.955565 is below 1 + a0 = 1.956587, the margin
// being c^2 = 0.000987. The poles have modulus sqrt(a0) = 0.978, so 5000 ticks leave e^-111 of any transient.
//
// Ramp: the input 0.5 a t^2 with a = 1000 turns/s^2. The steady error is e = a / wn^2 = 0.01013212 turns, exact for this Euler
// scheme (the speed grows by a Ts per tick only when wn^2 e = a), and the steady speed is a k Ts + a Ts / 2 - 2 zeta wn e.
// Double bound: 1e-9 turns (the error is 0.0101 turns; the positions are at most 125 turns, so the rounding is about 1e-13).
// Float bound: 1e-4 turns over 1000 ticks, where the positions are at most 5 turns: one ulp is 4.8e-7, and the stable loop feeds
// a few ulp per tick into the error, so the bound is 1 percent of the steady error.
//
// Wrapped encoder: a ramp of 2 turns/s from 0.3 turns, measured as its fraction. The wrap of the error gives the short way
// round, so the error is zero in steady state; the transient from the start (error 0.3 turns) decays by e^-111 in 0.5 s.
// Double bound: 1e-6 turns after 0.5 s.


namespace {


constexpr double twoPi = 6.283185307179586476925286766559;


}


int main() {
	// The stability predicate: the loop above is stable, and the loop at 3 kHz natural frequency is not (c = 1.885 > 2 zeta).
	static_assert(Estimation::PllLoopStable(0.0314159, 0.707));
	static_assert(!Estimation::PllLoopStable(1.885, 0.707));
	VHAL_CHECK(Estimation::PllLoopStable(0.0314159, 0.707));
	VHAL_CHECK(!Estimation::PllLoopStable(1.885, 0.707));

	// The difference reduced to the half turn: whole turns of any count are removed, and a half turn maps to -1/2.
	VHAL_CHECK_NEAR(Estimation::WrapHalfTurn(0.7), -0.3, 1e-12);
	VHAL_CHECK_NEAR(Estimation::WrapHalfTurn(-0.7), 0.3, 1e-12);
	VHAL_CHECK_NEAR(Estimation::WrapHalfTurn(2.3), 0.3, 1e-12);
	VHAL_CHECK_NEAR(Estimation::WrapHalfTurn(-3.25), -0.25, 1e-12);
	VHAL_CHECK_NEAR(Estimation::WrapHalfTurn(0.25), 0.25, 1e-12);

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
			pll.Update(0.5 * acceleration * t * t);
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
			pll.Update(0.5 * acceleration * t * t);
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
		const float acceleration = 1000.0f;

		for (int k = 0; k < 1000; ++k) {
			const float t = static_cast<float>(k) * static_cast<float>(period);
			pll.Update(0.5f * acceleration * t * t);
		}

		const double steadyError = 1000.0 / (twoPi * 50.0 * twoPi * 50.0);
		VHAL_CHECK_NEAR(pll.Error(), steadyError, 1e-4);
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
				const double angleError = std::abs(pll.Angle() - thetaNext);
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
