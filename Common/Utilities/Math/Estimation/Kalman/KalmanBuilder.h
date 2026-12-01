#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/Estimation/Kalman/SteadyState.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <cstddef>


// The configuration of a linear Kalman filter. The sizes come from the matrices: the transition F is N by N, so the state has N elements;
// the measurement H is M by N, so the measurement has M elements; the control matrix B is N by K. The builder steps are typed, so each step
// returns a type that carries the sizes it has fixed:
//
//     KalmanBuilder<T>  .Transition(F)  .Process(Q)  .Measurement(H, R)  [.Control(B)]
//
// The transition comes first, because the process noise and the measurement take their size from it. The control matrix may follow the
// measurement, and the other modules are added in the same way. A builder value is a constant expression, so the filter is defined by a
// lambda that returns it (see KalmanFilter.h).
namespace Estimation {


// The control input stage: the matrix B of N by K. With no control input there is no member, and the stage is empty.
template<MatrixScalar T, std::size_t N, std::size_t K>
struct KalmanControl {
	Matrix<N, K, T> matrix;
};


template<MatrixScalar T, std::size_t N>
struct KalmanControl<T, N, 0> {
};


// The steady gain stage: the constant gain of N by M when the model is steady. Without SteadyState there is no member, and the stage is empty.
template<MatrixScalar T, std::size_t N, std::size_t M, bool Steady>
struct KalmanSteady {
	Matrix<N, M, T> gain;
};


template<MatrixScalar T, std::size_t N, std::size_t M>
struct KalmanSteady<T, N, M, false> {
};


// The finished model: the constant matrices of the filter, with the sizes N (state), M (measurement) and K (control input, zero when
// there is none). The process and measurement noise are values of the model, and the filter copies them to its own storage, where they can
// be set at run time. A steady model carries the gain of its recurrence, a constant of the type; its noise cannot be set at run time.
template<MatrixScalar T, std::size_t N, std::size_t M, std::size_t K, bool Joseph, bool Steady = false>
struct KalmanModel {
	using Type = T;

	static constexpr std::size_t stateSize = N;
	static constexpr std::size_t measurementSize = M;
	static constexpr std::size_t controlSize = K;
	static constexpr bool josephForm = Joseph;
	static constexpr bool steady = Steady;

	Matrix<N, N, T> transition;
	Matrix<N, N, T> process;
	Matrix<M, N, T> measurement;
	Matrix<M, M, T> measurementNoise;
	[[no_unique_address]] KalmanControl<T, N, K> control;
	[[no_unique_address]] KalmanSteady<T, N, M, Steady> steadyGain;


	// The control input matrix B, of N rows and Inputs columns. It is set once: a model that has a control input has no second one.
	template<std::size_t Inputs>
	constexpr KalmanModel<T, N, M, Inputs, Joseph, Steady> Control(const Matrix<N, Inputs, T>& input) const requires (K == 0 && Inputs > 0) {
		return KalmanModel<T, N, M, Inputs, Joseph, Steady>{ transition, process, measurement, measurementNoise, { input }, steadyGain };
	}


	// The measurement update takes the Joseph form of the covariance, which stays symmetric and positive semidefinite in finite precision.
	constexpr KalmanModel<T, N, M, K, true, Steady> JosephForm() const requires (!Joseph) {
		return KalmanModel<T, N, M, K, true, Steady>{ transition, process, measurement, measurementNoise, control, steadyGain };
	}


	// The steady-state gain: the limit of the covariance recurrence, iterated at compile time until the gain changes by at most the
	// tolerance, relative to the larger of one and the gain's largest element (default 1e-6). The filter then runs with the constant gain
	// and does not propagate the covariance. Without a limit within the iteration cap, the builder is refused with a message. The Joseph
	// form has no effect on a steady filter.
	constexpr KalmanModel<T, N, M, K, Joseph, true> SteadyState(T tolerance = T(1e-6)) const requires (!Steady) {
		Require<"Kalman: the steady-state tolerance must be above zero">(tolerance > T(0));
		return KalmanModel<T, N, M, K, Joseph, true>{ transition, process, measurement, measurementNoise, control,
			KalmanSteady<T, N, M, true>{ SteadyStateDetail::Gain<T, N, M>(transition, process, measurement, measurementNoise, tolerance) } };
	}
};


// The builder's plant after Process: the transition F and the process noise Q, which the measurement step completes.
template<MatrixScalar T, std::size_t N>
struct KalmanPlant {
	Matrix<N, N, T> transition;
	Matrix<N, N, T> process;


	// The measurement H of M rows, with the measurement noise R of M by M. A single measurement takes R as a number.
	template<std::size_t M>
	constexpr KalmanModel<T, N, M, 0, false> Measurement(const Matrix<M, N, T>& observation, const Matrix<M, M, T>& noise) const {
		return KalmanModel<T, N, M, 0, false>{ transition, process, observation, noise, {}, {} };
	}


	template<std::size_t M>
	constexpr KalmanModel<T, N, M, 0, false> Measurement(const Matrix<M, N, T>& observation, T noise) const requires (M == 1) {
		return Measurement(observation, Matrix<M, M, T>{{ noise }});
	}
};


template<MatrixScalar T, std::size_t N>
struct KalmanState {
	Matrix<N, N, T> transition;


	// The process noise Q of N by N. Its size is the state's.
	constexpr KalmanPlant<T, N> Process(const Matrix<N, N, T>& noise) const {
		return KalmanPlant<T, N>{ transition, noise };
	}
};


// The first builder: the number type. Transition takes the state size from the transition matrix.
template<MatrixScalar T>
struct KalmanBuilder {
	using Type = T;


	template<std::size_t N>
	constexpr KalmanState<T, N> Transition(const Matrix<N, N, T>& transition) const {
		return KalmanState<T, N>{ transition };
	}
};


}
