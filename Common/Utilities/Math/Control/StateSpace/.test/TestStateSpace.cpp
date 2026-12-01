#include <Utilities/Math/Control/StateSpace/StateSpace.h>
#include <Utilities/Math/Control/StateSpace/StateSpaceBuilder.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>


// Host tests of the discrete state-space block. The expected values are the hand recurrences written in each check, in double.
// Bounds, for float (unit roundoff u = 2^-24, about 6e-8). Every value in these tests has magnitude at most 2, so one rounding is at
// most 2u, about 1.2e-7. One element of a step, x_i = sum_j A_ij x_j + sum_k B_ik u_k, has N + M products and N + M - 1 sums, so at most
// 2 (N + M) - 1 roundings: 5 for the double integrator (N = 2, M = 1), 3 for the one-state system and 7 for the closed loop with two
// states and one input. The error e of the recurrence obeys e[k+1] <= ||A||_inf e[k] + r, with r the roundings of one step. The
// worst test is the double integrator, with ||A||_inf = 2 over three steps: r = 5 * 1.2e-7 = 6e-7, and the sum r (1 + 2 + 4) is
// 4.2e-6, which is below the float tolerance of 5e-6. The closed-loop tests have ||A - B K||_inf = 0.6 and values at most 1, so their
// bound is below 1e-6. For double the unit roundoff is 2^-53 and the same counts give about 1e-15; the checks use 1e-12.


namespace {


template<typename T>
constexpr T Tolerance() {
	if constexpr (std::is_same_v<T, float>) {
		return T(5e-6);
	} else {
		return T(1e-12);
	}
}


// A one-state system: x[k+1] = 0.9 x[k] + 0.1 u[k], y = C x + D u, with the output of the state before the step.
// With u = 1 from rest: x = 0, 0.1, 0.19, 0.271, 0.3439, so y = C x = x before each step: 0, 0.1, 0.19, 0.271.
template<typename T>
void CheckOneState() {
	using Plant = Control::StateSpace<+[] {
		return Control::StateSpaceBuilder<T>()
			.System(Matrix<1, 1, T>{{T(0.9)}}, Matrix<1, 1, T>{{T(0.1)}}, Matrix<1, 1, T>{{T(1)}}, Matrix<1, 1, T>{{T(0)}})
			.FixedRate(1000);
	}>;

	Plant plant;
	VHAL_CHECK_NEAR(plant.Update(T(1)), T(0), Tolerance<T>());
	VHAL_CHECK_NEAR(plant.Update(T(1)), T(0.1), Tolerance<T>());
	VHAL_CHECK_NEAR(plant.Update(T(1)), T(0.19), Tolerance<T>());
	VHAL_CHECK_NEAR(plant.Update(T(1)), T(0.271), Tolerance<T>());
}


// A double integrator with a feedthrough: A = [1 1; 0 1], B = [0; 1], C = [1 0], D = 1. From rest with u = 1: the states before
// each step are (0, 0), (0, 1), (1, 2), so y = C x + D u gives 1, 1, 2. The column overload is the same step as the scalar one.
// The feedthrough shows at the first step: the output is D u with the state still at rest.
template<typename T>
void CheckDoubleIntegrator() {
	using Plant = Control::StateSpace<+[] {
		return Control::StateSpaceBuilder<T>()
			.System(Matrix<2, 2, T>{{T(1), T(1), T(0), T(1)}}, Matrix<2, 1, T>{{T(0), T(1)}}, Matrix<1, 2, T>{{T(1), T(0)}},
				Matrix<1, 1, T>{{T(1)}})
			.FixedRate(1000);
	}>;

	Plant plant;
	ColumnVector<1, T> input{};
	input(0, 0) = T(1);
	VHAL_CHECK_NEAR(plant.Update(input)(0, 0), T(1), Tolerance<T>());
	VHAL_CHECK_NEAR(plant.Update(T(1)), T(1), Tolerance<T>());
	VHAL_CHECK_NEAR(plant.Update(T(1)), T(2), Tolerance<T>());
}


// The closed loop with state feedback and a reference gain: A = [0.5 0.1; 0 0.8], B = [0; 1], K = [0.2 0.5], Nbar = 0.3, r = 1.
// The control law is u = Nbar r - K xhat. The estimate is the state here, from rest:
// u0 = 0.3, x1 = (0, 0.3); u1 = 0.3 - 0.15 = 0.15, x2 = (0.03, 0.39); u2 = 0.3 - 0.201 = 0.099, x3 = (0.054, 0.411).
// Update takes the same steps with the output of the state before each step: C x0 = 0, C x1 = 0, C x2 = 0.03, C x3 = 0.054.
template<typename T>
void CheckFeedbackAndReference() {
	using Loop = Control::StateSpace<+[] {
		return Control::StateSpaceBuilder<T>()
			.System(Matrix<2, 2, T>{{T(0.5), T(0.1), T(0), T(0.8)}}, Matrix<2, 1, T>{{T(0), T(1)}}, Matrix<1, 2, T>{{T(1), T(0)}},
				Matrix<1, 1, T>{{T(0)}})
			.StateFeedback(Matrix<1, 2, T>{{T(0.2), T(0.5)}})
			.Reference(Matrix<1, 1, T>{{T(0.3)}})
			.FixedRate(1000);
	}>;

	Loop loop;
	ColumnVector<2, T> rest{};
	ColumnVector<2, T> second{};
	second(0, 0) = T(0.03);
	second(1, 0) = T(0.39);
	ColumnVector<1, T> reference{};
	reference(0, 0) = T(1);

	VHAL_CHECK_NEAR(loop.Control(reference, rest)(0, 0), T(0.3), Tolerance<T>());
	VHAL_CHECK_NEAR(loop.Control(reference, second)(0, 0), T(0.099), Tolerance<T>());

	ColumnVector<1, T> u0{};
	u0(0, 0) = T(0.3);
	VHAL_CHECK_NEAR(loop.Update(u0)(0, 0), T(0), Tolerance<T>());

	ColumnVector<1, T> u1{};
	u1(0, 0) = T(0.15);
	VHAL_CHECK_NEAR(loop.Update(u1)(0, 0), T(0), Tolerance<T>());

	ColumnVector<1, T> u2{};
	u2(0, 0) = T(0.099);
	VHAL_CHECK_NEAR(loop.Update(u2)(0, 0), T(0.03), Tolerance<T>());

	ColumnVector<1, T> u3{};
	u3(0, 0) = T(0.0837);
	VHAL_CHECK_NEAR(loop.Update(u3)(0, 0), T(0.054), Tolerance<T>());
}


// Feedback alone is u = -K xhat, with the same K: for xhat = (0.03, 0.39) it is -0.201.
template<typename T>
void CheckFeedbackOnly() {
	using Loop = Control::StateSpace<+[] {
		return Control::StateSpaceBuilder<T>()
			.System(Matrix<2, 2, T>{{T(0.5), T(0.1), T(0), T(0.8)}}, Matrix<2, 1, T>{{T(0), T(1)}}, Matrix<1, 2, T>{{T(1), T(0)}},
				Matrix<1, 1, T>{{T(0)}})
			.StateFeedback(Matrix<1, 2, T>{{T(0.2), T(0.5)}})
			.FixedRate(1000);
	}>;

	Loop loop;
	ColumnVector<2, T> estimate{};
	estimate(0, 0) = T(0.03);
	estimate(1, 0) = T(0.39);
	VHAL_CHECK_NEAR(loop.Control(estimate)(0, 0), T(-0.201), Tolerance<T>());
}


// The reference alone is the feedforward u = Nbar r, with no feedback. Nbar = [[2, 1], [0, 3]] and r = (1, 2) give (2 + 2, 0 + 6) = (4, 6).
// A transposed Nbar would give (2, 7), so the orientation is checked too.
template<typename T>
void CheckReferenceOnly() {
	using Loop = Control::StateSpace<+[] {
		return Control::StateSpaceBuilder<T>()
			.System(Matrix<2, 2, T>{{T(1), T(0), T(0), T(1)}}, Matrix<2, 2, T>{{T(1), T(0), T(0), T(1)}},
				Matrix<2, 2, T>{{T(1), T(0), T(0), T(1)}}, Matrix<2, 2, T>{{T(0), T(0), T(0), T(0)}})
			.Reference(Matrix<2, 2, T>{{T(2), T(1), T(0), T(3)}})
			.FixedRate(1000);
	}>;

	Loop loop;
	ColumnVector<2, T> target{};
	target(0, 0) = T(1);
	target(1, 0) = T(2);
	const ColumnVector<2, T> input = loop.Control(target);
	VHAL_CHECK_NEAR(input(0, 0), T(4), Tolerance<T>());
	VHAL_CHECK_NEAR(input(1, 0), T(6), Tolerance<T>());
}


// The gains change at run time. A value that is not finite is refused with invalidParameter and the old gains stay.
template<typename T>
void CheckGainSetters() {
	using Loop = Control::StateSpace<+[] {
		return Control::StateSpaceBuilder<T>()
			.System(Matrix<2, 2, T>{{T(0.5), T(0.1), T(0), T(0.8)}}, Matrix<2, 1, T>{{T(0), T(1)}}, Matrix<1, 2, T>{{T(1), T(0)}},
				Matrix<1, 1, T>{{T(0)}})
			.StateFeedback(Matrix<1, 2, T>{{T(0.2), T(0.5)}})
			.Reference(Matrix<1, 1, T>{{T(0.3)}})
			.FixedRate(1000);
	}>;

	Loop loop;
	ColumnVector<2, T> estimate{};
	estimate(0, 0) = T(0.03);
	estimate(1, 0) = T(0.39);
	ColumnVector<1, T> reference{};
	reference(0, 0) = T(1);

	Matrix<1, 2, T> finiteGain{{T(0.1), T(0.4)}};
	VHAL_CHECK(loop.SetGains(finiteGain) == ResultStatus::ok);
	VHAL_CHECK_NEAR(loop.Control(reference, estimate)(0, 0), T(0.3) - T(0.1) * T(0.03) - T(0.4) * T(0.39), Tolerance<T>());

	Matrix<1, 2, T> notANumber{{std::numeric_limits<T>::quiet_NaN(), T(0.4)}};
	VHAL_CHECK(loop.SetGains(notANumber) == ResultStatus::invalidParameter);
	Matrix<1, 2, T> infinite{{T(0.1), std::numeric_limits<T>::infinity()}};
	VHAL_CHECK(loop.SetGains(infinite) == ResultStatus::invalidParameter);
	VHAL_CHECK_NEAR(loop.Control(reference, estimate)(0, 0), T(0.3) - T(0.1) * T(0.03) - T(0.4) * T(0.39), Tolerance<T>());

	VHAL_CHECK(loop.SetReferenceGain(Matrix<1, 1, T>{{T(0.5)}}) == ResultStatus::ok);
	VHAL_CHECK_NEAR(loop.Control(reference, estimate)(0, 0), T(0.5) - T(0.1) * T(0.03) - T(0.4) * T(0.39), Tolerance<T>());
	VHAL_CHECK(loop.SetReferenceGain(Matrix<1, 1, T>{{std::numeric_limits<T>::quiet_NaN()}}) == ResultStatus::invalidParameter);
	VHAL_CHECK_NEAR(loop.Control(reference, estimate)(0, 0), T(0.5) - T(0.1) * T(0.03) - T(0.4) * T(0.39), Tolerance<T>());
}


// The closed loop of CheckFeedbackAndReference, run for 120 ticks with the input from Control() rather than typed values. The test keeps
// its own true state x and steps it with x = A x + B u. Each tick the block's output must equal C x (C = [1 0], D = 0). The closed-loop
// matrix A - B K = [0.5 0.1; -0.2 0.3] has trace 0.8 and determinant 0.17, so its eigenvalues are 0.4 +- 0.1i, of modulus sqrt(0.17) =
// 0.41, and the transient after 120 ticks is below 1e-40. The steady state solves x = (A - B K) x + B Nbar r with r = 1: x2 = 0.3 / 0.74
// and x1 = 0.2 x2, so C x = 3 / 37. A sign error in Control (u = +K x) gives A + B K, with trace 1.8 and an eigenvalue near 1.32, and
// the output would not reach 3 / 37. The bound is the float tolerance, which the closed-loop part of the derivation at the top covers.
template<typename T>
void CheckClosedLoopSteadyState() {
	using Loop = Control::StateSpace<+[] {
		return Control::StateSpaceBuilder<T>()
			.System(Matrix<2, 2, T>{{T(0.5), T(0.1), T(0), T(0.8)}}, Matrix<2, 1, T>{{T(0), T(1)}}, Matrix<1, 2, T>{{T(1), T(0)}},
				Matrix<1, 1, T>{{T(0)}})
			.StateFeedback(Matrix<1, 2, T>{{T(0.2), T(0.5)}})
			.Reference(Matrix<1, 1, T>{{T(0.3)}})
			.FixedRate(1000);
	}>;

	Loop loop;
	ColumnVector<1, T> reference{};
	reference(0, 0) = T(1);
	ColumnVector<2, T> x{};

	for (std::size_t tick = 0; tick < 120; tick++) {
		const ColumnVector<1, T> u = loop.Control(reference, x);
		VHAL_CHECK_NEAR(loop.Update(u)(0, 0), x(0, 0), Tolerance<T>());

		ColumnVector<2, T> next{};
		next(0, 0) = T(0.5) * x(0, 0) + T(0.1) * x(1, 0);
		next(1, 0) = T(0.8) * x(1, 0) + u(0, 0);
		x = next;
	}

	VHAL_CHECK_NEAR(x(0, 0), T(3) / T(37), Tolerance<T>());
}


// A NaN input makes the state NaN, and the next output is NaN too. Reset returns the state to rest, so the run from rest after Reset is the
// run of CheckOneState: 0, 0.1, 0.19, 0.271, and the gains and the matrices are kept.
template<typename T>
void CheckResetAfterNaN() {
	using Plant = Control::StateSpace<+[] {
		return Control::StateSpaceBuilder<T>()
			.System(Matrix<1, 1, T>{{T(0.9)}}, Matrix<1, 1, T>{{T(0.1)}}, Matrix<1, 1, T>{{T(1)}}, Matrix<1, 1, T>{{T(0)}})
			.FixedRate(1000);
	}>;

	Plant plant;
	static_cast<void>(plant.Update(std::numeric_limits<T>::quiet_NaN()));
	VHAL_CHECK(std::isnan(plant.Update(T(1))));
	plant.Reset();
	VHAL_CHECK_NEAR(plant.Update(T(1)), T(0), Tolerance<T>());
	VHAL_CHECK_NEAR(plant.Update(T(1)), T(0.1), Tolerance<T>());
	VHAL_CHECK_NEAR(plant.Update(T(1)), T(0.19), Tolerance<T>());
	VHAL_CHECK_NEAR(plant.Update(T(1)), T(0.271), Tolerance<T>());
}

// The discrete LQR regulator, in the form named here: the difference Riccati recursion for u = -K x (the state is the estimate, and there is
// no reference), with Q = I and R = 1, solved in double from P = Q by 5000 sweeps of
//   P <- Q + A' P A - A' P B (R + B' P B)^-1 B' P A,      K = (R + B' P B)^-1 B' P A.
// The plant is the zero-order hold of the double integrator with h = 0.1: A = [1 h; 0 1], B = [h^2 / 2; h], C = [1 0], D = 0. No external
// gains are used: the regulator is derived here. The gains are solved in the test and set into the block with SetGains, so the block is
// run with the regulator that the test derives.
//
// Three checks. (1) The recursion has converged: the largest change of P in the last sweep is below 1e-12. (2) The closed loop A - B K has
// both eigenvalues inside the unit circle, from the trace and the determinant of its 2 by 2 matrix. (3) The cost identity: with the stage cost
// x'Qx + u'Ru, the sum over 200 ticks of the stage cost plus the terminal x_N' P x_N equals x_0' P x_0. For any u, the Riccati recursion gives
//   x_{k+1}' P x_{k+1} + x_k' Q x_k + u_k' R u_k = x_k' P x_k + (u_k + K x_k)' (R + B' P B) (u_k + K x_k),
// and the last term is zero for u = -K x. A sign error (u = +K x) adds a positive sum of such terms, so the identity fails.
//
// Self-consistent: no published LQR example confirmed these numbers. The checks compare the recursion with its own formula, so a wrong
// Riccati form used both for the gains and for the reference would still pass. The gains are an offline design (the block does not solve
// the Riccati equation; this test does).
constexpr double LqrStep = 0.1;
constexpr std::size_t LqrTicks = 200;


using Square = std::array<double, 4>;
using Pair = std::array<double, 2>;


constexpr Square LqrA{1.0, LqrStep, 0.0, 1.0};
constexpr Pair LqrB{LqrStep * LqrStep / 2.0, LqrStep};


struct Regulator {
	Square p;
	Pair gain;
	double residual;
};


Square Multiply(const Square& a, const Square& b) {
	return Square{a[0] * b[0] + a[1] * b[2], a[0] * b[1] + a[1] * b[3], a[2] * b[0] + a[3] * b[2], a[2] * b[1] + a[3] * b[3]};
}


Square Transposed(const Square& a) {
	return Square{a[0], a[2], a[1], a[3]};
}


double Quadratic(const Square& p, const Pair& x) {
	return p[0] * x[0] * x[0] + (p[1] + p[2]) * x[0] * x[1] + p[3] * x[1] * x[1];
}


Regulator SolveRegulator() {
	Square p{1.0, 0.0, 0.0, 1.0};
	Pair gain{};
	double residual = 0.0;
	for (int sweep = 0; sweep < 5000; sweep++) {
		// P B (a column), S = R + B' P B (a scalar), and B' P A (a row) = (P B)' A.
		const Pair pb{p[0] * LqrB[0] + p[1] * LqrB[1], p[2] * LqrB[0] + p[3] * LqrB[1]};
		const double s = 1.0 + LqrB[0] * pb[0] + LqrB[1] * pb[1];
		const Pair row{pb[0] * LqrA[0] + pb[1] * LqrA[2], pb[0] * LqrA[1] + pb[1] * LqrA[3]};
		const Square atpa = Multiply(Transposed(LqrA), Multiply(p, LqrA));
		const Pair atpb{LqrA[0] * pb[0] + LqrA[2] * pb[1], LqrA[1] * pb[0] + LqrA[3] * pb[1]};

		Square next{};
		for (std::size_t i = 0; i < 2; i++) {
			for (std::size_t j = 0; j < 2; j++) {
				const double identity = (i == j) ? 1.0 : 0.0;
				next[2 * i + j] = identity + atpa[2 * i + j] - atpb[i] * row[j] / s;
			}
		}

		residual = 0.0;
		for (std::size_t k = 0; k < 4; k++) {
			residual = std::max(residual, std::fabs(next[k] - p[k]));
		}
		p = next;
		gain = Pair{row[0] / s, row[1] / s};
	}
	return Regulator{p, gain, residual};
}


double LargestEigenvalueModulus(const Square& m) {
	const double trace = m[0] + m[3];
	const double determinant = m[0] * m[3] - m[1] * m[2];
	const double discriminant = trace * trace - 4.0 * determinant;
	if (discriminant < 0.0) {
		return std::sqrt(determinant);
	}
	const double root = std::sqrt(discriminant);
	return std::max(std::fabs((trace + root) / 2.0), std::fabs((trace - root) / 2.0));
}


void CheckLqrRegulator() {
	const Regulator regulator = SolveRegulator();
	VHAL_CHECK(regulator.residual < 1e-12);

	Square closed{};
	for (std::size_t i = 0; i < 2; i++) {
		for (std::size_t j = 0; j < 2; j++) {
			closed[2 * i + j] = LqrA[2 * i + j] - LqrB[i] * regulator.gain[j];
		}
	}
	VHAL_CHECK(LargestEigenvalueModulus(closed) < 1.0);

	using Loop = Control::StateSpace<+[] {
		return Control::StateSpaceBuilder<double>()
			.System(Matrix<2, 2, double>{{1.0, LqrStep, 0.0, 1.0}}, Matrix<2, 1, double>{{LqrB[0], LqrB[1]}},
				Matrix<1, 2, double>{{1.0, 0.0}}, Matrix<1, 1, double>{{0.0}})
			.StateFeedback(Matrix<1, 2, double>{{0.0, 0.0}})
			.FixedRate(1000);
	}>;

	Loop loop;
	VHAL_CHECK(loop.SetGains(Matrix<1, 2, double>{{regulator.gain[0], regulator.gain[1]}}) == ResultStatus::ok);

	// The block starts at rest and has no setter for its state. One input of 1 from rest moves the state to B, which is the initial state of
	// the regulated run; that first input is not regulated, and its output is C * 0 = 0.
	ColumnVector<1, double> kick{};
	kick(0, 0) = 1.0;
	VHAL_CHECK_NEAR(loop.Update(kick)(0, 0), 0.0, 1e-12);

	Pair state{LqrB[0], LqrB[1]};
	const double initialCost = Quadratic(regulator.p, state);
	double stageSum = 0.0;
	for (std::size_t tick = 0; tick < LqrTicks; tick++) {
		ColumnVector<2, double> estimate{};
		estimate(0, 0) = state[0];
		estimate(1, 0) = state[1];
		const ColumnVector<1, double> u = loop.Control(estimate);
		VHAL_CHECK_NEAR(loop.Update(u)(0, 0), state[0], 1e-12);

		const double input = u(0, 0);
		stageSum += state[0] * state[0] + state[1] * state[1] + input * input;
		state = Pair{LqrA[0] * state[0] + LqrA[1] * state[1] + LqrB[0] * input, LqrA[2] * state[0] + LqrA[3] * state[1] + LqrB[1] * input};
	}

	VHAL_CHECK_NEAR(stageSum + Quadratic(regulator.p, state), initialCost, 1e-9);
}


}


int main() {
	CheckLqrRegulator();
	CheckResetAfterNaN<float>();
	CheckResetAfterNaN<double>();
	CheckClosedLoopSteadyState<float>();
	CheckClosedLoopSteadyState<double>();
	CheckOneState<float>();
	CheckOneState<double>();
	CheckDoubleIntegrator<float>();
	CheckDoubleIntegrator<double>();
	CheckFeedbackAndReference<float>();
	CheckFeedbackAndReference<double>();
	CheckFeedbackOnly<float>();
	CheckFeedbackOnly<double>();
	CheckReferenceOnly<float>();
	CheckReferenceOnly<double>();
	CheckGainSetters<float>();
	CheckGainSetters<double>();

	return VhalCheck::Finish("TestStateSpace");
}
