#include <Utilities/Math/Control/StateSpace/StateSpace.h>
#include <Utilities/Math/Control/StateSpace/StateSpaceBuilder.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <cstddef>
#include <limits>


// Host tests of the discrete state-space block. The expected values are the hand recurrences written in each check, in double.
// Bounds: every value is below 4 in magnitude in these tests, and one step forms at most N + M products per element, each with a
// rounding error of at most the unit roundoff of the type times the product. For float the unit roundoff is 2^-24 (about 6e-8);
// over four steps the error grows by at most (N + M + 1) * 4 roundings per step and the matrices have norm at most 1.5, which gives
// 5e-6 for float. For double the unit roundoff is 2^-53 and the same count gives 1e-14; the checks use 1e-12.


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
