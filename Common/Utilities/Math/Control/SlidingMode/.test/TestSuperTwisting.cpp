#include <Utilities/Math/Control/SlidingMode/SuperTwisting.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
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
// sign gain k2; the source calls it k3. The derived special case of Theorem 3 for a perturbation bound L
// on the second channel (delta1 = 0, delta2 = L) is
//   k1 > 0,   k2 > 3 L + 2 L^2 / k1^2,
// which is eq. (7) with the delta1 terms set to zero: k2 > k1 (6 L + 4 (L / k1)^2) / (2 k1).
//
// The discrete law: u = -k1 sqrt(|s|) sign(s) + z, then z <- z - k2 sign(s) h, with h the period. The checks below are exact where the
// arithmetic is exact, and the convergence checks use a stated envelope and window (see the perturbed run).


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
// The envelope of a gain pair with sign gain k2 is (k2 + L) h, with h the period (1 ms) and L = 4: in one tick the integrator moves the
// sign term by k2 h, and the perturbation's rate bound adds L h, so the sliding variable moves by at most (k2 + L) h in a tick, and the
// steady residual of the discrete law is taken at that scale. A failing run is reported, never widened. The envelope is checked from the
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


// The matrices of the gain condition (Theorem 3) and the eigenvalues of a symmetric 2 x 2 matrix.
struct SymmetricTwo {
	double p;
	double q;
	double r;
};


double LowestEigenvalue(SymmetricTwo m) {
	const double half = (m.p - m.r) / 2.0;
	return (m.p + m.r) / 2.0 - std::sqrt(half * half + m.q * m.q);
}


// The Theorem 3 matrix Q of the gain condition, Q = (k1 / 2) [[2 k2 + k1^2 - 2 L, -(k1 + 2 L / k1)], [-(k1 + 2 L / k1), 1]]. The
// determinant of the bracket is (2 k2 + k1^2 - 2 L) - (k1 + 2 L / k1)^2 = 2 (k2 - 3 L - 2 L^2 / k1^2), so det Q = (k1^2 / 2) (k2 - boundary).
// At k1 = 4 and L = 4 that is 8 k2 - 112, and Q is positive definite exactly when k2 is above the boundary 14.
SymmetricTwo QMatrix(double k1, double k2, double bound) {
	const double halfK1 = k1 / 2.0;
	return SymmetricTwo{halfK1 * (2.0 * k2 + k1 * k1 - 2.0 * bound), halfK1 * (-(k1 + 2.0 * bound / k1)), halfK1};
}


// The envelope of the gain pair (see the perturbed run), derived before the run. The run is ticks of 1 ms, and the last second must be steady.
constexpr double perturbationBound = 4.0;
constexpr double perturbationPeriod = 1e-3;
constexpr int steadyFromTick = 9000;


constexpr double PerturbedEnvelope(double signGain) {
	return (signGain + perturbationBound) * perturbationPeriod;
}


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


// The integrator is not moved by the output limits. With gains (1, 0.5) and limits [-1, 1], a sliding variable of -100 gives the command
// 10 + z, held at 1 for every tick, and the integrator steps by k2 h = 0.0005 per tick. After 1000 such ticks z = 0.5 exactly, so with the
// sliding variable at zero the command is 0.5, inside the limits. An integrator frozen by the saturation would give 0 here.
void CheckIntegratorUnderSaturation() {
	using Clamped = Control::SuperTwisting<+[] {
		return Control::SuperTwistingBuilder<float>()
			.Gains(1.0f, 0.5f)
			.OutputLimits(-1.0f, 1.0f)
			.FixedRate(1000);
	}>;

	Clamped block;
	block.SetSliding(-100.0f);
	for (int tick = 0; tick < 1000; tick++) {
		VHAL_CHECK(block.Resolve() == 1.0f);
	}
	block.SetSliding(0.0f);
	// The float sum of 1000 steps of 0.0005 is within 1000 ulp of 0.5 (ulp of 0.5 is 6e-8), so 1e-4 is that rounding with its margin.
	VHAL_CHECK_NEAR(block.Resolve(), 0.5f, 1e-4f);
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


// A bound whose square overflows, but whose gains fit: L = 2 sqrt(max) has L^2 = 4 max beyond the type, while the computed sign gain
// 7 L is about 14 sqrt(max), within it. The block must build and tick with finite output on both ticks, so the boundary is evaluated
// without the square of L.
template<typename T>
void CheckPerturbationNearOverflow() {
	using Block = Control::SuperTwisting<+[] {
		return Control::SuperTwistingBuilder<T>()
			.Perturbation(T(2) * std::sqrt(std::numeric_limits<T>::max()))
			.FixedRate(1000);
	}>;

	Block block;
	block.SetSliding(T(1));
	VHAL_CHECK(std::isfinite(block.Resolve()));
	VHAL_CHECK(std::isfinite(block.Resolve()));
}


void CheckConditionValue() {
	VHAL_CHECK_NEAR(Control::SuperTwistingDetail::SignGainBoundary<double>(4.0, 4.0), 14.0, 1e-12);
	VHAL_CHECK_NEAR(Control::SuperTwistingDetail::SignGainBoundary<double>(1.0, 0.0), 0.0, 1e-12);
}


// Check 1, the quantity of Theorem 3: lambda_min(Q) > 0 on a grid of sign gains around the boundary. The sufficient condition of the
// theorem is positive definiteness of Q, so the grid has k2 = boundary (1 + e) with e on both sides, and the predicate must be true
// exactly when e > 0. The builder's refusal is pinned to the same quantity: 13.86 is refused, 14.14 is accepted.
bool QIsPositive(double k1, double k2, double bound) {
	return LowestEigenvalue(QMatrix(k1, k2, bound)) > 0.0;
}


void CheckQPositiveOnBoundary() {
	VHAL_CHECK(!QIsPositive(4.0, 13.86, 4.0));
	VHAL_CHECK(QIsPositive(4.0, 14.14, 4.0));

	const std::array<double, 4> k1s{1.0, 2.0, 4.0, 8.0};
	const std::array<double, 7> offsets{-0.05, -0.01, -0.001, 0.001, 0.01, 0.05, 0.5};
	for (const double k1 : k1s) {
		const double boundary = 3.0 * 4.0 + 2.0 * 4.0 * 4.0 / (k1 * k1);
		for (const double offset : offsets) {
			const double k2 = boundary * (1.0 + offset);
			VHAL_CHECK(QIsPositive(k1, k2, 4.0) == (offset > 0.0));
		}
	}
}


// Check 2, the decrease of V on the continuous model with no gamma. With xi1 = sqrt(|x1|) sign(x1) and xi2 = x2, the model
//   x1' = x2 - k1 xi1,   x2' = -k2 sign(x1) + rho,   |rho| <= L,
// gives (V of eq. (2) as coded above; the derivative was checked against a finite difference of V along the model)
//   Vdot = -(k1 / |xi1|) Q0 + rho (2 xi2 - k1 xi1),   Q0 = (k2 + k1^2 / 2) xi1^2 - k1 xi1 xi2 + xi2^2 / 2.
// The worst case over |rho| <= L is VdotMax = -(k1 / |xi1|) Q0 + L |2 xi2 - k1 xi1|, and the check is VdotMax <= 0 on the state grid.
// Derivation of the k2 threshold at k1 = 4 and L = 4: the condition is Q0 >= |xi1| |2 xi2 - 4 xi1|. Q0 and the right side are both
// quadratic and both even under (xi1, xi2) -> -(xi1, xi2), so scale to xi1 = 1 and write t = xi2. Then the condition is
//   t >= 2:  t^2 / 2 - 6 t + k2 + 12 >= 0, whose least value on t >= 2 is k2 - 6 at t = 6, so k2 >= 6;
//   t <  2:  t^2 / 2 - 2 t + k2 + 4 >= 0, whose least value on t < 2 is k2 + 2, so k2 >= 6 is not needed here.
// So the sign-free decrease holds for every state with x1 != 0 exactly when k2 >= 6 at L = 4, k1 = 4. The worst point below the
// threshold is xi1 = 1, xi2 = 6 (x1 = 1, x2 = 6), where VdotMax = -(4) (13.5 - 24 + 18) + 4 * 8 = 2 at k2 = 5.5.
// The limit x1 -> 0 with x2 != 0 is not on the grid. There Q0 -> xi2^2 / 2 > 0 and the first term goes to minus infinity as |xi1| goes to
// 0, while the second term stays finite, so VdotMax goes to minus infinity and the inequality holds in the limit. The origin has V = 0
// and is given VdotMax = 0.
double WorstDecrease(double k1, double k2, double bound, double x1, double x2) {
	if (x1 == 0.0) {
		return x2 == 0.0 ? 0.0 : -std::numeric_limits<double>::infinity();
	}
	const double root = std::sqrt(std::fabs(x1));
	const double xi1 = x1 < 0.0 ? -root : root;
	const double xi2 = x2;
	const double q0 = (k2 + k1 * k1 / 2.0) * xi1 * xi1 - k1 * xi1 * xi2 + xi2 * xi2 / 2.0;
	return -(k1 / std::fabs(xi1)) * q0 + bound * std::fabs(2.0 * xi2 - k1 * xi1);
}


constexpr std::array<double, 10> gridMagnitudes{0.001, 0.01, 0.1, 0.5, 1.0, 2.0, 4.0, 6.0, 8.0, 16.0};


// The state grid: the origin, and x1 = +-m with x2 = 0 or +-m', for m and m' in gridMagnitudes. It holds xi1 = 1, xi2 = 6 (x1 = 1, x2 = 6).
double WorstDecreaseOnGrid(double k1, double k2, double bound) {
	double worst = WorstDecrease(k1, k2, bound, 0.0, 0.0);
	for (const double magnitude : gridMagnitudes) {
		for (int sign1 = -1; sign1 <= 1; sign1 += 2) {
			const double x1 = sign1 * magnitude;
			worst = std::max(worst, WorstDecrease(k1, k2, bound, x1, 0.0));
			for (const double second : gridMagnitudes) {
				for (int sign2 = -1; sign2 <= 1; sign2 += 2) {
					worst = std::max(worst, WorstDecrease(k1, k2, bound, x1, sign2 * second));
				}
			}
		}
	}
	return worst;
}


void CheckSignFreeDecrease() {
	VHAL_CHECK(WorstDecreaseOnGrid(4.0, 14.14, 4.0) <= 0.0);
	VHAL_CHECK(WorstDecreaseOnGrid(4.0, 6.5, 4.0) <= 0.0);
	// Teeth: below the threshold of 6, a grid point has VdotMax > 0.
	VHAL_CHECK(WorstDecreaseOnGrid(4.0, 5.5, 4.0) > 0.0);
}


// The convergence check: the run enters the envelope in the first 9 seconds and stays in it to the end. This window is the only
// convergence check: the eq. (5) time bound is not compared with the entry, because at these gains it is far beyond the run.
template<typename Loop>
void CheckPerturbedConvergence(Loop& loop, double signGain) {
	const PerturbedRun run = RunPerturbed(loop, PerturbedEnvelope(signGain));
	VHAL_CHECK(run.convergenceTick <= steadyFromTick);
}


void CheckOnConditionConverges() {
	OnCondition block;
	CheckPerturbedConvergence(block, 14.14);
}


// The gains the builder computes from L alone (k1 = 2 sqrt(L), k2 = twice the boundary): 4 and 28 for L = 4. No limits here, so the
// run is the law of eq. (1) without them.
using Computed = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.Perturbation(4.0f)
		.FixedRate(1000);
}>;


void CheckComputedGainsConverge() {
	Computed block;
	CheckPerturbedConvergence(block, 28.0);
}


}


int main() {
	CheckExactSigns();
	CheckDoubleType();
	CheckLimitsAndRate();
	CheckIntegratorUnderSaturation();
	CheckRefusals();
	CheckNanAndReset();
	CheckConditionValue();
	CheckPerturbationNearOverflow<float>();
	CheckPerturbationNearOverflow<double>();
	CheckQPositiveOnBoundary();
	CheckSignFreeDecrease();
	CheckOnConditionConverges();
	CheckComputedGainsConverge();
	return VhalCheck::Finish("TestSuperTwisting");
}
