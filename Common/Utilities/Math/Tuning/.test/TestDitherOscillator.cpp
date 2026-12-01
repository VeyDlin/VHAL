#include <VHAL.h>
#include <Utilities/Math/Tuning/Extremum/Dither.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the dither oscillator, the sine of a dither of P ticks per cycle from the recurrence s[n+1] = c s[n] - s[n-1], with
// c = 2 cos(2 pi / P). The oscillator is restarted at every cycle with the exact start, so the error is the error of one cycle.
//
// Bound, derived before the run. Let u be the unit roundoff of the number type (2^-24 for float, 2^-53 for double) and |s| <= 1.
// The error e[n] of the computed sine at tick n of a cycle obeys e[n+1] = c e[n] - e[n-1] + delta[n], where delta[n] is the rounding of
// one step: the product c s[n] (its rounding 2u, and the rounding of the constant c, 2u), and the subtraction (u). So |delta[n]| <= 5u.
// The restart sets e[0] = 0 and e[-1] = the rounding of -sin(theta), at most u. The solution of the recurrence with the Chebyshev form
// U[m] = sin((m + 1) theta) / sin(theta) gives e[n] = sum over k < n of delta[k] U[n - 1 - k] plus a term of the restart. Since |U[m]| <=
// 1 / |sin theta| for every m, |e[n]| <= (5 P u + 2u) / |sin theta| for every tick of the cycle, and the restart does not add to it, so
// the bound holds in every cycle.
//   Float, P = 20: sin(18 degrees) = 0.309, so (100 + 2) * 2^-24 * ... = 102 * 5.96e-8 / 0.309 = 1.97e-5, and the test bound is 2e-5.
//   Double, P = 20: 102 * 1.11e-16 / 0.309 = 3.7e-14, and the test bound is 1e-13.
// The test runs 1000 cycles of P = 20, and reads the error against the exact sine in double, sin(2 pi n / P).
//
// A free-running recurrence (no restart) accumulates its rounding over the cycles, so its error is not bounded by the per-cycle bound.
// This test does not run a restart-free variant: the restart is the only reason the per-cycle bound holds, and the bound is the check.


namespace {


template<std::floating_point T>
double ErrorOverCycles(uint32 cycles) {
	Tuning::DitherOscillator<T, 20> oscillator;
	const double pi = 3.14159265358979323846;
	double worst = 0.0;
	for (uint32 cycle = 0; cycle < cycles; cycle = cycle + 1) {
		for (uint32 tick = 0; tick < 20; tick = tick + 1) {
			const double exact = std::sin(2.0 * pi * static_cast<double>(tick) / 20.0);
			const double computed = static_cast<double>(oscillator.Next());
			const double error = std::fabs(computed - exact);
			if (error > worst) {
				worst = error;
			}
		}
	}
	return worst;
}


void CheckFloatCycles() {
	VHAL_CHECK(ErrorOverCycles<float>(1000) <= 2e-5);
}


void CheckDoubleCycles() {
	VHAL_CHECK(ErrorOverCycles<double>(1000) <= 1e-13);
}


// The first tick of a cycle is zero, the second is the sine of one tick, and the cycle restarts with the phase.
void CheckPhaseAndStart() {
	Tuning::DitherOscillator<double, 4> oscillator;
	VHAL_CHECK(oscillator.Phase() == 0);
	VHAL_CHECK(oscillator.Next() == 0.0);
	VHAL_CHECK(oscillator.Phase() == 1);
	VHAL_CHECK(std::fabs(oscillator.Next() - 1.0) <= 1e-15);
	VHAL_CHECK(std::fabs(oscillator.Next()) <= 1e-15);
	VHAL_CHECK(std::fabs(oscillator.Next() + 1.0) <= 1e-15);
	VHAL_CHECK(oscillator.Phase() == 0);
	VHAL_CHECK(oscillator.Next() == 0.0);
}


}


int main() {
	CheckFloatCycles();
	CheckDoubleCycles();
	CheckPhaseAndStart();
	return VhalCheck::Finish("TestDitherOscillator");
}
