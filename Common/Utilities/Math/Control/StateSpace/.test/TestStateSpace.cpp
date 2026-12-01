#include <Utilities/Math/Control/StateSpace/StateSpace.h>
#include <Utilities/Math/Control/StateSpace/StateSpaceBuilder.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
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


}


int main() {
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
	CheckGainSetters<float>();
	CheckGainSetters<double>();

	return VhalCheck::Finish("TestStateSpace");
}
