#include <Utilities/Math/Estimation/Pll/Pll.h>
#include <Utilities/Math/Simulation/Angles.h>
#include <Utilities/Math/Simulation/Mechanics/Rotor.h>
#include <Utilities/Math/Simulation/Motors/TorqueSource.h>
#include <Utilities/Math/Simulation/Plant.h>
#include <Utilities/Math/Simulation/Sensors/Encoder.h>
#include <Utilities/Math/Turns.h>
#include <VhalCheck.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numbers>


// The bound of this test is derived before the run.
//
// Loop. The PLL of TestPll (50 Hz, damping zeta = 0.707, rate 10 kHz, so Ts = 1e-4 s and wn = 2 pi 50 rad/s) is closed on an encoder of N
// counts per turn, which the plant's Rotor drives at a constant 50 turns/s: the rotor's torque is b w0 with the viscous b = 0.1 N m s/rad,
// so the rotor's derivative is zero to the rounding of the product, and the true angle is a ramp. The encoder counts floor(theta N) of the
// angle at the end of each period, so the measurement is z_k = theta_k + q_k, where q_k (wrapped to the half cycle) lies in (-1/N, 0]. The
// PLL is reset to the rotor's angle and speed at t_1, so its error at the first tick is zero.
//
// Error recurrence. With x_k = theta_k - theta_hat_k and y_k = v - omega_hat_k (v the true speed, in turns/s), the PLL update (Pll.h) gives
//
//     x_k+1 = x_k + Ts y_k - 2 zeta c e_k,     y_k+1 = y_k - Ts wn^2 e_k,     e_k = x_k + q_k,     c = wn Ts.
//
// Taking z-transforms of these with X, Y, E and Q: Y = -Ts wn^2 E / (z - 1), and (z - 1) X = Ts Y - 2 zeta c E, so E = X + Q gives
//
//     X(z) / Q(z) = G(z) = -(2 zeta c z + c^2 - 2 zeta c) / P(z),    P(z) = z^2 + a1 z + a0,
//     a1 = -(2 - 2 zeta c),    a0 = 1 - 2 zeta c + c^2.
//
// The loop starts at rest in the error (x_0 = y_0 = 0), so x_k is the convolution of h with q: x_k = sum_j h_(k-j) q_j. The impulse response
// has h_0 = 0 and
//
//     h_1 = -2 zeta c,    h_2 = -(c^2 - 2 zeta c) - a1 h_1,    h_k = -a1 h_k-1 - a0 h_k-2  (k >= 3).
//
// Bound on the impulse response. The poles are complex, since a1^2 < 4 a0 (a1^2 = 3.8243, 4 a0 = 3.8263 for these values), with modulus
// rho = sqrt(a0) = 0.978 and argument theta, cos theta = -a1 / (2 rho). The recurrence is homogeneous from k = 3 on, so the sequence
// h_1, h_2, ... has the closed form h_k = rho^(k-1) (A cos((k-1) theta) + B sin((k-1) theta)) for k >= 1, with A = h_1 and
// B = (h_2 / rho - A cos theta) / sin theta. Then for every k >= 1
//
//     |h_k| <= R rho^(k-1),    R = sqrt(A^2 + B^2).
//
// The l1 norm L = sum_k |h_k| is bounded by the sum of the first K = 2000 terms (computed by the recurrence) plus the tail
// R rho^(K-1) / (1 - rho), which is below 1e-19 at K = 2000 because rho^K = exp(-44.4). The terms are nearly A rho^(k-1) cos((k-1) theta),
// so the absolute sum is larger than the sum of the signed terms: the cosine changes sign at about k = 70, and the absolute values of the
// terms after it still count.
//
// Bound on the error. Each |q_j| < 1/N, so |x_k| <= L / N for every tick. The steady error is not a transient: it is the response of the
// loop to the sawtooth of the truncation, and the bound holds at every tick, not only in the steady state.
//
// Rounding of the true speed. The rotor's torque is the product b w0 in double, so its acceleration is a rounding of about 1e-12 rad/s^2,
// which is a true acceleration of about 6e-13 turns/s^2. A ramp acceleration a adds e = a / wn^2 to the steady error, about 6e-18 turns,
// so it is far below the bound and is not added to it.
//
// Bound for this run: N = 2048 counts, 5000 ticks (0.5 s, 25 turns). The test prints the bound, the measured maximum |x_k| and their ratio,
// and it requires the measured error to be below the bound and above zero (the encoder's quantization is in the loop).
//
// Teeth. A PLL with the wrong sign on the damping term (x_k+1 with +2 zeta c e_k) has poles outside the unit circle, and a PLL with the
// speed term scaled by a wrong wn^2 does not match the bound's loop. Either one grows the error past the bound.


namespace {


constexpr double ts = 1.0e-4;
constexpr double naturalRate = 2.0 * std::numbers::pi * 50.0;
constexpr double damping = 0.707;
constexpr double speedTurns = 50.0;
constexpr std::uint32_t countsPerTurn = 2048;
constexpr int ticks = 5000;
constexpr int terms = 2000;


using Plant = Simulation::Plant<+[] {
	return Simulation::PlantBuilder<double>()
		.Add<Simulation::Rotor>()
			.Inertia(1.0e-3)
			.Viscous(0.1)
			.InitialSpeed(2.0 * std::numbers::pi * speedTurns)
		.Add<Simulation::TorqueSource>()
			.Command(0.1 * 2.0 * std::numbers::pi * speedTurns)
		.Add<Simulation::Encoder>()
			.Counts(countsPerTurn)
		.Substeps(20);
}>;


using Filter = Estimation::Pll<+[] {
	return Estimation::PllBuilder<double>().Bandwidth(50.0, damping).FixedRate(10000);
}>;


// The bound on the error from the impulse response of the loop, derived in the comment above.
double ErrorBound() {
	const double c = ts * naturalRate;
	const double twoZetaC = 2.0 * damping * c;
	const double a1 = -(2.0 - twoZetaC);
	const double a0 = 1.0 - twoZetaC + c * c;
	const double rho = std::sqrt(a0);
	const double cosTheta = -a1 / (2.0 * rho);
	const double sinTheta = std::sqrt(1.0 - cosTheta * cosTheta);
	const double h1 = -twoZetaC;
	const double h2 = -(c * c - twoZetaC) - a1 * h1;
	const double cosineAmplitude = h1;
	const double sineAmplitude = (h2 / rho - cosineAmplitude * cosTheta) / sinTheta;
	const double radius = std::sqrt(cosineAmplitude * cosineAmplitude + sineAmplitude * sineAmplitude);

	double impulseNorm = 0.0;
	double older = 0.0;
	double newer = 0.0;
	for (int k = 1; k < terms; ++k) {
		double h = 0.0;
		if (k == 1) {
			h = h1;
		} else if (k == 2) {
			h = h2;
		} else {
			h = -a1 * newer - a0 * older;
		}
		impulseNorm += std::abs(h);
		older = newer;
		newer = h;
	}

	const double tail = radius * std::pow(rho, terms - 1) / (1.0 - rho);
	return (impulseNorm + tail) / static_cast<double>(countsPerTurn);
}


}


int main() {
	const double bound = ErrorBound();

	Plant plant;
	Filter pll;
	plant.Advance(ts);
	pll.Reset(Simulation::WrapAngle(plant.Get<Simulation::Rotor>().ThetaM()) / (2.0 * std::numbers::pi), speedTurns);

	double maxError = 0.0;
	for (int k = 1; k <= ticks; ++k) {
		const double measured = static_cast<double>(plant.Get<Simulation::Encoder>().Counts()) / static_cast<double>(countsPerTurn);
		const double trueAngle = Simulation::WrapAngle(plant.Get<Simulation::Rotor>().ThetaM()) / (2.0 * std::numbers::pi);
		const double angleError = Turns::WrapTurns(trueAngle - pll.Angle());
		maxError = std::max(maxError, std::abs(angleError));
		pll.Update(measured);
		plant.Advance(ts);
	}

	std::printf("PLL on encoder: bound %.6e turns, measured %.6e turns, bound / measured %.2f\n", bound, maxError, bound / maxError);
	VHAL_CHECK(maxError <= bound);
	VHAL_CHECK(maxError > 0.0);

	return VhalCheck::Finish("TestPllEncoder");
}
