#include <Utilities/Math/Control/SlidingMode/SuperTwisting.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <cstddef>
#include <limits>


// Host tests of the discrete super-twisting controller. The law and its gain condition are from Moreno and Osorio, "A Lyapunov
// approach to second-order sliding mode controllers and observers", CDC 2008, read as the page image of the paper: eq. (1) (the
// system), eqs. (2) to (5) (the Lyapunov function, the constants P and Q, the time bound), and Theorem 3, eqs. (6) and (7) (the
// perturbation bounds and the gain condition). The TAC 2012 paper of the same authors was not read, so the strict function of that
// paper is not used here.
//
// The sliding variable x1 = s and the integrator state x2 = z + d give the system of eq. (1) with k3 the sign gain. The API calls the
// sign gain k2, as the owner's page does; the source calls it k3. The derived special case of Theorem 3 for a perturbation bound L
// on the second channel (delta1 = 0, delta2 = L) is
//   k1 > 0,   k2 > 3 L + 2 L^2 / k1^2,
// which is eq. (7) with the delta1 terms set to zero: k2 > k1 (6 L + 4 (L / k1)^2) / (2 k1).
//
// The discrete law: u = -k1 sqrt(|s|) sign(s) + z, then z <- z - k2 sign(s) h, with h the period. The checks below are exact where the
// arithmetic is exact, and the convergence checks use a stated envelope (see the perturbed run) and the bound of eq. (5).


namespace {


using Smallest = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.Gains(1.0f, 0.5f)
		.FixedRate(1000);
}>;


using Largest = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.Perturbation(4.0f)
		.OutputLimits(-10.0f, 10.0f)
		.OutputRateLimit(100.0f)
		.FixedRate(1000);
}>;


// Given gains on the condition for L = 4: the boundary of k2 at k1 = 4 is 3 * 4 + 2 * 16 / 16 = 14. 14.14 is inside it, 1 percent above.
using OnCondition = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.Gains(4.0f, 14.14f)
		.Perturbation(4.0f)
		.FixedRate(1000);
}>;


// The perturbed double integrator. The plant is x' = v, v' = U + d(t), with d(t) = sin(4 t), so |d'| = |4 cos(4 t)| <= 4 = L. The sliding
// variable is s = v + x, and with U = w - v the controller's output w gives s' = w + d: the super-twisting channel of eq. (1) with
// rho2 = d' and rho1 = 0. The controller ticks at 1 kHz with its output held between ticks; the plant is stepped by explicit Euler in
// 100 substeps per tick.
//
// The stated envelope: once the run is in its sliding regime, |s| stays below 4 L h (h the period, 1 ms), so 0.016. This is an
// envelope stated before the run, not a derived bound; a failing run is reported, never widened. The envelope is checked from the
// first tick that holds it to the end of the run, and that tick must fall in the first 9 of 10 seconds, so the last second is steady.
struct PerturbedRun {
	int convergenceTick;
	double lastMagnitude;
};


template<typename Loop>
PerturbedRun RunPerturbed(Loop& loop, double envelope) {
	constexpr double tickSeconds = 1e-3;
	constexpr int substeps = 100;
	constexpr double step = tickSeconds / substeps;
	constexpr int ticks = 10000;
	constexpr double omega = 4.0;

	double x = 1.0;
	double v = 0.0;
	double t = 0.0;
	int lastOutside = -1;
	double lastMagnitude = 0.0;

	for (int tick = 0; tick <= ticks; tick++) {
		const double s = v + x;
		lastMagnitude = std::fabs(s);
		if (lastMagnitude > envelope) {
			lastOutside = tick;
		}
		if (tick == ticks) {
			break;
		}

		loop.SetSliding(static_cast<float>(s));
		const double w = static_cast<double>(loop.Resolve());
		const double input = w - v;
		for (int sub = 0; sub < substeps; sub++) {
			const double disturbance = std::sin(omega * t);
			const double vNext = v + step * (input + disturbance);
			x += step * v;
			v = vNext;
			t += step;
		}
	}

	return PerturbedRun{lastOutside + 1, lastMagnitude};
}


// The bound of eq. (5) with delta1 = 0 and delta2 = L: T = 2 V(x0)^(1/2) / gamma, with gamma = lambda_min(P)^(1/2) lambda_min(Q) / lambda_max(P),
// P = (1/2) [[4 k2 + k1^2, -k1], [-k1, 2]] from eq. (2) and Q = (k1/2) [[2 k2 + k1^2 - 2 L, *], [-(k1 + 2 L / k1), 1]] from Theorem 3.
// The state is x1 = s0 and x2 = z0 + d(0), with V(x) = 2 k2 |x1| + x2^2 / 2 + (k1 |x1|^(1/2) sign(x1) - x2)^2 / 2 (eq. 2).
struct SymmetricTwo {
	double p;
	double q;
	double r;
};


double LowestEigenvalue(SymmetricTwo m) {
	const double half = (m.p - m.r) / 2.0;
	return (m.p + m.r) / 2.0 - std::sqrt(half * half + m.q * m.q);
}


double HighestEigenvalue(SymmetricTwo m) {
	const double half = (m.p - m.r) / 2.0;
	return (m.p + m.r) / 2.0 + std::sqrt(half * half + m.q * m.q);
}


double ConvergenceBound(double k1, double k2, double bound, double x1, double x2) {
	const SymmetricTwo pMatrix{(4.0 * k2 + k1 * k1) / 2.0, -k1 / 2.0, 1.0};
	const double halfK1 = k1 / 2.0;
	const SymmetricTwo qMatrix{halfK1 * (2.0 * k2 + k1 * k1 - 2.0 * bound), halfK1 * (-(k1 + 2.0 * bound / k1)), halfK1};
	const double gamma = std::sqrt(LowestEigenvalue(pMatrix)) * LowestEigenvalue(qMatrix) / HighestEigenvalue(pMatrix);

	const double root = std::sqrt(std::fabs(x1));
	const double sign = x1 < 0.0 ? -1.0 : 1.0;
	const double term = k1 * root * sign - x2;
	const double lyapunov = 2.0 * k2 * std::fabs(x1) + x2 * x2 / 2.0 + term * term / 2.0;
	return 2.0 * std::sqrt(lyapunov) / gamma;
}


// The stated envelope and the bound, derived before the run. The run is ticks of 1 ms, and the last second must be steady.
constexpr double envelope = 4.0 * 4.0 * 1e-3;
constexpr int steadyFromTick = 9000;


void CheckExactSigns() {
	Smallest block;
	block.SetSliding(4.0f);
	VHAL_CHECK_NEAR(block.Resolve(), -2.0f, 1e-6f);

	block.SetSliding(-4.0f);
	VHAL_CHECK_NEAR(block.Resolve(), 1.9995f, 1e-5f);

	block.SetSliding(0.0f);
	VHAL_CHECK_NEAR(block.Resolve(), 0.0f, 1e-6f);
}


void CheckDoubleType() {
	using DoubleBlock = Control::SuperTwisting<+[] {
		return Control::SuperTwistingBuilder<double>()
			.Gains(1.0, 0.5)
			.FixedRate(1000);
	}>;
	DoubleBlock block;
	block.SetSliding(4.0);
	VHAL_CHECK_NEAR(block.Resolve(), -2.0, 1e-12);
}


void CheckLimitsAndRate() {
	Largest block;
	block.SetSliding(-100.0f);
	VHAL_CHECK_NEAR(block.Resolve(), 0.1f, 1e-6f);
	VHAL_CHECK_NEAR(block.Resolve(), 0.2f, 1e-6f);
}


void CheckRefusals() {
	Largest block;
	VHAL_CHECK(block.SetGains(4.0f, 13.86f) == ResultStatus::invalidParameter);
	VHAL_CHECK(block.SetGains(4.0f, 14.14f) == ResultStatus::ok);
	VHAL_CHECK(block.SetGains(-1.0f, 20.0f) == ResultStatus::invalidParameter);
	VHAL_CHECK(block.SetGains(0.0f, 20.0f) == ResultStatus::invalidParameter);
	VHAL_CHECK(block.SetGains(4.0, 1e300) == ResultStatus::outOfRange);
	VHAL_CHECK(block.SetOutputLimits(5.0f, -5.0f) == ResultStatus::invalidParameter);
	VHAL_CHECK(block.SetRateLimit(0.0f) == ResultStatus::invalidParameter);
	VHAL_CHECK(block.SetRateLimit(std::numeric_limits<float>::quiet_NaN()) == ResultStatus::invalidParameter);

	Smallest kept;
	VHAL_CHECK(kept.SetGains(0.0f, 2.0f) == ResultStatus::invalidParameter);
	VHAL_CHECK(kept.SetGains(3.0f, 0.0f) == ResultStatus::invalidParameter);
	kept.SetSliding(4.0f);
	VHAL_CHECK_NEAR(kept.Resolve(), -2.0f, 1e-6f);
}


void CheckNanAndReset() {
	Largest block;
	block.SetSliding(std::numeric_limits<float>::quiet_NaN());
	VHAL_CHECK(!(block.Resolve() == block.Resolve()));
	block.Reset();
	block.SetSliding(-100.0f);
	VHAL_CHECK_NEAR(block.Resolve(), 0.1f, 1e-6f);
}


void CheckConditionValue() {
	VHAL_CHECK_NEAR(Control::SuperTwistingDetail::SignGainBoundary<double>(4.0, 4.0), 14.0, 1e-12);
	VHAL_CHECK_NEAR(Control::SuperTwistingDetail::SignGainBoundary<double>(1.0, 0.0), 0.0, 1e-12);
}


// The convergence check: the run enters the envelope in the first 9 seconds and stays in it to the end, and the entry is before the
// bound of eq. (5). The bound is derived from the gains the block holds, not from the run.
template<typename Loop>
void CheckPerturbedConvergence(Loop& loop, double k1, double k2) {
	const PerturbedRun run = RunPerturbed(loop, envelope);
	const double entry = static_cast<double>(run.convergenceTick) * 1e-3;
	const double bound = ConvergenceBound(k1, k2, 4.0, 1.0, 0.0);
	VHAL_CHECK(run.convergenceTick <= steadyFromTick);
	VHAL_CHECK(entry <= bound);
}


void CheckOnConditionConverges() {
	OnCondition block;
	CheckPerturbedConvergence(block, 4.0, 14.14);
}


// The gains the builder computes from L alone (k1 = 2 sqrt(L), k2 = twice the boundary): 4 and 28 for L = 4. No limits here, because
// the bound of eq. (5) is for the law of eq. (1) without them.
using Computed = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.Perturbation(4.0f)
		.FixedRate(1000);
}>;


void CheckComputedGainsConverge() {
	Computed block;
	CheckPerturbedConvergence(block, 4.0, 28.0);
}


}


int main() {
	CheckExactSigns();
	CheckDoubleType();
	CheckLimitsAndRate();
	CheckRefusals();
	CheckNanAndReset();
	CheckConditionValue();
	CheckOnConditionConverges();
	CheckComputedGainsConverge();
	return VhalCheck::Finish("TestSuperTwisting");
}
